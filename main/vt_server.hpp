// ISOBUS Virtual Terminal szerver: az AgIsoStack++ VirtualTerminalServer ESP-s megvalósítása.
//
// Szálkezelés:
//  - Az ISOBUS task (isobus_task.cpp) a mutex() alatt hívja a CAN feldolgozást és a tick()-et.
//  - Az LVGL task (UI) a mutex() alatt olvassa az objektumfát és hívja a press_*/commit_* függvényeket.
//  - A szerver felülírt függvényei soha nem hívnak LVGL-t, csak jelzőket állítanak.
#pragma once

#include "isobus/isobus/isobus_virtual_terminal_server.hpp"

#include "vt_aux.hpp"
#include "vt_storage.hpp"

#include <atomic>
#include <map>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <string>
#include <vector>

class EspVtServer : public isobus::VirtualTerminalServer
{
public:
	using ManagedWorkingSet = isobus::VirtualTerminalServerManagedWorkingSet;
	using WorkingSetPtr = std::shared_ptr<ManagedWorkingSet>;

	struct Config
	{
		VTVersion version = VTVersion::Version4;
		std::string language = "hu";
		std::string country = "HU";
		bool dumpReceivedPools = true;
	};

	EspVtServer(std::shared_ptr<isobus::InternalControlFunction> controlFunction, VtStorage &storage, const Config &config);

	/// Inicializálás (a CAN interfész indítása után hívd)
	void start();

	/// Ciklikus frissítés. A hívó tartsa a mutex()-et!
	void tick();

	/// A közös zár (CAN feldolgozás + UI)
	std::recursive_mutex &mutex()
	{
		return serverMutex;
	}

	// ---- UI felé (mutex alatt hívandó) ----------------------------------------------

	const std::vector<WorkingSetPtr> &working_sets() const
	{
		return managedWorkingSetList;
	}

	WorkingSetPtr active_working_set() const
	{
		return activeWorkingSet;
	}

	/// true, ha a pool feldolgozva és elfogadva, megjeleníthető
	bool is_ready(const WorkingSetPtr &workingSet) const;

	/// Feltöltés közben true, progress = 0..100
	bool is_loading(const WorkingSetPtr &workingSet, float &progress) const;

	/// Kiválasztás aktívnak (oldalsáv ikon érintése)
	void activate(const WorkingSetPtr &workingSet);

	/// true, ha a gép éppen riasztó maszkot (Alarm Mask) mutat
	bool has_alarm(const WorkingSetPtr &workingSet) const;

	/// Az aktív data vagy alarm mask azonosítója (NULL_OBJECT_ID ha nincs)
	std::uint16_t active_mask_id() const;

	/// Az aktív maskhoz tartozó softkey mask azonosítója
	std::uint16_t active_soft_key_mask_id() const;

	/// Egy tetszőleges gép éppen mutatott (data/alarm) maszkja és softkey maszkja (álló, két gépes mód)
	std::uint16_t mask_id_of(const WorkingSetPtr &workingSet) const;
	std::uint16_t soft_key_mask_id_of(const WorkingSetPtr &workingSet) const;

	/// Softkey vagy Button lenyomás / felengedés
	void press_key(std::uint16_t objectId, bool isSoftKey);
	void release_key(std::uint16_t objectId, bool isSoftKey);

	/// Az összes nyomva tartott gomb felengedése (pl. érintés elveszett)
	void release_all_keys();

	/// true ha a gomb (Key/Button) éppen nyomva van
	bool is_key_held(std::uint16_t objectId) const;

	bool any_key_held() const
	{
		return !heldKeys.empty();
	}

	/// true ha a pool feldolgozása sikertelen volt (a szerver elutasította)
	bool is_rejected(const WorkingSetPtr &workingSet) const
	{
		return 0 != rejectedWorkingSets.count(workingSet);
	}

