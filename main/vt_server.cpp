// ISOBUS Virtual Terminal szerver (lásd vt_server.hpp)
#include "vt_server.hpp"

#include "board.hpp"
#include "vt_layout.hpp"
#include "vt_log.hpp"

#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/utility/system_timing.hpp"

#include <algorithm>

namespace
{
	constexpr const char *TAG = "vt_server";
	constexpr std::uint32_t HELD_KEY_REPEAT_MS = 200; ///< "still held" üzenet periódusa (ISO 11783-6)

	using ObjectType = isobus::VirtualTerminalObjectType;
} // namespace

EspVtServer::EspVtServer(std::shared_ptr<isobus::InternalControlFunction> controlFunction, VtStorage &storage, const Config &configuration) :
  VirtualTerminalServer(controlFunction),
  versionStorage(storage),
  config(configuration)
{
}

void EspVtServer::start()
{
	std::lock_guard<std::recursive_mutex> lock(serverMutex);
	VirtualTerminalServer::initialize();

	languageCommandInterface.set_language_code(config.language);
	languageCommandInterface.set_country_code(config.country);
	languageCommandInterface.set_commanded_decimal_symbol(('.' == decimal_symbol()) ? isobus::LanguageCommandInterface::DecimalSymbols::Point : isobus::LanguageCommandInterface::DecimalSymbols::Comma);
	languageCommandInterface.initialize();

	// AUX-N: Maintenance, Preferred Assignment, hozzárendelés válaszok, tanuló módú állapotüzenetek
	isobus::CANNetworkManager::CANNetwork.add_any_control_function_parameter_group_number_callback(static_cast<std::uint32_t>(isobus::CANLibParameterGroupNumber::ECUtoVirtualTerminal), aux_rx, this);
	isobus::CANNetworkManager::CANNetwork.add_any_control_function_parameter_group_number_callback(static_cast<std::uint32_t>(isobus::CANLibParameterGroupNumber::VirtualTerminalToECU), aux_rx_broadcast, this);
	aux_load();
	VT_LOGI(TAG, "VT szerver elindult (verzió %u, nyelv %s)", static_cast<unsigned>(get_vt_version_byte(config.version)), config.language.c_str());
}

char EspVtServer::decimal_symbol() const
{
	return ("en" == config.language) ? '.' : ',';
}

void EspVtServer::mark_changed()
{
	needRedraw = true;
	needSidebarRefresh = true;
}

void EspVtServer::tick()
{
	update();
	aux_tick();
	alarm_audio_tick();

	// Memória napló feltöltés közben (5 mp-enként), hogy látszódjon, mi fogyasztja a belső RAM-ot
	static std::uint32_t lastMemoryLog = 0;
	if (isobus::SystemTiming::time_expired_ms(lastMemoryLog, 5000))
	{
		lastMemoryLog = isobus::SystemTiming::get_timestamp_ms();
		for (const auto &ws : managedWorkingSetList)
		{
			if (ws->is_object_pool_transfer_in_progress() && (ws->iop_load_percentage() < 100.0f))
			{
				VT_LOGI(TAG, "Feltöltés: %.0f%%, szabad belső RAM: %u B, PSRAM: %u kB; %s",
				        static_cast<double>(ws->iop_load_percentage()),
				        static_cast<unsigned>(board::free_internal_ram()),
				        static_cast<unsigned>(board::free_psram() / 1024u),
				        board::memory_diag().c_str());
			}
		}
	}

	// Nyomva tartott gombok: "still held" ismétlés
	for (auto &key : heldKeys)
	{
		if (isobus::SystemTiming::time_expired_ms(key.timestamp_ms, HELD_KEY_REPEAT_MS))
		{
			send_key(key, KeyActivationCode::ButtonStillHeld);
			key.timestamp_ms = isobus::SystemTiming::get_timestamp_ms();
		}
	}

	// A feltöltés folyamatjelzőjéhez
	for (const auto &ws : managedWorkingSetList)
	{
		if (ws->is_object_pool_transfer_in_progress())
		{
			needSidebarRefresh = true;
		}
	}
}

