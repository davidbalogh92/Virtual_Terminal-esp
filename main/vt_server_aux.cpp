// AUX-N (joystick) hozzárendelés a VT szerverben (ISO 11783-6 J. melléklet).
//
// Működés:
//  - A beviteli egységek (joystick) 1 mp-enként Maintenance üzenetet küldenek (modellkód, kész jelző).
//  - A gépek kapcsolódáskor Preferred Assignment parancsban elküldik a kedvenc hozzárendelésüket.
//  - A VT a kezelő választását (/vt/aux.bin), vagy ha nincs, a gép kedvencét küldi el a gépnek
//    Auxiliary Assignment Type 2 parancsban, amint a gép poolja kész és a beviteli egység jelen van.
//  - Utána a gép maga figyeli a joystick állapotüzeneteit; a VT-nek ebben nincs dolga.
//  - Tanuló mód (VT státusz busy 0x40): a beviteli egység a VT-nek küldi az állapotát, a megnyomott
//    bemenettel lehet kiválasztani, mit rendelünk a funkcióhoz.
//
// Minden függvény a szerver mutex alatt fut (CAN feldolgozás vagy UI).
#include "vt_server.hpp"

#include "board.hpp"
#include "vt_log.hpp"

#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/utility/system_timing.hpp"

#include <algorithm>
#include <array>

namespace
{
	constexpr const char *TAG = "vt_aux";
	constexpr const char *AUX_FILE = "aux.bin";
	constexpr std::uint8_t MAINTENANCE_MESSAGE = 0x23;
	constexpr std::uint8_t PREFERRED_ASSIGNMENT = 0x22;
	constexpr std::uint8_t ASSIGNMENT_COMMAND = 0x24;
	constexpr std::uint8_t INPUT_STATUS_MESSAGE = 0x26;
	constexpr std::uint8_t INPUT_STATUS_ENABLE = 0x25;
	constexpr std::uint8_t BUSY_LEARN_MODE = 0x40;
	constexpr std::uint32_t UNIT_TIMEOUT_MS = 3000; ///< Ennyi Maintenance nélkül a beviteli egység nincs jelen
	constexpr std::uint32_t TICK_INTERVAL_MS = 500;
	constexpr std::uint32_t RESPONSE_TIMEOUT_MS = 3000;
	constexpr std::uint32_t ERROR_RETRY_MS = 10000;

	using ObjectType = isobus::VirtualTerminalObjectType;

	std::uint64_t name_of(const std::shared_ptr<isobus::ControlFunction> &controlFunction)
	{
		return (nullptr != controlFunction) ? controlFunction->get_NAME().get_full_name() : 0;
	}
} // namespace

void EspVtServer::aux_rx(const isobus::CANMessage &message, void *parent)
{
	if ((nullptr != parent) && (message.get_data_length() >= 1))
	{
		static_cast<EspVtServer *>(parent)->aux_handle_message(message, true);
	}
}

void EspVtServer::aux_rx_broadcast(const isobus::CANMessage &message, void *parent)
{
	// A joystick normál üzemben a VT->ECU PGN-en, mindenkinek küldi a bemenetei állapotát (0x26).
	// Csak hibakereséshez számoljuk: így látszik, eljut-e a gombnyomás a buszra.
	auto *self = static_cast<EspVtServer *>(parent);
	const auto &data = message.get_data();
	if ((nullptr == self) || (data.size() < 8) || (INPUT_STATUS_MESSAGE != data[0]) || (nullptr == message.get_source_control_function()))
	{
		return;
	}
	self->auxStatusCount++;
	const std::uint16_t inputId = static_cast<std::uint16_t>(data[1] | (static_cast<std::uint16_t>(data[2]) << 8));
	const std::uint16_t value1 = static_cast<std::uint16_t>(data[3] | (static_cast<std::uint16_t>(data[4]) << 8));
	auto last = self->auxLastStatusValues.find(inputId);
	if ((last == self->auxLastStatusValues.end()) || (last->second != value1))
	{
		VT_LOGI(TAG, "Joystick állapot a buszon: bemenet %u, érték %u, állapot 0x%02x (eddig %u üzenet)", static_cast<unsigned>(inputId),
		        static_cast<unsigned>(value1), static_cast<unsigned>(data[7]), static_cast<unsigned>(self->auxStatusCount));
		self->auxLastStatusValues[inputId] = value1;
	}
}

