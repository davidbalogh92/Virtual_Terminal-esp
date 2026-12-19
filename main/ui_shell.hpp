// A terminál saját felülete: bal oldali sáv (beállítások, gépek, fényerő), VT terület,
// beállítások oldal, állapot kijelzés. LVGL taskból hívandó.
#pragma once

#include "lvgl.h"

#include "app_settings.hpp"
#include "ui_aux.hpp"
#include "ui_input.hpp"
#include "vt_renderer.hpp"
#include "vt_server.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

class UiShell
{
public:
	void select_page(std::size_t index); ///< Beállítás csoport kiválasztása
	UiShell(EspVtServer &server, VtRenderer &renderer);

	/// A képernyő felépítése és a ciklikus frissítés indítása
	void create();

	/// Beállítások oldal megnyitása / bezárása
	void show_settings(bool show);

private:
	void create_sidebar(lv_obj_t *screen);
	void create_bottom_bar(lv_obj_t *screen); ///< Álló mód: oldalsáv helyett alsó sáv
	void create_pane(int index); ///< Álló mód: egy gép (maszk + softkey) panel
	void assign_panes(); ///< Álló mód: melyik gép melyik panelen (mutex alatt)
	void update_pane_overlays();
	int tile_size() const;
	void create_vt_area(lv_obj_t *screen);
	void create_settings(lv_obj_t *screen);
	lv_obj_t *add_page(const char *symbol, const char *tileName, const char *title); ///< Beállítás csoport (csempe + oldal)
	static void on_page_tile(lv_event_t *event);

	void tick();
	void refresh_sidebar();
	void refresh_status();
	void refresh_settings_info();
	void refresh_pool_list();
	void show_identify();

	lv_obj_t *add_row(lv_obj_t *section, const char *label);
	lv_obj_t *add_dropdown(lv_obj_t *section, const char *label, const char *options, std::uint32_t selected);
	lv_obj_t *add_textarea(lv_obj_t *section, const char *label, const std::string &value, bool password);

	static void on_timer(lv_timer_t *timer);
	static void on_settings_button(lv_event_t *event);
	static void on_working_set_tile(lv_event_t *event);
	static void on_brightness(lv_event_t *event);
	static void on_textarea_focus(lv_event_t *event);
	static void on_keyboard_done(lv_event_t *event);
	static void on_save_restart(lv_event_t *event);
	static void on_restart(lv_event_t *event);
	static void on_delete_pool(lv_event_t *event);
	static void on_delete_all_pools(lv_event_t *event);
	static void on_open_aux(lv_event_t *event);
	static void on_volume(lv_event_t *event);
	static void on_sound_test(lv_event_t *event);
	static void on_sd_switch(lv_event_t *event);
	static void on_sd_delete(lv_event_t *event);
	static void on_sd_format(lv_event_t *event);
	static void on_pane_cover(lv_event_t *event);
	static void on_swap_panes(lv_event_t *event);
	void update_sd_info();

	EspVtServer &server;
	VtRenderer &renderer;
	UiInput input;
	UiAux aux;
	AppSettings pending; ///< A beállítások oldalon szerkesztett példány

	// Oldalsáv
	lv_obj_t *sidebar = nullptr;
	lv_obj_t *settingsButton = nullptr;
	lv_obj_t *workingSetList = nullptr;
	lv_obj_t *brightnessSlider = nullptr;
	std::vector<EspVtServer::WorkingSetPtr> tileWorkingSets;

	// VT terület
	lv_obj_t *vtArea = nullptr;
	lv_obj_t *maskArea = nullptr;
	lv_obj_t *softKeyArea = nullptr;
	lv_obj_t *statusPanel = nullptr;
	lv_obj_t *statusLabel = nullptr;
	lv_obj_t *identifyOverlay = nullptr;

	// Álló, két gépes mód
	struct Pane
	{
		lv_obj_t *root = nullptr;
		lv_obj_t *mask = nullptr;
		lv_obj_t *softKeys = nullptr;
		lv_obj_t *cover = nullptr; ///< A nem aktív panelt takarja: érintésre aktívvá teszi
		lv_obj_t *frame = nullptr; ///< Az aktív panel kerete
		lv_obj_t *empty = nullptr; ///< "Nincs gép" felirat
		EspVtServer::WorkingSetPtr workingSet;
	};
	std::array<Pane, 2> panes{};
	std::unique_ptr<VtRenderer> secondRenderer;
	EspVtServer::WorkingSetPtr lastShownActive;
	EspVtServer::WorkingSetPtr overlayActive;
	bool overlaysValid = false;

	// Beállítások
	lv_obj_t *settingsView = nullptr;
	lv_obj_t *pageTiles = nullptr; ///< A csoportok csempéi (felül)
	lv_obj_t *pageArea = nullptr; ///< Az oldalak helye (a csempék alatt)
	std::vector<lv_obj_t *> pages;
	std::vector<lv_obj_t *> tiles;
	std::size_t currentPage = 0;
	lv_obj_t *uiLanguageDropdown = nullptr;
	lv_obj_t *keyboard = nullptr;
	lv_obj_t *versionDropdown = nullptr;
	lv_obj_t *languageDropdown = nullptr;
	lv_obj_t *instanceDropdown = nullptr;
	lv_obj_t *canTimingDropdown = nullptr;
	lv_obj_t *layoutDropdown = nullptr;
	lv_obj_t *wifiDropdown = nullptr;
	lv_obj_t *apPasswordArea = nullptr;
	lv_obj_t *staSsidArea = nullptr;
	lv_obj_t *staPasswordArea = nullptr;
	lv_obj_t *dumpSwitch = nullptr;
	lv_obj_t *splashSwitch = nullptr;
	lv_obj_t *volumeSlider = nullptr;
	lv_obj_t *sdInfoLabel = nullptr;
	lv_obj_t *sdLogSwitch = nullptr;
	lv_obj_t *sdCanSwitch = nullptr;
	lv_obj_t *sdFormatButton = nullptr;
	std::uint32_t sdFormatArmedMs = 0;
	std::uint32_t lastSdInfoMs = 0;
	lv_obj_t *infoLabel = nullptr;
	lv_obj_t *poolList = nullptr;

	bool settingsVisible = false;
	bool hadActiveWorkingSet = false;
	std::uint32_t lastRebuildMs = 0;
	std::uint32_t lastRebuildDurationMs = 0;
	std::uint32_t pressStartMs = 0;
	std::uint32_t lastRebuildLogMs = 0;
	std::uint32_t rebuildCount = 0;
	std::uint32_t rebuildTotalMs = 0;
	std::uint32_t rebuildMaxMs = 0;
	std::uint32_t rebuildCreated = 0;
	std::uint32_t lastSidebarMs = 0;
	std::uint32_t lastStatusMs = 0;
	std::uint32_t lastBrightnessChangeMs = 0;
	bool brightnessDirty = false;
	std::uint32_t identifyUntilMs = 0;
	std::uint32_t lastPoolsCounter = 0xFFFFFFFF;
};