bool EspVtServer::is_ready(const WorkingSetPtr &workingSet) const
{
	if (nullptr == workingSet)
	{
		return false;
	}
	// A gép újracsatlakozásakor a régi munkakészlet kikerül a listából: az már nem "kész"
	return (ManagedWorkingSet::ObjectPoolProcessingThreadState::Joined == workingSet->get_object_pool_processing_state()) &&
	  (0 == rejectedWorkingSets.count(workingSet)) &&
	  (nullptr != workingSet->get_working_set_object()) &&
	  (std::find(managedWorkingSetList.begin(), managedWorkingSetList.end(), workingSet) != managedWorkingSetList.end());
}

bool EspVtServer::is_loading(const WorkingSetPtr &workingSet, float &progress) const
{
	progress = 0.0f;
	if (nullptr == workingSet)
	{
		return false;
	}
	if (workingSet->is_object_pool_transfer_in_progress())
	{
		progress = workingSet->iop_load_percentage();
		return true;
	}
	const auto state = workingSet->get_object_pool_processing_state();
	if ((ManagedWorkingSet::ObjectPoolProcessingThreadState::Running == state) ||
	    (ManagedWorkingSet::ObjectPoolProcessingThreadState::Success == state))
	{
		progress = 100.0f;
		return true;
	}
	return false;
}

void EspVtServer::activate(const WorkingSetPtr &ws)
{
	if ((nullptr == ws) || !is_ready(ws))
	{
		return;
	}
	auto workingSetObject = std::static_pointer_cast<isobus::WorkingSet>(ws->get_working_set_object());
	if (!workingSetObject->get_selectable())
	{
		return;
	}

	release_all_keys();

	for (auto &other : managedWorkingSetList)
	{
		other->clear_callback_handles();
	}

	const bool changed = (activeWorkingSet != ws);
	const std::uint16_t previousMask = activeWorkingSetDataMaskObjectID;

	if (changed && (nullptr != activeWorkingSet))
	{
		process_macro(activeWorkingSet->get_working_set_object(), isobus::EventID::OnDeactivate, ObjectType::WorkingSet, activeWorkingSet);
	}

	activeWorkingSetMasterAddress = ws->get_control_function()->get_address();
	activeWorkingSetDataMaskObjectID = workingSetObject->get_active_mask();
	activeWorkingSet = ws;
	activeWorkingSetSoftkeyMaskObjectID = active_soft_key_mask_id();

	if (changed)
	{
		process_macro(ws->get_working_set_object(), isobus::EventID::OnActivate, ObjectType::WorkingSet, ws);
	}

	ws->save_callback_handle(get_on_repaint_event_dispatcher().add_listener([this](std::shared_ptr<ManagedWorkingSet>) {
		needRedraw = true;
	}));
	ws->save_callback_handle(get_on_change_active_mask_event_dispatcher().add_listener([this](std::shared_ptr<ManagedWorkingSet>, std::uint16_t, std::uint16_t) {
		needRedraw = true;
	}));
	ws->save_callback_handle(get_on_change_active_softkey_mask_event_dispatcher().add_listener([this](std::shared_ptr<ManagedWorkingSet>, std::uint16_t, std::uint16_t) {
		needRedraw = true;
	}));

	if (send_status_message())
	{
		statusMessageTimestamp_ms = isobus::SystemTiming::get_timestamp_ms();
	}
	else
	{
		statusMessageTimestamp_ms = 0;
	}

	if (changed || (previousMask != activeWorkingSetDataMaskObjectID))
	{
		process_macro(ws->get_object_by_id(activeWorkingSetDataMaskObjectID), isobus::EventID::OnShow, ObjectType::DataMask, ws);
		process_macro(ws->get_object_by_id(activeWorkingSetDataMaskObjectID), isobus::EventID::OnShow, ObjectType::AlarmMask, ws);
	}
	VT_LOGI(TAG, "Aktív munkakészlet: cím 0x%02X", activeWorkingSetMasterAddress);
	mark_changed();
}

std::uint16_t EspVtServer::active_mask_id() const
{
	return mask_id_of(activeWorkingSet);
}

std::uint16_t EspVtServer::active_soft_key_mask_id() const
{
	return soft_key_mask_id_of(activeWorkingSet);
}

std::uint16_t EspVtServer::mask_id_of(const WorkingSetPtr &workingSet) const
{
	if (nullptr == workingSet)
	{
		return isobus::NULL_OBJECT_ID;
	}
	auto workingSetObject = workingSet->get_working_set_object();
	if (nullptr == workingSetObject)
	{
		return isobus::NULL_OBJECT_ID;
	}
	return std::static_pointer_cast<isobus::WorkingSet>(workingSetObject)->get_active_mask();
}