void EspVtServer::aux_handle_message(const isobus::CANMessage &message, bool)
{
	const auto source = message.get_source_control_function();
	if (nullptr == source)
	{
		return;
	}
	const std::uint64_t sourceName = name_of(source);
	const auto &data = message.get_data();
	const std::uint32_t now = isobus::SystemTiming::get_timestamp_ms();

	switch (data[0])
	{
		case MAINTENANCE_MESSAGE:
		{
			if (data.size() < 4)
			{
				break;
			}
			AuxUnitInfo &unit = auxUnits[sourceName];
			const bool wasPresent = unit.ready && !isobus::SystemTiming::time_expired_ms(unit.lastMaintenance_ms, UNIT_TIMEOUT_MS);
			unit.modelCode = static_cast<std::uint16_t>(data[1] | (static_cast<std::uint16_t>(data[2]) << 8));
			unit.ready = (1 == data[3]);
			unit.lastMaintenance_ms = now;
			if (unit.ready && !wasPresent)
			{
				// (Újra) megjelent: a gépek elfelejtették a hozzá tartozó hozzárendeléseket, újra kell küldeni
				VT_LOGI(TAG, "Beviteli egység jelen: %016llx (modell %u)", static_cast<unsigned long long>(sourceName), static_cast<unsigned>(unit.modelCode));
				for (auto it = auxLive.begin(); it != auxLive.end();)
				{
					it = (it->second.inputUnitName == sourceName) ? auxLive.erase(it) : std::next(it);
				}
				for (auto it = auxEnabledInputs.begin(); it != auxEnabledInputs.end();)
				{
					it = (it->first == sourceName) ? auxEnabledInputs.erase(it) : std::next(it);
				}
				auxLastTick_ms = 0;
				needSidebarRefresh = true;
			}
		}
		break;

		case PREFERRED_ASSIGNMENT:
		{
			if (message.get_destination_control_function() != serverInternalControlFunction)
			{
				break;
			}
			std::vector<vt_aux::PreferredDevice> devices;
			if (vt_aux::parse_preferred_assignment(data.data(), data.size(), devices))
			{
				auxPreferred[sourceName] = devices;
				std::size_t pairs = 0;
				for (const auto &device : devices)
				{
					pairs += device.functionToInput.size();
				}
				VT_LOGI(TAG, "Kedvenc hozzárendelés a géptől %016llx: %u egység, %u funkció", static_cast<unsigned long long>(sourceName),
				        static_cast<unsigned>(devices.size()), static_cast<unsigned>(pairs));
				for (const auto &device : devices)
				{
					VT_LOGI(TAG, "  egység %016llx (modell %u, %s)", static_cast<unsigned long long>(device.name), static_cast<unsigned>(device.modelCode),
					        aux_unit_present(device.name) ? "jelen" : "NINCS jelen");
					for (const auto &pair : device.functionToInput)
					{
						VT_LOGI(TAG, "    funkció %u <- bemenet %u", static_cast<unsigned>(pair.first), static_cast<unsigned>(pair.second));
					}
				}
				auxLastTick_ms = 0;
			}
			else
			{
				VT_LOGW(TAG, "Hibás Preferred Assignment parancs (%u bájt)", static_cast<unsigned>(data.size()));
			}
		}
		break;

		case ASSIGNMENT_COMMAND:
		{
			// A gép válasza a hozzárendelési parancsra
			if ((data.size() < 4) || (message.get_destination_control_function() != serverInternalControlFunction))
			{
				break;
			}
			const std::uint16_t functionId = static_cast<std::uint16_t>(data[1] | (static_cast<std::uint16_t>(data[2]) << 8));
			const std::uint8_t errors = data[3];
			auto implement = working_set_by_name(sourceName);
			if (nullptr == implement)
			{
				break;
			}
			auto live = auxLive.find(AuxKey(implement.get(), functionId));
			if (live != auxLive.end())
			{
				// 0x02 (VT6 előtt): a funkció már hozzá volt rendelve – nem hiba
				live->second.state = (0 != (errors & 0x01)) ? AuxState::Error : AuxState::Ok;
				live->second.sent_ms = now;
				if (0 != (errors & 0x01))
				{
					VT_LOGW(TAG, "A gép elutasította a hozzárendelést (funkció %u, hiba 0x%02x)", static_cast<unsigned>(functionId), static_cast<unsigned>(errors));
				}
				else
				{
					VT_LOGI(TAG, "A gép elfogadta a hozzárendelést (funkció %u, kód 0x%02x)", static_cast<unsigned>(functionId), static_cast<unsigned>(errors));
				}
			}
		}
		break;

		case INPUT_STATUS_ENABLE:
		{
			// A beviteli egység válasza az engedélyezésre
			if (data.size() >= 5)
			{
				VT_LOGI(TAG, "Joystick válasz az engedélyezésre: bemenet %u, állapot %u, hiba 0x%02x",
				        static_cast<unsigned>(data[1] | (static_cast<std::uint16_t>(data[2]) << 8)), static_cast<unsigned>(data[3]), static_cast<unsigned>(data[4]));
			}
		}
		break;

		case INPUT_STATUS_MESSAGE:
		{
			// Tanuló módban a beviteli egység a VT-nek küldi az állapotát; 0x02 = a kezelő megnyomta
			if (!auxLearnMode || (data.size() < 8) || (message.get_destination_control_function() != serverInternalControlFunction))
			{
				break;
			}
			if (0 != (data[7] & 0x02))
			{
				auxLearned = true;
				auxLearnedUnit = sourceName;
				auxLearnedInput = static_cast<std::uint16_t>(data[1] | (static_cast<std::uint16_t>(data[2]) << 8));
			}
		}
		break;

		default:
			break;
	}
}