	/// Beviteli mező megnyitása / lezárása
	void open_input(std::uint16_t objectId);
	void cancel_input(std::uint16_t objectId);
	void commit_input_number(std::uint16_t objectId, std::uint32_t rawValue);
	void commit_input_list(std::uint16_t objectId, std::uint8_t index);
	void commit_input_string(std::uint16_t objectId, const std::string &vtEncodedValue);
	void toggle_input_boolean(std::uint16_t objectId);

	/// Az a beviteli mező, amit a gép (ESC parancs) lezárt; a UI ezt figyeli és bezárja a párbeszédablakot
	mutable std::atomic<std::uint16_t> abortedInputObject{ isobus::NULL_OBJECT_ID };

	/// Jelzők a UI-nak (a const felülírásokból is állíthatók)
	mutable std::atomic<bool> needRedraw{ true };
	mutable std::atomic<bool> needSidebarRefresh{ true };
	mutable std::atomic<std::uint32_t> poolsChangedCounter{ 0 };
	mutable std::atomic<bool> identifyRequested{ false }; ///< "Identify VT": a VT számát kell mutatni

	char decimal_symbol() const;

	/// A feltöltött pool hibakereső mentése: a UI task veszi át (mutex alatt), és mutex nélkül írja ki
	bool take_pending_dump(std::uint64_t &clientName, std::vector<std::vector<std::uint8_t>> &parts);

	/// Késleltetett verzió mentés (lásd VersionWriteQueue): a UI task mutex alatt átveszi,
	/// mutex nélkül kiírja (write_pending_version), majd mutex alatt lezárja
	bool take_pending_version(VersionWriteQueue::Job &job);
	void finish_pending_version(const VersionWriteQueue::Job &job, bool ok);

	VtStorage &storage()
	{
		return versionStorage;
	}

	// ---- AUX-N (joystick) hozzárendelés – mutex alatt hívandó --------------------------

	enum class AuxState : std::uint8_t
	{
		None, ///< Nincs hozzárendelve
		Waiting, ///< Van hozzárendelés, de a beviteli egység nincs jelen
		Pending, ///< Elküldve, válaszra vár
		Ok, ///< A gép elfogadta
		Error ///< A gép elutasította
	};

	struct AuxFunctionView
	{
		std::uint16_t functionId = isobus::NULL_OBJECT_ID;
		std::uint8_t type = 0;
		std::uint64_t inputUnitName = 0;
		std::uint16_t inputId = isobus::NULL_OBJECT_ID;
		WorkingSetPtr inputUnit; ///< A beviteli egység munkakészlete (ha jelen van és betöltött)
		AuxState state = AuxState::None;
		bool fromPreferred = false; ///< A gép kedvenc hozzárendelése (nem a kezelő választotta)
	};

	/// Munkakészletek AUX funkciókkal (gépek) / AUX bemenetekkel (joystickok)
	std::vector<WorkingSetPtr> aux_implements() const;
	std::vector<WorkingSetPtr> aux_input_units() const;
	std::vector<AuxFunctionView> aux_functions(const WorkingSetPtr &implement) const;

	/// A beviteli egység bemenetei (azonosító, típus)
	std::vector<std::pair<std::uint16_t, std::uint8_t>> aux_inputs(const WorkingSetPtr &inputUnit) const;

	/// Hozzárendelés a kezelő választása szerint (inputUnit == nullptr: törlés). Tárolja és elküldi.
	void aux_assign(const WorkingSetPtr &implement, std::uint16_t functionId, const WorkingSetPtr &inputUnit, std::uint16_t inputId);

	/// A kezelő választásának törlése: újra a gép kedvenc hozzárendelése érvényes
	void aux_reset_to_preferred(const WorkingSetPtr &implement, std::uint16_t functionId);

	/// Tanuló mód: a joystick gombjának megnyomására lehet kiválasztani a bemenetet
	void aux_set_learn_mode(bool enabled);

	/// A tanuló módban utoljára megnyomott bemenet (egyszer adja vissza)
	bool aux_take_learned_input(WorkingSetPtr &inputUnit, std::uint16_t &inputId);