std::uint16_t EspVtServer::soft_key_mask_id_of(const WorkingSetPtr &workingSet) const
{
	const std::uint16_t maskId = mask_id_of(workingSet);
	if (isobus::NULL_OBJECT_ID == maskId)
	{
		return isobus::NULL_OBJECT_ID;
	}
	auto mask = workingSet->get_object_by_id(maskId);
	if (nullptr == mask)
	{
		return isobus::NULL_OBJECT_ID;
	}
	if (ObjectType::DataMask == mask->get_object_type())
	{
		return std::static_pointer_cast<isobus::DataMask>(mask)->get_soft_key_mask();
	}
	if (ObjectType::AlarmMask == mask->get_object_type())
	{
		return std::static_pointer_cast<isobus::AlarmMask>(mask)->get_soft_key_mask();
	}
	return isobus::NULL_OBJECT_ID;
}

std::shared_ptr<isobus::VTObject> EspVtServer::active_object(std::uint16_t objectId) const
{
	if ((nullptr == activeWorkingSet) || (isobus::NULL_OBJECT_ID == objectId))
	{
		return nullptr;
	}
	return activeWorkingSet->get_object_by_id(objectId);
}

std::shared_ptr<isobus::ControlFunction> EspVtServer::active_client() const
{
	return (nullptr != activeWorkingSet) ? activeWorkingSet->get_control_function() : nullptr;
}

// ---- Gombok ----------------------------------------------------------------------------

void EspVtServer::send_key(const HeldKey &key, KeyActivationCode code)
{
	if ((nullptr == key.workingSet) || (nullptr == key.workingSet->get_control_function()))
	{
		return;
	}
	if (key.isSoftKey)
	{
		send_soft_key_activation_message(code, key.objectId, key.maskId, key.keyCode, key.workingSet->get_control_function());
	}
	else
	{
		send_button_activation_message(code, key.objectId, key.maskId, key.keyCode, key.workingSet->get_control_function());
	}
}

bool EspVtServer::is_key_held(std::uint16_t objectId) const
{
	return std::any_of(heldKeys.begin(), heldKeys.end(), [objectId](const HeldKey &key) { return key.objectId == objectId; });
}

void EspVtServer::press_key(std::uint16_t objectId, bool isSoftKey)
{
	auto object = active_object(objectId);
	if ((nullptr == object) || is_key_held(objectId))
	{
		return;
	}

	HeldKey key;
	key.workingSet = activeWorkingSet;
	key.objectId = objectId;
	key.maskId = active_mask_id();
	key.isSoftKey = isSoftKey;
	key.timestamp_ms = isobus::SystemTiming::get_timestamp_ms();

	if (ObjectType::Key == object->get_object_type())
	{
		key.keyCode = std::static_pointer_cast<isobus::Key>(object)->get_key_code();
		process_macro(object, isobus::EventID::OnKeyPress, ObjectType::Key, activeWorkingSet);
	}
	else if (ObjectType::Button == object->get_object_type())
	{
		auto button = std::static_pointer_cast<isobus::Button>(object);
		if (button->get_option(isobus::Button::Options::Disabled))
		{
			return;
		}
		key.keyCode = button->get_key_code();
		process_macro(object, isobus::EventID::OnKeyPress, ObjectType::Button, activeWorkingSet);

		if (button->get_option(isobus::Button::Options::Latchable))
		{
			// Reteszelő gomb: minden érintés vált, nincs "nyomva tartás"
			const bool latched = !button->get_option(isobus::Button::Options::CurrentButtonStateIfLatchable);
			button->set_option(isobus::Button::Options::CurrentButtonStateIfLatchable, latched);
			send_key(key, latched ? KeyActivationCode::ButtonPressedOrLatched : KeyActivationCode::ButtonUnlatchedOrReleased);
			needRedraw = true;
			return;
		}
	}
	else
	{
		return;
	}

	send_key(key, KeyActivationCode::ButtonPressedOrLatched);
	heldKeys.push_back(key);
	needRedraw = true;
}