EspVtServer::WorkingSetPtr EspVtServer::working_set_by_name(std::uint64_t name) const
{
	for (const auto &ws : managedWorkingSetList)
	{
		if ((nullptr != ws->get_control_function()) && (name_of(ws->get_control_function()) == name))
		{
			return ws;
		}
	}
	return nullptr;
}

bool EspVtServer::aux_unit_present(std::uint64_t name) const
{
	auto unit = auxUnits.find(name);
	return (unit != auxUnits.end()) && unit->second.ready && !isobus::SystemTiming::time_expired_ms(unit->second.lastMaintenance_ms, UNIT_TIMEOUT_MS);
}

std::vector<EspVtServer::WorkingSetPtr> EspVtServer::aux_implements() const
{
	std::vector<WorkingSetPtr> result;
	for (const auto &ws : managedWorkingSetList)
	{
		if (!is_ready(ws))
		{
			continue;
		}
		for (const auto &entry : ws->get_object_tree())
		{
			if (ObjectType::AuxiliaryFunctionType2 == entry.second->get_object_type())
			{
				result.push_back(ws);
				break;
			}
		}
	}
	return result;
}

std::vector<EspVtServer::WorkingSetPtr> EspVtServer::aux_input_units() const
{
	std::vector<WorkingSetPtr> result;
	for (const auto &ws : managedWorkingSetList)
	{
		if (is_ready(ws) && !aux_inputs(ws).empty())
		{
			result.push_back(ws);
		}
	}
	return result;
}

std::vector<std::pair<std::uint16_t, std::uint8_t>> EspVtServer::aux_inputs(const WorkingSetPtr &inputUnit) const
{
	std::vector<std::pair<std::uint16_t, std::uint8_t>> result;
	if (nullptr == inputUnit)
	{
		return result;
	}
	for (const auto &entry : inputUnit->get_object_tree())
	{
		if (ObjectType::AuxiliaryInputType2 == entry.second->get_object_type())
		{
			auto input = std::static_pointer_cast<isobus::AuxiliaryInputType2>(entry.second);
			result.emplace_back(entry.first, static_cast<std::uint8_t>(input->get_function_type()));
		}
	}
	return result;
}

