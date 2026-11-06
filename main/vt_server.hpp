// ISOBUS Virtual Terminal szerver: az AgIsoStack++ VirtualTerminalServer ESP-s megvalósítása.
//
// Szálkezelés:
//  - Az ISOBUS task (isobus_task.cpp) a mutex() alatt hívja a CAN feldolgozást és a tick()-et.
//  - Az LVGL task (UI) a mutex() alatt olvassa az objektumfát és hívja a press_*/commit_* függvényeket.
//  - A szerver felülírt függvényei soha nem hívnak LVGL-t, csak jelzőket állítanak.
#pragma once

#include "isobus/isobus/isobus_virtual_terminal_server.hpp"

#include "vt_storage.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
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

	/// Az aktív data vagy alarm mask azonosítója (NULL_OBJECT_ID ha nincs)
	std::uint16_t active_mask_id() const;

	/// Az aktív maskhoz tartozó softkey mask azonosítója
	std::uint16_t active_soft_key_mask_id() const;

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

	VtStorage &storage()
	{
		return versionStorage;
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
};