void EspVtServer::release_key(std::uint16_t objectId, bool isSoftKey)
{
	for (auto it = heldKeys.begin(); it != heldKeys.end(); ++it)
	{
		if ((it->objectId == objectId) && (it->isSoftKey == isSoftKey))
		{
			send_key(*it, KeyActivationCode::ButtonUnlatchedOrReleased);
			auto object = (it->workingSet == activeWorkingSet) ? active_object(objectId) : nullptr;
			if (nullptr != object)
			{
				process_macro(object, isobus::EventID::OnKeyRelease, object->get_object_type(), activeWorkingSet);
			}
			heldKeys.erase(it);
			needRedraw = true;
			return;
		}
	}
}

void EspVtServer::release_all_keys()
{
	for (const auto &key : heldKeys)
	{
		send_key(key, KeyActivationCode::ButtonUnlatchedOrReleased);
	}
	if (!heldKeys.empty())
	{
		needRedraw = true;
	}
	heldKeys.clear();
}

// ---- Beviteli mezők ------------------------------------------------------------------

void EspVtServer::open_input(std::uint16_t objectId)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client))
	{
		return;
	}
	openInputObject = objectId;
	activeWorkingSet->set_object_focus(objectId);
	send_select_input_object_message(objectId, true, true, client);
	process_macro(object, isobus::EventID::OnInputFieldSelection, object->get_object_type(), activeWorkingSet);
}

void EspVtServer::cancel_input(std::uint16_t objectId)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client))
	{
		openInputObject = isobus::NULL_OBJECT_ID;
		return;
	}
	if (openInputObject == objectId)
	{
		send_select_input_object_message(objectId, false, false, client);
		send_esc_message(objectId, 0, client);
		process_macro(object, isobus::EventID::OnESC, object->get_object_type(), activeWorkingSet);
	}
	openInputObject = isobus::NULL_OBJECT_ID;
	activeWorkingSet->set_object_focus(isobus::NULL_OBJECT_ID);
	process_macro(object, isobus::EventID::OnInputFieldDeselection, object->get_object_type(), activeWorkingSet);
}

void EspVtServer::commit_input_number(std::uint16_t objectId, std::uint32_t rawValue)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client) || (ObjectType::InputNumber != object->get_object_type()))
	{
		return;
	}
	if (openInputObject != objectId)
	{
		return; // időközben a gép lezárta (ESC)
	}
	auto number = std::static_pointer_cast<isobus::InputNumber>(object);
	process_macro(object, isobus::EventID::OnEntryOfAValue, ObjectType::InputNumber, activeWorkingSet);

	std::uint16_t targetId = objectId;
	std::uint32_t previous = number->get_value();
	std::shared_ptr<isobus::NumberVariable> variable;

	if (isobus::NULL_OBJECT_ID != number->get_variable_reference())
	{
		auto child = activeWorkingSet->get_object_by_id(number->get_variable_reference());
		if ((nullptr != child) && (ObjectType::NumberVariable == child->get_object_type()))
		{
			variable = std::static_pointer_cast<isobus::NumberVariable>(child);
			targetId = variable->get_id();
			previous = variable->get_value();
		}
	}

	if (previous != rawValue)
	{
		process_macro(object, isobus::EventID::OnEntryOfANewValue, ObjectType::InputNumber, activeWorkingSet);
	}
	if (nullptr != variable)
	{
		variable->set_value(rawValue);
	}
	else
	{
		number->set_value(rawValue);
	}

	send_select_input_object_message(objectId, false, false, client);
	send_change_numeric_value_message(targetId, rawValue, client);
	process_macro(object, isobus::EventID::OnChangeValue, ObjectType::InputNumber, activeWorkingSet);
	activeWorkingSet->set_object_focus(isobus::NULL_OBJECT_ID);
	process_macro(object, isobus::EventID::OnInputFieldDeselection, ObjectType::InputNumber, activeWorkingSet);
	openInputObject = isobus::NULL_OBJECT_ID;
	needRedraw = true;
}