	/// A hangjelzés hangereje (a gép Set Audio Volume parancsa, 0..100)
	std::uint8_t commanded_audio_volume() const
	{
		return audioVolumePercent;
	}

	/// PC-s előnézethez / teszthez: egy már feldolgozott munkakészlet megjelenítése CAN nélkül
	void show_offline(const WorkingSetPtr &workingSet)
	{
		managedWorkingSetList.push_back(workingSet);
		activeWorkingSet = workingSet;
		mark_changed();
	}

	// ---- VirtualTerminalServer felülírások ----------------------------------------
	bool get_is_enough_memory(std::uint32_t requestedMemory) const override;
	VTVersion get_version() const override;
	std::uint8_t get_number_of_navigation_soft_keys() const override;
	std::uint8_t get_soft_key_descriptor_x_pixel_width() const override;
	std::uint8_t get_soft_key_descriptor_y_pixel_height() const override;
	std::uint8_t get_number_of_possible_virtual_soft_keys_in_soft_key_mask() const override;
	std::uint8_t get_number_of_physical_soft_keys() const override;
	std::uint16_t get_data_mask_area_size_x_pixels() const override;
	std::uint16_t get_data_mask_area_size_y_pixels() const override;
	void suspend_working_set(std::shared_ptr<ManagedWorkingSet> workingSetWithError) override;
	SupportedWideCharsErrorCode get_supported_wide_chars(std::uint8_t codePlane,
	                                                     std::uint16_t firstWideCharInInquiryRange,
	                                                     std::uint16_t lastWideCharInInquiryRange,
	                                                     std::uint8_t &numberOfRanges,
	                                                     std::vector<std::uint8_t> &wideCharRangeArray) override;
	std::vector<std::array<std::uint8_t, 7>> get_versions(isobus::NAME clientNAME) override;
	std::vector<std::array<std::uint8_t, 32>> get_extended_versions(isobus::NAME clientNAME) override;
	std::vector<std::uint8_t> get_supported_objects() const override;
	std::vector<std::uint8_t> load_version(const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME) override;
	bool save_version(const std::vector<std::uint8_t> &objectPool, const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME) override;
	bool delete_version(const std::vector<std::uint8_t> &versionLabel, isobus::NAME clientNAME) override;
	bool delete_all_versions(std::uint8_t versionLabelLength, isobus::NAME clientNAME) override;
	bool delete_object_pool(isobus::NAME clientNAME) override;
	void handle_unexpected_working_set_shutdown(std::shared_ptr<ManagedWorkingSet> workingSet, UnexpectedShutdownReason reason) override;
	std::uint16_t abort_input(std::shared_ptr<ManagedWorkingSet> workingSet) override;
	std::uint8_t get_user_layout_datamask_bg_color() const override;
	std::uint8_t get_user_layout_softkeymask_bg_color() const override;
	void transferred_object_pool_parse_start(std::shared_ptr<ManagedWorkingSet> &workingSet) const override;
	void object_pool_parse_finished(std::shared_ptr<ManagedWorkingSet> workingSet, bool success) override;
	void select_working_set(std::shared_ptr<ManagedWorkingSet> workingSet) override;
	void object_pool_deleted(std::shared_ptr<ManagedWorkingSet> workingSet) override;
	void identify_vt() override;
	void control_audio_signal(std::uint8_t activations, std::uint16_t frequency_hz, std::uint16_t duration_ms, std::uint16_t offTimeDuration_ms, std::shared_ptr<isobus::ControlFunction> source) override;
	void set_audio_volume(std::uint8_t volumePercent, std::shared_ptr<isobus::ControlFunction> source) override;

private:
	struct HeldKey
	{
		WorkingSetPtr workingSet;
		std::uint16_t objectId = isobus::NULL_OBJECT_ID;
		std::uint16_t maskId = isobus::NULL_OBJECT_ID;
		std::uint8_t keyCode = 0;
		bool isSoftKey = false;
		std::uint32_t timestamp_ms = 0;
	};