bool EspVtServer::aux_desired(const WorkingSetPtr &implement,
                              std::uint16_t functionId,
                              std::uint64_t &inputUnitName,
                              std::uint16_t &inputId,
                              bool &fromPreferred,
                              bool &explicitRemove) const
{
	fromPreferred = false;
	explicitRemove = false;
	const std::uint64_t implementName = name_of(implement->get_control_function());

	// 1. A kezelő választása
	for (const auto &assignment : auxAssignments)
	{
		if ((assignment.implementName == implementName) && (assignment.functionObjectId == functionId))
		{
			if (vt_aux::NULL_ID == assignment.inputObjectId)
			{
				explicitRemove = true;
				return false;
			}
			inputUnitName = assignment.inputUnitName;
			inputId = assignment.inputObjectId;
			// Ha az egység más NAME-mel (pl. más címen) jelentkezik, a modellkód alapján is megtaláljuk
			if (!aux_unit_present(inputUnitName))
			{
				for (const auto &unit : auxUnits)
				{
					if (aux_unit_present(unit.first) && (unit.second.modelCode == assignment.inputModelCode))
					{
						inputUnitName = unit.first;
						break;
					}
				}
			}
			return true;
		}
	}

	// 2. A gép kedvenc hozzárendelése
	auto preferred = auxPreferred.find(implementName);
	if (preferred == auxPreferred.end())
	{
		return false;
	}
	for (const auto &device : preferred->second)
	{
		for (const auto &pair : device.functionToInput)
		{
			if (pair.first != functionId)
			{
				continue;
			}
			inputUnitName = device.name;
			inputId = pair.second;
			fromPreferred = true;
			if (!aux_unit_present(inputUnitName))
			{
				for (const auto &unit : auxUnits)
				{
					if (aux_unit_present(unit.first) && (unit.second.modelCode == device.modelCode))
					{
						inputUnitName = unit.first;
						break;
					}
				}
			}
			return true;
		}
	}
	return false;
}

void EspVtServer::aux_send(const WorkingSetPtr &implement, std::uint16_t functionId, std::uint8_t functionType, std::uint64_t inputUnitName, std::uint16_t inputId, bool storeAsPreferred)
{
	const auto command = vt_aux::assignment_command(inputUnitName, storeAsPreferred, functionType, inputId, functionId);
	const bool sent = isobus::CANNetworkManager::CANNetwork.send_can_message(static_cast<std::uint32_t>(isobus::CANLibParameterGroupNumber::VirtualTerminalToECU),
	                                                                         command.data(),
	                                                                         static_cast<std::uint32_t>(command.size()),
	                                                                         serverInternalControlFunction,
	                                                                         implement->get_control_function(),
	                                                                         isobus::CANIdentifier::CANPriority::Priority5);
	VT_LOGI(TAG, "Hozzárendelés küldése: funkció %u <- bemenet %u (%016llx)%s", static_cast<unsigned>(functionId), static_cast<unsigned>(inputId),
	        static_cast<unsigned long long>(inputUnitName), sent ? "" : " – SIKERTELEN");
}

void EspVtServer::aux_tick()
{
	if (!isobus::SystemTiming::time_expired_ms(auxLastTick_ms, TICK_INTERVAL_MS))
	{
		return;
	}
	auxLastTick_ms = isobus::SystemTiming::get_timestamp_ms();
	const std::uint32_t now = auxLastTick_ms;

	// Eltűnt gépek bejegyzései
	for (auto it = auxLive.begin(); it != auxLive.end();)
	{
		const bool exists = std::any_of(managedWorkingSetList.begin(), managedWorkingSetList.end(), [&it](const WorkingSetPtr &ws) {
			return ws.get() == it->first.first;
		});
		it = exists ? std::next(it) : auxLive.erase(it);
	}

	for (const auto &implement : aux_implements())
	{
		auto controlFunction = implement->get_control_function();
		if ((nullptr == controlFunction) || !controlFunction->get_address_valid())
		{
			continue;
		}
		for (const auto &entry : implement->get_object_tree())
		{
			if (ObjectType::AuxiliaryFunctionType2 != entry.second->get_object_type())
			{
				continue;
			}
			const std::uint16_t functionId = entry.first;
			const auto functionType = static_cast<std::uint8_t>(std::static_pointer_cast<isobus::AuxiliaryFunctionType2>(entry.second)->get_function_type());
			std::uint64_t unitName = 0;
			std::uint16_t inputId = vt_aux::NULL_ID;
			bool fromPreferred = false;
			bool explicitRemove = false;
			const bool desired = aux_desired(implement, functionId, unitName, inputId, fromPreferred, explicitRemove);
			const AuxKey key(implement.get(), functionId);
			auto liveIt = auxLive.find(key);
			const bool haveLive = (liveIt != auxLive.end()) && (vt_aux::NULL_ID != liveIt->second.inputId);

			if (desired && aux_unit_present(unitName))
			{
				bool send = !haveLive || (liveIt->second.inputUnitName != unitName) || (liveIt->second.inputId != inputId);
				if (!send && (AuxState::Pending == liveIt->second.state) && isobus::SystemTiming::time_expired_ms(liveIt->second.sent_ms, RESPONSE_TIMEOUT_MS))
				{
					liveIt->second.state = AuxState::Error;
					liveIt->second.sent_ms = now;
				}
				else if (!send && (AuxState::Error == liveIt->second.state) && isobus::SystemTiming::time_expired_ms(liveIt->second.sent_ms, ERROR_RETRY_MS))
				{
					send = true;
				}
				if (send)
				{
					aux_send(implement, functionId, functionType, unitName, inputId, !fromPreferred);
					auxLive[key] = { unitName, inputId, AuxState::Pending, now };
				}
			}
			else if ((explicitRemove || !desired) && haveLive)
			{
				aux_send(implement, functionId, functionType, liveIt->second.inputUnitName, vt_aux::NULL_ID, true);
				auxLive[key] = { 0, vt_aux::NULL_ID, AuxState::Pending, now };
			}
		}
	}
	aux_update_input_enables();
}