void EspVtServer::commit_input_list(std::uint16_t objectId, std::uint8_t index)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client) || (ObjectType::InputList != object->get_object_type()))
	{
		return;
	}
	if (openInputObject != objectId)
	{
		return;
	}
	auto list = std::static_pointer_cast<isobus::InputList>(object);
	process_macro(object, isobus::EventID::OnEntryOfAValue, ObjectType::InputList, activeWorkingSet);

	std::uint16_t targetId = objectId;
	if (isobus::NULL_OBJECT_ID != list->get_variable_reference())
	{
		auto child = activeWorkingSet->get_object_by_id(list->get_variable_reference());
		if ((nullptr != child) && (ObjectType::NumberVariable == child->get_object_type()))
		{
			auto variable = std::static_pointer_cast<isobus::NumberVariable>(child);
			if (variable->get_value() != index)
			{
				process_macro(object, isobus::EventID::OnEntryOfANewValue, ObjectType::InputList, activeWorkingSet);
			}
			variable->set_value(index);
			targetId = variable->get_id();
		}
	}
	else
	{
		if (list->get_value() != index)
		{
			process_macro(object, isobus::EventID::OnEntryOfANewValue, ObjectType::InputList, activeWorkingSet);
		}
		list->set_value(index);
	}

	send_select_input_object_message(objectId, false, false, client);
	send_change_numeric_value_message(targetId, index, client);
	process_macro(object, isobus::EventID::OnChangeValue, ObjectType::InputList, activeWorkingSet);
	activeWorkingSet->set_object_focus(isobus::NULL_OBJECT_ID);
	openInputObject = isobus::NULL_OBJECT_ID;
	needRedraw = true;
}

void EspVtServer::commit_input_string(std::uint16_t objectId, const std::string &value)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client) || (ObjectType::InputString != object->get_object_type()))
	{
		return;
	}
	if (openInputObject != objectId)
	{
		return;
	}
	auto input = std::static_pointer_cast<isobus::InputString>(object);
	process_macro(object, isobus::EventID::OnEntryOfAValue, ObjectType::InputString, activeWorkingSet);

	std::uint16_t targetId = objectId;
	std::string padded = value;

	if (isobus::NULL_OBJECT_ID != input->get_variable_reference())
	{
		auto child = activeWorkingSet->get_object_by_id(input->get_variable_reference());
		if ((nullptr != child) && (ObjectType::StringVariable == child->get_object_type()))
		{
			auto variable = std::static_pointer_cast<isobus::StringVariable>(child);
			// A string változó hossza rögzített: szóközzel töltjük ki / levágjuk
			const std::size_t length = variable->get_value().size();
			if (length > 0)
			{
				padded.resize(length, ' ');
			}
			variable->set_value(padded);
			targetId = variable->get_id();
		}
	}
	else
	{
		const std::size_t length = input->get_value().size();
		if (length > 0)
		{
			padded.resize(length, ' ');
		}
		input->set_value(padded);
	}

	send_select_input_object_message(objectId, false, false, client);
	send_change_string_value_message(targetId, padded, client);
	process_macro(object, isobus::EventID::OnChangeValue, ObjectType::InputString, activeWorkingSet);
	activeWorkingSet->set_object_focus(isobus::NULL_OBJECT_ID);
	openInputObject = isobus::NULL_OBJECT_ID;
	needRedraw = true;
}

void EspVtServer::toggle_input_boolean(std::uint16_t objectId)
{
	auto object = active_object(objectId);
	auto client = active_client();
	if ((nullptr == object) || (nullptr == client) || (ObjectType::InputBoolean != object->get_object_type()))
	{
		return;
	}
	auto input = std::static_pointer_cast<isobus::InputBoolean>(object);
	if (!input->get_enabled())
	{
		return;
	}

	std::uint16_t targetId = objectId;
	std::uint32_t newValue = 0;

	if (isobus::NULL_OBJECT_ID != input->get_variable_reference())
	{
		auto child = activeWorkingSet->get_object_by_id(input->get_variable_reference());
		if ((nullptr != child) && (ObjectType::NumberVariable == child->get_object_type()))
		{
			auto variable = std::static_pointer_cast<isobus::NumberVariable>(child);
			newValue = (0 == variable->get_value()) ? 1 : 0;
			variable->set_value(newValue);
			targetId = variable->get_id();
		}
	}
	else
	{
		newValue = (0 == input->get_value()) ? 1 : 0;
		input->set_value(static_cast<std::uint8_t>(newValue));
	}

	send_select_input_object_message(objectId, true, true, client);
	process_macro(object, isobus::EventID::OnEntryOfANewValue, ObjectType::InputBoolean, activeWorkingSet);
	send_change_numeric_value_message(targetId, newValue, client);
	send_select_input_object_message(objectId, false, false, client);
	process_macro(object, isobus::EventID::OnChangeValue, ObjectType::InputBoolean, activeWorkingSet);
	needRedraw = true;
}