	void stop_presenting(const WorkingSetPtr &workingSet);
	void send_key(const HeldKey &key, KeyActivationCode code);
	std::shared_ptr<isobus::VTObject> active_object(std::uint16_t objectId) const;
	std::shared_ptr<isobus::ControlFunction> active_client() const;
	void mark_changed();

	mutable std::recursive_mutex serverMutex;
	VtStorage &versionStorage;
	Config config;
	std::vector<HeldKey> heldKeys;
	std::set<WorkingSetPtr> rejectedWorkingSets;
	std::uint16_t openInputObject = isobus::NULL_OBJECT_ID;
	mutable std::vector<std::vector<std::uint8_t>> pendingDumpParts;
	mutable std::uint64_t pendingDumpName = 0;
	mutable bool pendingDump = false;
	VersionWriteQueue versionWrites;
	std::uint8_t audioVolumePercent = 100;

	// ---- AUX-N ----
	struct AuxUnitInfo
	{
		std::uint16_t modelCode = 0;
		bool ready = false;
		std::uint32_t lastMaintenance_ms = 0;
	};

	struct AuxLive
	{
		std::uint64_t inputUnitName = 0;
		std::uint16_t inputId = isobus::NULL_OBJECT_ID;
		AuxState state = AuxState::None;
		std::uint32_t sent_ms = 0;
	};

	using AuxKey = std::pair<ManagedWorkingSet *, std::uint16_t>; ///< (gép munkakészlet, funkció)

	static void aux_rx(const isobus::CANMessage &message, void *parent);
	static void aux_rx_broadcast(const isobus::CANMessage &message, void *parent);
	void aux_handle_message(const isobus::CANMessage &message, bool fromEcu);
	void aux_tick();
	void aux_update_input_enables();
	void alarm_audio_tick();
	void aux_load();
	void aux_save();
	bool aux_unit_present(std::uint64_t name) const;
	WorkingSetPtr working_set_by_name(std::uint64_t name) const;
	bool aux_desired(const WorkingSetPtr &implement, std::uint16_t functionId, std::uint64_t &inputUnitName, std::uint16_t &inputId, bool &fromPreferred, bool &explicitRemove) const;
	void aux_send(const WorkingSetPtr &implement, std::uint16_t functionId, std::uint8_t functionType, std::uint64_t inputUnitName, std::uint16_t inputId, bool storeAsPreferred);

	std::vector<vt_aux::Assignment> auxAssignments; ///< A kezelő választásai (tárolva: /vt/aux.bin)
	std::map<std::uint64_t, std::vector<vt_aux::PreferredDevice>> auxPreferred; ///< Gép NAME -> kedvenc hozzárendelés
	std::map<std::uint64_t, AuxUnitInfo> auxUnits; ///< Beviteli egységek (Maintenance üzenet alapján)
	std::map<AuxKey, AuxLive> auxLive; ///< Amit a gépnek elküldtünk
	bool auxLearnMode = false;
	bool auxLearned = false;
	std::uint64_t auxLearnedUnit = 0;
	std::uint16_t auxLearnedInput = isobus::NULL_OBJECT_ID;
	std::uint32_t auxLastTick_ms = 0;
	std::uint32_t auxStatusCount = 0;
	std::map<std::uint16_t, std::uint16_t> auxLastStatusValues; ///< Hibakereső napló: bemenetenként az utolsó érték
	std::set<std::pair<std::uint64_t, std::uint16_t>> auxEnabledInputs; ///< Bemenetek, amelyek állapotküldését engedélyeztük

	// Riasztó maszk hangjelzése
	const ManagedWorkingSet *alarmWorkingSet = nullptr;
	std::uint16_t alarmMaskId = isobus::NULL_OBJECT_ID;
	std::uint32_t alarmLastBeep_ms = 0;
	std::uint32_t alarmLastCheck_ms = 0;
	std::size_t alarmSetSignature = 0; ///< A riasztó gépek halmaza (változásra az oldalsáv frissül)
};