// A beviteli egység csak az engedélyezett bemenetei állapotát küldi (Auxiliary Input Status Type 2
// Enable parancs a VT-től) – enélkül a gép hiába kapja meg a hozzárendelést, a gombnyomás nem jut el hozzá.
void EspVtServer::aux_update_input_enables()
{
	std::set<std::pair<std::uint64_t, std::uint16_t>> needed;
	for (const auto &live : auxLive)
	{
		if ((vt_aux::NULL_ID != live.second.inputId) && (AuxState::Error != live.second.state))
		{
			needed.insert({ live.second.inputUnitName, live.second.inputId });
		}
	}

	auto send_enable = [this](std::uint64_t unitName, std::uint16_t inputId, bool enable) {
		auto unit = working_set_by_name(unitName);
		if ((nullptr == unit) || (nullptr == unit->get_control_function()))
		{
			return false;
		}
		const std::array<std::uint8_t, 8> buffer = { INPUT_STATUS_ENABLE,
			                                           static_cast<std::uint8_t>(inputId),
			                                           static_cast<std::uint8_t>(inputId >> 8),
			                                           static_cast<std::uint8_t>(enable ? 1 : 0),
			                                           0xFF,
			                                           0xFF,
			                                           0xFF,
			                                           0xFF };
		const bool sent = isobus::CANNetworkManager::CANNetwork.send_can_message(static_cast<std::uint32_t>(isobus::CANLibParameterGroupNumber::VirtualTerminalToECU),
		                                                                         buffer.data(),
		                                                                         static_cast<std::uint32_t>(buffer.size()),
		                                                                         serverInternalControlFunction,
		                                                                         unit->get_control_function(),
		                                                                         isobus::CANIdentifier::CANPriority::Priority5);
		VT_LOGI(TAG, "Joystick bemenet %s: %u%s", enable ? "engedélyezve" : "letiltva", static_cast<unsigned>(inputId), sent ? "" : " – SIKERTELEN");
		return sent;
	};

	for (const auto &input : needed)
	{
		if ((0 == auxEnabledInputs.count(input)) && aux_unit_present(input.first) && send_enable(input.first, input.second, true))
		{
			auxEnabledInputs.insert(input);
		}
	}
	for (auto it = auxEnabledInputs.begin(); it != auxEnabledInputs.end();)
	{
		if (0 == needed.count(*it))
		{
			if (aux_unit_present(it->first))
			{
				send_enable(it->first, it->second, false);
			}
			it = auxEnabledInputs.erase(it);
		}
		else
		{
			++it;
		}
	}
}

bool EspVtServer::has_alarm(const WorkingSetPtr &workingSet) const
{
	if ((nullptr == workingSet) || !is_ready(workingSet) || (nullptr == workingSet->get_working_set_object()))
	{
		return false;
	}
	auto mask = workingSet->get_object_by_id(std::static_pointer_cast<isobus::WorkingSet>(workingSet->get_working_set_object())->get_active_mask());
	return (nullptr != mask) && (ObjectType::AlarmMask == mask->get_object_type());
}