// ---- A szerver felülírt függvényei ---------------------------------------------------

bool EspVtServer::get_is_enough_memory(std::uint32_t requestedMemory) const
{
	// A pool nyersen + objektumfaként is a memóriában van, ezért bő tartalékkal számolunk
	const std::uint64_t needed = static_cast<std::uint64_t>(requestedMemory) * 4u + (2u * 1024u * 1024u);
	const bool enough = board::free_psram() > needed;
	if (!enough)
	{
		VT_LOGW(TAG, "Kevés memória a poolhoz: kér %u bájt, szabad PSRAM %u", static_cast<unsigned>(requestedMemory), static_cast<unsigned>(board::free_psram()));
	}
	return enough;
}

isobus::VirtualTerminalBase::VTVersion EspVtServer::get_version() const
{
	return config.version;
}

std::uint8_t EspVtServer::get_number_of_navigation_soft_keys() const
{
	return 0;
}

std::uint8_t EspVtServer::get_soft_key_descriptor_x_pixel_width() const
{
	return vt_layout::SOFTKEY_DESIGNATOR;
}

std::uint8_t EspVtServer::get_soft_key_descriptor_y_pixel_height() const
{
	return vt_layout::SOFTKEY_DESIGNATOR;
}

std::uint8_t EspVtServer::get_number_of_possible_virtual_soft_keys_in_soft_key_mask() const
{
	// VT v4-től pontosan 64 virtuális softkey; a 12-nél többet lapozva jelenítjük meg
	if (config.version >= VTVersion::Version4)
	{
		return 64;
	}
	return vt_layout::SOFTKEY_SLOTS;
}

std::uint8_t EspVtServer::get_number_of_physical_soft_keys() const
{
	return vt_layout::SOFTKEY_SLOTS;
}

std::uint16_t EspVtServer::get_data_mask_area_size_x_pixels() const
{
	return vt_layout::MASK_SIZE;
}

std::uint16_t EspVtServer::get_data_mask_area_size_y_pixels() const
{
	return vt_layout::MASK_SIZE;
}

void EspVtServer::suspend_working_set(std::shared_ptr<ManagedWorkingSet>)
{
}

isobus::VirtualTerminalBase::SupportedWideCharsErrorCode EspVtServer::get_supported_wide_chars(std::uint8_t,
                                                                                                std::uint16_t,
                                                                                                std::uint16_t,
                                                                                                std::uint8_t &,
                                                                                                std::vector<std::uint8_t> &)
{
	return SupportedWideCharsErrorCode::AnyOtherError;
}

std::vector<std::array<std::uint8_t, 7>> EspVtServer::get_versions(isobus::NAME clientNAME)
{
	std::vector<std::array<std::uint8_t, 7>> result;
	auto labels7 = versionStorage.list_labels(clientNAME.get_full_name(), 7);
	for (const auto &label : versionWrites.labels(clientNAME.get_full_name(), 7))
	{
		if (std::find(labels7.begin(), labels7.end(), label) == labels7.end())
		{
			labels7.push_back(label);
		}
	}
	for (const auto &label : labels7)
	{
		std::array<std::uint8_t, 7> entry;
		std::copy(label.begin(), label.end(), entry.begin());
		result.push_back(entry);
	}
	VT_LOGI(TAG, "Mentett verziók a %s klienshez: %u", VtStorage::name_to_hex(clientNAME.get_full_name()).c_str(), static_cast<unsigned>(result.size()));
	return result;
}

std::vector<std::array<std::uint8_t, 32>> EspVtServer::get_extended_versions(isobus::NAME clientNAME)
{
	std::vector<std::array<std::uint8_t, 32>> result;
	if (config.version < VTVersion::Version5)
	{
		return result; // kiterjesztett címkék csak VT v5-től
	}
	auto labels32 = versionStorage.list_labels(clientNAME.get_full_name(), 32);
	for (const auto &label : versionWrites.labels(clientNAME.get_full_name(), 32))
	{
		if (std::find(labels32.begin(), labels32.end(), label) == labels32.end())
		{
			labels32.push_back(label);
		}
	}
	for (const auto &label : labels32)
	{
		std::array<std::uint8_t, 32> entry;
		std::copy(label.begin(), label.end(), entry.begin());
		result.push_back(entry);
	}
	return result;
}

std::vector<std::uint8_t> EspVtServer::get_supported_objects() const
{
	// ISO 11783-6 A.1 táblázat szerinti típusszámok. Amit a megjelenítő nem rajzol ki,
	// azt egy helykitöltő kerettel jelzi, de a pool attól még elfogadható.
	// 31-33: AUX-N funkció / bemenet / jelölő (támogatott hozzárendelés), 38: kiterjesztett bemeneti
	// attribútum, 40: objektum címke lista. Nem jelentjük: 29-30 (régi AUX-O), 34 Window Mask,
	// 35 Key Group, 36 Graphics Context, 41-48 (külső objektumok, animáció, skálázott kép...) –
	// a gépek ezek nélkül általában más megoldásra váltanak.
	return { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 31, 32, 33, 37, 38, 39, 40 };
}

std::vector<std::uint8_t> EspVtServer::load_version(const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME)
{
	std::vector<std::uint8_t> data;
	if (versionWrites.find(clientNAME.get_full_name(), versionLabel, data))
	{
		VT_LOGI(TAG, "Verzió betöltése (még mentés alatt, memóriából): %u bájt", static_cast<unsigned>(data.size()));
		return data;
	}
	data = versionStorage.load(clientNAME.get_full_name(), versionLabel);
	VT_LOGI(TAG, "Verzió betöltése: %u bájt", static_cast<unsigned>(data.size()));
	return data;
}

bool EspVtServer::save_version(const std::vector<std::uint8_t> &objectPool, const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME)
{
	// Csak memóriába: a flash írás másodpercekig tart, közben a CAN oldal nem állhat meg
	versionWrites.append(clientNAME.get_full_name(), versionLabel, objectPool);
	VT_LOGI(TAG, "Pool mentésre vár: %u bájt", static_cast<unsigned>(objectPool.size()));
	return true;
}

bool EspVtServer::delete_version(const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME)
{
	versionWrites.cancel(clientNAME.get_full_name(), versionLabel);
	const bool ok = versionStorage.remove(clientNAME.get_full_name(), versionLabel);
	poolsChangedCounter++;
	return ok;
}

bool EspVtServer::delete_all_versions(std::uint8_t versionLabelLength, isobus::NAME clientNAME)
{
	versionWrites.cancel_all(clientNAME.get_full_name(), versionLabelLength);
	const bool ok = versionStorage.remove_all(clientNAME.get_full_name(), versionLabelLength);
	poolsChangedCounter++;
	return ok;
}

bool EspVtServer::take_pending_version(VersionWriteQueue::Job &job)
{
	return versionWrites.take(job);
}

void EspVtServer::finish_pending_version(const VersionWriteQueue::Job &job, bool ok)
{
	if (versionWrites.finish(job.id))
	{
		versionStorage.remove(job.clientName, job.label); // közben törölte a gép
	}
	else if (!ok)
	{
		VT_LOGE(TAG, "A pool mentése nem sikerült (a gép legközelebb újra feltölti)");
	}
	poolsChangedCounter++;
}

bool EspVtServer::delete_object_pool(isobus::NAME)
{
	return true;
}

void EspVtServer::stop_presenting(const WorkingSetPtr &workingSet)
{
	rejectedWorkingSets.erase(workingSet);
	workingSet->clear_callback_handles();

	auto removed = std::stable_partition(heldKeys.begin(), heldKeys.end(), [&workingSet](const HeldKey &key) { return key.workingSet != workingSet; });
	heldKeys.erase(removed, heldKeys.end());

	// Ha az aktív szűnt meg, a szerver már törölte az activeWorkingSet-et: választunk egy másikat
	for (const auto &other : managedWorkingSetList)
	{
		if ((nullptr == activeWorkingSet) && (other != workingSet) && is_ready(other))
		{
			activate(other);
		}
	}
	mark_changed();
}