void EspVtServer::alarm_audio_tick()
{
	if (!isobus::SystemTiming::time_expired_ms(alarmLastCheck_ms, 100))
	{
		return;
	}
	const std::uint32_t now = isobus::SystemTiming::get_timestamp_ms();
	alarmLastCheck_ms = now;

	// A legsürgetőbb aktív riasztó maszk (bármelyik gépé)
	const ManagedWorkingSet *foundWorkingSet = nullptr;
	WorkingSetPtr foundPointer;
	std::uint16_t foundMask = isobus::NULL_OBJECT_ID;
	std::uint8_t foundSignal = 3;
	std::uint8_t foundPriority = 3;
	std::size_t signature = 0;
	for (const auto &ws : managedWorkingSetList)
	{
		if (!has_alarm(ws))
		{
			continue;
		}
		const std::uint16_t maskId = std::static_pointer_cast<isobus::WorkingSet>(ws->get_working_set_object())->get_active_mask();
		auto alarmMask = std::static_pointer_cast<isobus::AlarmMask>(ws->get_object_by_id(maskId));
		signature = (signature * 31u) + reinterpret_cast<std::uintptr_t>(ws.get()) + maskId;
		const auto signal = static_cast<std::uint8_t>(alarmMask->get_signal_priority());
		if (signal < foundSignal)
		{
			foundSignal = signal;
			foundPriority = static_cast<std::uint8_t>(alarmMask->get_mask_priority());
			foundWorkingSet = ws.get();
			foundPointer = ws;
			foundMask = maskId;
		}
	}
	if (signature != alarmSetSignature)
	{
		alarmSetSignature = signature;
		needSidebarRefresh = true; // felkiáltójel az oldalsáv ikonján
	}

	if (nullptr == foundWorkingSet)
	{
		if (nullptr != alarmWorkingSet)
		{
			board::audio_signal(0, 0, 0, 0, 0); // a riasztás megszűnt: a hang is
			alarmWorkingSet = nullptr;
			alarmMaskId = isobus::NULL_OBJECT_ID;
		}
		return;
	}

	// Ismétlés: legmagasabb 2 mp, közepes 5 mp, legalacsonyabb csak egyszer
	const bool isNew = (foundWorkingSet != alarmWorkingSet) || (foundMask != alarmMaskId);

	// Új, magas vagy közepes prioritású riasztás egy másik gépen: arra a gépre váltunk, hogy látszódjon,
	// hol a baj (ISO 11783-6: a riasztó maszk a többi gép elé kerül). Csak egyszer riasztásonként,
	// a kezelő utána visszaválthat.
	if (isNew && (foundPointer != activeWorkingSet) && (foundPriority <= static_cast<std::uint8_t>(isobus::AlarmMask::Priority::Medium)))
	{
		VT_LOGI(TAG, "Riasztás a 0x%02X gépen: váltás rá", (nullptr != foundPointer->get_control_function()) ? foundPointer->get_control_function()->get_address() : 0xFE);
		activate(foundPointer);
	}
	const std::uint32_t repeat_ms = (0 == foundSignal) ? 2000u : ((1 == foundSignal) ? 5000u : 0u);
	if (isNew || ((0 != repeat_ms) && isobus::SystemTiming::time_expired_ms(alarmLastBeep_ms, repeat_ms)))
	{
		switch (foundSignal)
		{
			case 0:
				board::audio_signal(3, 3000, 150, 100, audioVolumePercent);
				break;
			case 1:
				board::audio_signal(2, 2500, 200, 150, audioVolumePercent);
				break;
			default:
				board::audio_signal(1, 2000, 200, 0, audioVolumePercent);
				break;
		}
		alarmLastBeep_ms = now;
	}
	alarmWorkingSet = foundWorkingSet;
	alarmMaskId = foundMask;
}