void EspVtServer::handle_unexpected_working_set_shutdown(std::shared_ptr<ManagedWorkingSet> workingSet, UnexpectedShutdownReason)
{
	VT_LOGW(TAG, "Egy munkakészlet váratlanul leállt (nincs Working Set Maintenance)");
	stop_presenting(workingSet);
}

std::uint16_t EspVtServer::abort_input(std::shared_ptr<ManagedWorkingSet> workingSet)
{
	// CAN szálon (a mutex alatt) fut; a UI a jelző alapján zárja be a párbeszédablakot
	if ((workingSet == activeWorkingSet) && (isobus::NULL_OBJECT_ID != openInputObject))
	{
		const std::uint16_t aborted = openInputObject;
		auto client = active_client();
		if (nullptr != client)
		{
			send_select_input_object_message(aborted, false, false, client);
		}
		openInputObject = isobus::NULL_OBJECT_ID;
		activeWorkingSet->set_object_focus(isobus::NULL_OBJECT_ID);
		abortedInputObject = aborted;
		needRedraw = true;
		return aborted;
	}
	return isobus::NULL_OBJECT_ID;
}

std::uint8_t EspVtServer::get_user_layout_datamask_bg_color() const
{
	return 0;
}

std::uint8_t EspVtServer::get_user_layout_softkeymask_bg_color() const
{
	return 0;
}

void EspVtServer::transferred_object_pool_parse_start(std::shared_ptr<ManagedWorkingSet> &workingSet) const
{
	needSidebarRefresh = true;
	if (!config.dumpReceivedPools || (nullptr == workingSet) || (nullptr == workingSet->get_control_function()))
	{
		return;
	}

	// Másolat készül (PSRAM), és a UI task írja ki a mutex-en kívül (take_pending_dump),
	// így se új szál (belső RAM verem), se a CAN feldolgozás megállítása nem kell
	pendingDumpParts.clear();
	for (std::size_t i = 0; i < workingSet->get_number_iop_files(); i++)
	{
		pendingDumpParts.push_back(workingSet->get_iop_raw_data(i));
	}
	pendingDumpName = workingSet->get_control_function()->get_NAME().get_full_name();
	pendingDump = true;
}

bool EspVtServer::take_pending_dump(std::uint64_t &clientName, std::vector<std::vector<std::uint8_t>> &parts)
{
	if (!pendingDump)
	{
		return false;
	}
	clientName = pendingDumpName;
	parts.swap(pendingDumpParts);
	pendingDumpParts.clear();
	pendingDump = false;
	return true;
}

void EspVtServer::object_pool_parse_finished(std::shared_ptr<ManagedWorkingSet> workingSet, bool success)
{
	if (success)
	{
		rejectedWorkingSets.erase(workingSet);
		VT_LOGI(TAG, "Object pool elfogadva (%u objektum), szabad belső RAM: %u B; %s",
		        static_cast<unsigned>(workingSet->get_object_tree().size()),
		        static_cast<unsigned>(board::free_internal_ram()),
		        board::memory_diag().c_str());
	}
	else
	{
		rejectedWorkingSets.insert(workingSet);
		VT_LOGE(TAG, "Object pool ELUTASÍTVA, hibás objektum: %u (szülő: %u)",
		        static_cast<unsigned>(workingSet->get_object_pool_faulting_object_id()),
		        static_cast<unsigned>(workingSet->get_object_pool_faulting_parent_object_id()));
	}
	mark_changed();
}

void EspVtServer::select_working_set(std::shared_ptr<ManagedWorkingSet> workingSet)
{
	activate(workingSet);
}

void EspVtServer::object_pool_deleted(std::shared_ptr<ManagedWorkingSet> workingSet)
{
	stop_presenting(workingSet);
}

void EspVtServer::identify_vt()
{
	identifyRequested = true;
}

void EspVtServer::control_audio_signal(std::uint8_t activations, std::uint16_t frequency_hz, std::uint16_t duration_ms, std::uint16_t offTimeDuration_ms, std::shared_ptr<isobus::ControlFunction>)
{
	// Nem hív LVGL-t: a hangot a board réteg saját taskja szólaltatja meg
	board::audio_signal(activations, frequency_hz, duration_ms, offTimeDuration_ms, audioVolumePercent);
}

void EspVtServer::set_audio_volume(std::uint8_t volumePercent, std::shared_ptr<isobus::ControlFunction>)
{
	audioVolumePercent = volumePercent;
}