std::vector<EspVtServer::AuxFunctionView> EspVtServer::aux_functions(const WorkingSetPtr &implement) const
{
	std::vector<AuxFunctionView> result;
	if (nullptr == implement)
	{
		return result;
	}
	for (const auto &entry : implement->get_object_tree())
	{
		if (ObjectType::AuxiliaryFunctionType2 != entry.second->get_object_type())
		{
			continue;
		}
		AuxFunctionView view;
		view.functionId = entry.first;
		view.type = static_cast<std::uint8_t>(std::static_pointer_cast<isobus::AuxiliaryFunctionType2>(entry.second)->get_function_type());
		bool explicitRemove = false;
		if (aux_desired(implement, view.functionId, view.inputUnitName, view.inputId, view.fromPreferred, explicitRemove))
		{
			view.inputUnit = working_set_by_name(view.inputUnitName);
			if (!aux_unit_present(view.inputUnitName))
			{
				view.state = AuxState::Waiting;
			}
			else
			{
				auto live = auxLive.find(AuxKey(implement.get(), view.functionId));
				if ((live != auxLive.end()) && (live->second.inputUnitName == view.inputUnitName) && (live->second.inputId == view.inputId))
				{
					view.state = live->second.state;
				}
				else
				{
					view.state = AuxState::Pending;
				}
			}
		}
		else
		{
			view.inputId = isobus::NULL_OBJECT_ID;
		}
		result.push_back(view);
	}
	return result;
}

void EspVtServer::aux_assign(const WorkingSetPtr &implement, std::uint16_t functionId, const WorkingSetPtr &inputUnit, std::uint16_t inputId)
{
	if ((nullptr == implement) || (nullptr == implement->get_control_function()))
	{
		return;
	}
	vt_aux::Assignment assignment;
	assignment.implementName = name_of(implement->get_control_function());
	assignment.functionObjectId = functionId;
	if ((nullptr != inputUnit) && (nullptr != inputUnit->get_control_function()) && (isobus::NULL_OBJECT_ID != inputId))
	{
		assignment.inputUnitName = name_of(inputUnit->get_control_function());
		auto unit = auxUnits.find(assignment.inputUnitName);
		assignment.inputModelCode = (unit != auxUnits.end()) ? unit->second.modelCode : 0;
		assignment.inputObjectId = inputId;
	}
	auxAssignments.erase(std::remove_if(auxAssignments.begin(), auxAssignments.end(), [&assignment](const vt_aux::Assignment &a) {
		                     return (a.implementName == assignment.implementName) && (a.functionObjectId == assignment.functionObjectId);
	                     }),
	                     auxAssignments.end());
	auxAssignments.push_back(assignment);
	aux_save();
	auxLastTick_ms = 0;
	aux_tick();
}

void EspVtServer::aux_reset_to_preferred(const WorkingSetPtr &implement, std::uint16_t functionId)
{
	if ((nullptr == implement) || (nullptr == implement->get_control_function()))
	{
		return;
	}
	const std::uint64_t implementName = name_of(implement->get_control_function());
	auxAssignments.erase(std::remove_if(auxAssignments.begin(), auxAssignments.end(), [implementName, functionId](const vt_aux::Assignment &a) {
		                     return (a.implementName == implementName) && (a.functionObjectId == functionId);
	                     }),
	                     auxAssignments.end());
	aux_save();
	auxLastTick_ms = 0;
	aux_tick();
}

void EspVtServer::aux_set_learn_mode(bool enabled)
{
	auxLearnMode = enabled;
	auxLearned = false;
	if (enabled)
	{
		busyCodesBitfield = static_cast<std::uint8_t>(busyCodesBitfield | BUSY_LEARN_MODE);
	}
	else
	{
		busyCodesBitfield = static_cast<std::uint8_t>(busyCodesBitfield & ~BUSY_LEARN_MODE);
	}
}

bool EspVtServer::aux_take_learned_input(WorkingSetPtr &inputUnit, std::uint16_t &inputId)
{
	if (!auxLearned)
	{
		return false;
	}
	auxLearned = false;
	inputUnit = working_set_by_name(auxLearnedUnit);
	inputId = auxLearnedInput;
	return nullptr != inputUnit;
}

void EspVtServer::aux_load()
{
	const auto data = versionStorage.read_file(AUX_FILE);
	if (!data.empty() && !vt_aux::deserialize(data, auxAssignments))
	{
		VT_LOGW(TAG, "Sérült AUX hozzárendelés fájl, figyelmen kívül hagyva");
		auxAssignments.clear();
	}
	VT_LOGI(TAG, "%u tárolt AUX hozzárendelés", static_cast<unsigned>(auxAssignments.size()));
}

void EspVtServer::aux_save()
{
	if (!versionStorage.write_file(AUX_FILE, vt_aux::serialize(auxAssignments)))
	{
		VT_LOGE(TAG, "Az AUX hozzárendelések mentése sikertelen");
	}
}
