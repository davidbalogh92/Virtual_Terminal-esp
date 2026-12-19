// A terminál saját felülete (lásd ui_shell.hpp)
#include "ui_shell.hpp"
#include "ui_text.hpp"

#include "board.hpp"
#include "isobus_task.hpp"
#include "net.h"
#include "vt_fonts.hpp"
#include "vt_layout.hpp"
#include "vt_log.hpp"
#include "vt_text.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace
{
	constexpr const char *TAG = "ui";

	const lv_color_t COLOUR_SIDEBAR = lv_color_make(0x18, 0x1c, 0x22);
	const lv_color_t COLOUR_PANEL = lv_color_make(0x22, 0x27, 0x2e);
	const lv_color_t COLOUR_ACCENT = lv_color_make(0xFF, 0xB0, 0x20);
	const lv_color_t COLOUR_TEXT = lv_color_make(0xE8, 0xE8, 0xE8);
	const lv_color_t COLOUR_DIM = lv_color_make(0x9A, 0xA4, 0xAE);
	const lv_color_t COLOUR_ALARM = lv_color_make(0xE0, 0x20, 0x20);

	constexpr int TILE_SIZE = 96;
	constexpr std::uint32_t REBUILD_INTERVAL_MS = 80;
	constexpr std::uint32_t MAX_PRESS_DEFER_MS = 1500;

	bool pointer_pressed()
	{
		for (lv_indev_t *indev = lv_indev_get_next(nullptr); nullptr != indev; indev = lv_indev_get_next(indev))
		{
			if ((LV_INDEV_TYPE_POINTER == lv_indev_get_type(indev)) && (LV_INDEV_STATE_PRESSED == lv_indev_get_state(indev)))
			{
				return true;
			}
		}
		return false;
	}
	constexpr std::uint32_t SIDEBAR_INTERVAL_MS = 300;
	constexpr std::uint32_t STATUS_INTERVAL_MS = 1000;
	constexpr std::uint32_t BRIGHTNESS_SAVE_DELAY_MS = 3000;

	struct Language
	{
		const char *code;
		const char *country;
	};
	constexpr Language LANGUAGES[] = { { "hu", "HU" }, { "en", "GB" }, { "de", "DE" } };

	lv_obj_t *plain(lv_obj_t *parent)
	{
		lv_obj_t *object = lv_obj_create(parent);
		lv_obj_remove_style_all(object);
		lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
		return object;
	}

	lv_obj_t *text(lv_obj_t *parent, const char *content, int size, lv_color_t colour, bool bold = false)
	{
		lv_obj_t *label = lv_label_create(parent);
		lv_label_set_text(label, content);
		lv_obj_set_style_text_font(label, vt_fonts::ui(size, bold), 0);
		lv_obj_set_style_text_color(label, colour, 0);
		return label;
	}

	lv_obj_t *button(lv_obj_t *parent, const char *content, lv_color_t colour)
	{
		lv_obj_t *b = lv_button_create(parent);
		lv_obj_set_style_shadow_width(b, 0, 0);
		lv_obj_set_height(b, 56);
		lv_obj_set_style_bg_color(b, colour, 0);
		lv_obj_set_style_shadow_width(b, 0, 0); // az árnyék elmosása drága (görgetésnél)
		lv_obj_set_style_pad_hor(b, 20, 0);
		lv_obj_t *label = text(b, content, 20, lv_color_white(), true);
		lv_obj_center(label);
		return b;
	}

	std::string printable_label(const std::vector<std::uint8_t> &label)
	{
		std::string out;
		for (auto c : label)
		{
			out.push_back(((c >= 0x20) && (c < 0x7F)) ? static_cast<char>(c) : '.');
		}
		return out;
	}
} // namespace

UiShell::UiShell(EspVtServer &vtServer, VtRenderer &vtRenderer) :
  server(vtServer),
  renderer(vtRenderer),
  input(vtServer, vtRenderer),
  aux(vtServer, vtRenderer)
{
}

void UiShell::create()
{
	pending = app_settings();

	lv_obj_t *screen = lv_screen_active();
	lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

	create_vt_area(screen);
	create_settings(screen);
	if (vt_layout::PORTRAIT)
	{
		create_bottom_bar(screen);
	}
	else
	{
		create_sidebar(screen);
	}

	renderer.set_areas(maskArea, softKeyArea);
	renderer.onInputRequested = [this](std::uint16_t objectId, isobus::VirtualTerminalObjectType type) {
		input.open(objectId, type);
	};
	if (vt_layout::PORTRAIT)
	{
		// Két megjelenítő: mindegyik a saját panelje gépét rajzolja
		renderer.set_source([this]() {
			return panes[0].workingSet;
		});
		secondRenderer = std::make_unique<VtRenderer>(server);
		secondRenderer->set_areas(panes[1].mask, panes[1].softKeys);
		secondRenderer->set_source([this]() {
			return panes[1].workingSet;
		});
		secondRenderer->onInputRequested = renderer.onInputRequested;
		update_pane_overlays();
	}

	lv_timer_create(on_timer, 50, this);
	refresh_status();
}

// ---- Oldalsáv ------------------------------------------------------------------------------

void UiShell::create_sidebar(lv_obj_t *screen)
{
	sidebar = plain(screen);
	lv_obj_set_pos(sidebar, 0, 0);
	lv_obj_set_size(sidebar, vt_layout::SIDEBAR_W, vt_layout::SCREEN_H);
	lv_obj_set_style_bg_color(sidebar, COLOUR_SIDEBAR, 0);
	lv_obj_set_style_bg_opa(sidebar, LV_OPA_COVER, 0);

	// Beállítások gomb (legfelül)
	settingsButton = lv_button_create(sidebar);
	lv_obj_set_style_shadow_width(settingsButton, 0, 0);
	lv_obj_set_size(settingsButton, TILE_SIZE, 64);
	lv_obj_set_pos(settingsButton, (vt_layout::SIDEBAR_W - TILE_SIZE) / 2, 8);
	lv_obj_set_style_bg_color(settingsButton, lv_color_make(0x35, 0x3d, 0x48), 0);
	lv_obj_t *gear = lv_label_create(settingsButton);
	lv_label_set_text(gear, LV_SYMBOL_SETTINGS);
	lv_obj_set_style_text_font(gear, &lv_font_montserrat_36, 0);
	lv_obj_center(gear);
	lv_obj_add_event_cb(settingsButton, on_settings_button, LV_EVENT_CLICKED, this);

	// A betöltött gépek (munkakészletek) ikonjai
	workingSetList = plain(sidebar);
	lv_obj_set_pos(workingSetList, 0, 84);
	lv_obj_set_size(workingSetList, vt_layout::SIDEBAR_W, vt_layout::SCREEN_H - 84 - 190);
	lv_obj_set_flex_flow(workingSetList, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(workingSetList, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(workingSetList, 10, 0);
	lv_obj_add_flag(workingSetList, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(workingSetList, LV_DIR_VER);

	// Gyors fényerő állító (legalul)
	lv_obj_t *sun = text(sidebar, "\xE2\x98\x80", 30, COLOUR_DIM); // ☀
	lv_obj_align(sun, LV_ALIGN_BOTTOM_MID, 0, -164);

	brightnessSlider = lv_slider_create(sidebar);
	lv_slider_set_orientation(brightnessSlider, LV_SLIDER_ORIENTATION_VERTICAL);
	lv_slider_set_range(brightnessSlider, 5, 100);
	lv_slider_set_value(brightnessSlider, app_settings().brightnessPercent, LV_ANIM_OFF);
	lv_obj_set_size(brightnessSlider, 28, 136);
	lv_obj_align(brightnessSlider, LV_ALIGN_BOTTOM_MID, 0, -16);
	lv_obj_set_style_bg_color(brightnessSlider, COLOUR_ACCENT, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(brightnessSlider, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_ext_click_area(brightnessSlider, 20);
	lv_obj_add_event_cb(brightnessSlider, on_brightness, LV_EVENT_VALUE_CHANGED, this);
}

int UiShell::tile_size() const
{
	return vt_layout::PORTRAIT ? 68 : TILE_SIZE;
}

void UiShell::refresh_sidebar()
{
	const int TILE_SIZE = tile_size();
	lv_obj_clean(workingSetList);
	tileWorkingSets.clear();

	const auto active = server.active_working_set();

	for (const auto &workingSet : server.working_sets())
	{
		const std::size_t index = tileWorkingSets.size();
		tileWorkingSets.push_back(workingSet);

		lv_obj_t *tile = plain(workingSetList);
		lv_obj_set_size(tile, TILE_SIZE, TILE_SIZE);
		lv_obj_set_style_radius(tile, 8, 0);
		lv_obj_set_style_clip_corner(tile, true, 0);
		lv_obj_set_style_bg_color(tile, COLOUR_PANEL, 0);
		lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
		lv_obj_set_style_border_width(tile, (workingSet == active) ? 4 : 1, 0);
		lv_obj_set_style_border_color(tile, (workingSet == active) ? COLOUR_ACCENT : lv_color_make(0x50, 0x58, 0x64), 0);
		lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_user_data(tile, reinterpret_cast<void *>(index));
		lv_obj_add_event_cb(tile, on_working_set_tile, LV_EVENT_CLICKED, this);

		float progress = 0.0f;
		if (server.is_ready(workingSet))
		{
			lv_obj_t *icon = plain(tile);
			lv_obj_set_size(icon, TILE_SIZE - 8, TILE_SIZE - 8);
			lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);
			lv_obj_center(icon);
			renderer.render_working_set_icon(icon, workingSet, TILE_SIZE - 8);
		}
		else if (server.is_loading(workingSet, progress))
		{
			lv_obj_t *label = text(tile, tr("Betöltés", "Loading"), 14, COLOUR_TEXT);
			lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 18);
			lv_obj_t *bar = lv_bar_create(tile);
			lv_obj_set_size(bar, TILE_SIZE - 20, 12);
			lv_obj_align(bar, LV_ALIGN_CENTER, 0, 12);
			lv_bar_set_range(bar, 0, 100);
			lv_bar_set_value(bar, static_cast<std::int32_t>(progress), LV_ANIM_OFF);
			lv_obj_set_style_bg_color(bar, COLOUR_ACCENT, LV_PART_INDICATOR);
			lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
			lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
		}
		else if (server.is_rejected(workingSet))
		{
			lv_obj_t *label = text(tile, tr("Hibás\npool", "Bad\npool"), 16, lv_color_make(0xFF, 0x60, 0x60), true);
			lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
			lv_obj_center(label);
		}
		else
		{
			lv_obj_t *label = text(tile, "...", 24, COLOUR_DIM, true);
			lv_obj_center(label);
		}

		// Riasztás: piros keret és villogó felkiáltójel, hogy látszódjon, melyik gépnél a baj
		if (server.has_alarm(workingSet))
		{
			lv_obj_set_style_border_width(tile, 4, 0);
			lv_obj_set_style_border_color(tile, COLOUR_ALARM, 0);
			lv_obj_t *badge = plain(tile);
			lv_obj_set_size(badge, 40, 40);
			lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
			lv_obj_set_style_bg_color(badge, COLOUR_ALARM, 0);
			lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
			lv_obj_set_style_border_color(badge, lv_color_white(), 0);
			lv_obj_set_style_border_width(badge, 2, 0);
			lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
			lv_obj_align(badge, LV_ALIGN_TOP_LEFT, 2, 2);
			lv_obj_t *mark = text(badge, "!", 30, lv_color_white(), true);
			lv_obj_center(mark);
			lv_obj_remove_flag(mark, LV_OBJ_FLAG_CLICKABLE);

			lv_anim_t blink;
			lv_anim_init(&blink);
			lv_anim_set_var(&blink, badge);
			lv_anim_set_values(&blink, LV_OPA_COVER, LV_OPA_20);
			lv_anim_set_duration(&blink, 400);
			lv_anim_set_reverse_duration(&blink, 400);
			lv_anim_set_repeat_count(&blink, LV_ANIM_REPEAT_INFINITE);
			lv_anim_set_exec_cb(&blink, [](void *object, std::int32_t value) {
				lv_obj_set_style_opa(static_cast<lv_obj_t *>(object), static_cast<lv_opa_t>(value), 0);
			});
			lv_anim_start(&blink);
		}

		// Forrás cím a csempe alján
		if (nullptr != workingSet->get_control_function())
		{
			char address[8];
			std::snprintf(address, sizeof(address), "%02X", workingSet->get_control_function()->get_address());
			lv_obj_t *label = text(tile, address, 11, COLOUR_DIM);
			lv_obj_align(label, LV_ALIGN_BOTTOM_RIGHT, -4, -2);
		}
	}
}

// ---- Álló, két gépes mód -------------------------------------------------------------------

void UiShell::create_bottom_bar(lv_obj_t *screen)
{
	sidebar = plain(screen);
	lv_obj_set_pos(sidebar, 0, vt_layout::SCREEN_H - vt_layout::BAR_H);
	lv_obj_set_size(sidebar, vt_layout::SCREEN_W, vt_layout::BAR_H);
	lv_obj_set_style_bg_color(sidebar, COLOUR_SIDEBAR, 0);
	lv_obj_set_style_bg_opa(sidebar, LV_OPA_COVER, 0);

	settingsButton = lv_button_create(sidebar);
	lv_obj_set_style_shadow_width(settingsButton, 0, 0);
	lv_obj_set_size(settingsButton, 84, 64);
	lv_obj_align(settingsButton, LV_ALIGN_LEFT_MID, 8, 0);
	lv_obj_set_style_bg_color(settingsButton, lv_color_make(0x35, 0x3d, 0x48), 0);
	lv_obj_t *gear = lv_label_create(settingsButton);
	lv_label_set_text(gear, LV_SYMBOL_SETTINGS);
	lv_obj_set_style_text_font(gear, &lv_font_montserrat_36, 0);
	lv_obj_center(gear);
	lv_obj_add_event_cb(settingsButton, on_settings_button, LV_EVENT_CLICKED, this);

	// Csere: a két panel gépe helyet cserél (a felső megmarad újraindítás után is)
	lv_obj_t *swap = lv_button_create(sidebar);
	lv_obj_set_style_shadow_width(swap, 0, 0);
	lv_obj_set_size(swap, 64, 64);
	lv_obj_align(swap, LV_ALIGN_LEFT_MID, 100, 0);
	lv_obj_set_style_bg_color(swap, lv_color_make(0x35, 0x3d, 0x48), 0);
	lv_obj_t *arrows = text(swap, "\xE2\x87\x85", 34, COLOUR_TEXT, true); // ⇅
	lv_obj_center(arrows);
	lv_obj_add_event_cb(swap, on_swap_panes, LV_EVENT_CLICKED, this);

	workingSetList = plain(sidebar);
	lv_obj_set_pos(workingSetList, 176, 0);
	lv_obj_set_size(workingSetList, vt_layout::SCREEN_W - 176 - 220, vt_layout::BAR_H);
	lv_obj_set_flex_flow(workingSetList, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(workingSetList, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(workingSetList, 8, 0);
	lv_obj_add_flag(workingSetList, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(workingSetList, LV_DIR_HOR);

	lv_obj_t *sun = text(sidebar, "\xE2\x98\x80", 28, COLOUR_DIM); // ☀
	lv_obj_align(sun, LV_ALIGN_RIGHT_MID, -180, 0);

	brightnessSlider = lv_slider_create(sidebar);
	lv_slider_set_range(brightnessSlider, 5, 100);
	lv_slider_set_value(brightnessSlider, app_settings().brightnessPercent, LV_ANIM_OFF);
	lv_obj_set_size(brightnessSlider, 150, 24);
	lv_obj_align(brightnessSlider, LV_ALIGN_RIGHT_MID, -16, 0);
	lv_obj_set_style_bg_color(brightnessSlider, COLOUR_ACCENT, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(brightnessSlider, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_ext_click_area(brightnessSlider, 20);
	lv_obj_add_event_cb(brightnessSlider, on_brightness, LV_EVENT_VALUE_CHANGED, this);
}

void UiShell::create_pane(int index)
{
	Pane &pane = panes[static_cast<std::size_t>(index)];
	pane.root = plain(vtArea);
	lv_obj_set_pos(pane.root, 0, index * vt_layout::PANE_H);
	lv_obj_set_size(pane.root, vt_layout::PANE_W, vt_layout::PANE_H);

	pane.mask = plain(pane.root);
	lv_obj_set_size(pane.mask, vt_layout::MASK_SIZE, vt_layout::MASK_SIZE);
	lv_obj_set_style_bg_color(pane.mask, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(pane.mask, LV_OPA_COVER, 0);

	pane.softKeys = plain(pane.root);
	lv_obj_set_pos(pane.softKeys, vt_layout::MASK_SIZE, 0);
	lv_obj_set_size(pane.softKeys, vt_layout::SOFTKEY_W, vt_layout::PANE_H);
	lv_obj_set_style_bg_color(pane.softKeys, lv_color_make(0x30, 0x30, 0x30), 0);
	lv_obj_set_style_bg_opa(pane.softKeys, LV_OPA_COVER, 0);

	pane.empty = text(pane.root, tr("Nincs több gép", "No other machine"), 24, COLOUR_DIM);
	lv_obj_center(pane.empty);

	// A nem aktív panel takarása: halványítja, és érintésre a gépet aktívvá teszi
	pane.cover = plain(pane.root);
	lv_obj_set_size(pane.cover, vt_layout::PANE_W, vt_layout::PANE_H);
	lv_obj_set_style_bg_color(pane.cover, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(pane.cover, LV_OPA_40, 0);
	lv_obj_add_flag(pane.cover, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_user_data(pane.cover, reinterpret_cast<void *>(static_cast<std::uintptr_t>(index)));
	lv_obj_add_event_cb(pane.cover, on_pane_cover, LV_EVENT_CLICKED, this);
	lv_obj_add_flag(pane.cover, LV_OBJ_FLAG_HIDDEN);

	// Az aktív panel kerete
	pane.frame = plain(pane.root);
	lv_obj_set_size(pane.frame, vt_layout::PANE_W, vt_layout::PANE_H);
	lv_obj_set_style_border_color(pane.frame, COLOUR_ACCENT, 0);
	lv_obj_set_style_border_width(pane.frame, 4, 0);
	lv_obj_set_style_bg_opa(pane.frame, LV_OPA_TRANSP, 0);
	lv_obj_remove_flag(pane.frame, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_flag(pane.frame, LV_OBJ_FLAG_HIDDEN);
}

void UiShell::assign_panes()
{
	auto selectable = [this](const EspVtServer::WorkingSetPtr &ws) {
		if ((nullptr == ws) || !server.is_ready(ws) || (nullptr == ws->get_working_set_object()))
		{
			return false;
		}
		// A gép újracsatlakozásakor a szerver új munkakészletet hoz létre, a régi kikerül a listából,
		// de magában még "kész" – a panelen nem maradhat (különben a régi, el nem frissülő képe látszik)
		const auto &list = server.working_sets();
		if (std::find(list.begin(), list.end(), ws) == list.end())
		{
			return false;
		}
		return std::static_pointer_cast<isobus::WorkingSet>(ws->get_working_set_object())->get_selectable();
	};
	auto name_of = [](const EspVtServer::WorkingSetPtr &ws) -> std::uint64_t {
		return (nullptr != ws->get_control_function()) ? ws->get_control_function()->get_NAME().get_full_name() : 0u;
	};
	auto shown = [this](const EspVtServer::WorkingSetPtr &ws) {
		return (ws == panes[0].workingSet) || (ws == panes[1].workingSet);
	};

	bool changed = false;
	for (auto &pane : panes)
	{
		if ((nullptr != pane.workingSet) && !selectable(pane.workingSet))
		{
			pane.workingSet.reset();
			changed = true;
		}
	}

	// Az aktív gép mindig látszik: ha nincs panelen, a másik (nem a legutóbb aktív) panel helyére kerül
	auto active = server.active_working_set();
	if (selectable(active) && !shown(active))
	{
		std::size_t index = 0;
		if (nullptr == panes[0].workingSet)
		{
			index = 0;
		}
		else if (nullptr == panes[1].workingSet)
		{
			index = 1;
		}
		else
		{
			index = (panes[0].workingSet == lastShownActive) ? 1u : 0u;
		}
		panes[index].workingSet = active;
		changed = true;
	}
	if (selectable(active))
	{
		lastShownActive = active;
	}
	else if ((nullptr != lastShownActive) && !selectable(lastShownActive))
	{
		lastShownActive.reset();
	}

	// Üres panel: a többi kiválasztható gép közül
	for (const auto &ws : server.working_sets())
	{
		if (!selectable(ws) || shown(ws))
		{
			continue;
		}
		for (auto &pane : panes)
		{
			if (nullptr == pane.workingSet)
			{
				pane.workingSet = ws;
				changed = true;
				break;
			}
		}
	}

	// A kezelő által felülre választott gép felül marad
	const std::uint64_t topName = app_settings().topWorkingSetName;
	if ((0u != topName) && (nullptr != panes[1].workingSet) && (name_of(panes[1].workingSet) == topName) &&
	    ((nullptr == panes[0].workingSet) || (name_of(panes[0].workingSet) != topName)))
	{
		std::swap(panes[0].workingSet, panes[1].workingSet);
		changed = true;
	}

	if (changed)
	{
		server.needRedraw = true;
		overlaysValid = false;
	}
	if (!overlaysValid || (overlayActive != active))
	{
		update_pane_overlays();
	}
}

void UiShell::update_pane_overlays()
{
	const auto active = server.active_working_set();
	for (auto &pane : panes)
	{
		if (nullptr == pane.root)
		{
			continue;
		}
		const bool filled = (nullptr != pane.workingSet);
		const bool isActive = filled && (pane.workingSet == active);
		if (filled && !isActive)
		{
			lv_obj_remove_flag(pane.cover, LV_OBJ_FLAG_HIDDEN);
		}
		else
		{
			lv_obj_add_flag(pane.cover, LV_OBJ_FLAG_HIDDEN);
		}
		if (isActive)
		{
			lv_obj_remove_flag(pane.frame, LV_OBJ_FLAG_HIDDEN);
		}
		else
		{
			lv_obj_add_flag(pane.frame, LV_OBJ_FLAG_HIDDEN);
		}
		if (filled)
		{
			lv_obj_add_flag(pane.empty, LV_OBJ_FLAG_HIDDEN);
		}
		else
		{
			lv_obj_remove_flag(pane.empty, LV_OBJ_FLAG_HIDDEN);
		}
	}
	overlayActive = active;
	overlaysValid = true;
}

void UiShell::on_pane_cover(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto *cover = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	const auto index = static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(cover)));
	if (index >= self->panes.size())
	{
		return;
	}
	std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
	self->server.activate(self->panes[index].workingSet);
	self->update_pane_overlays();
}

void UiShell::on_swap_panes(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
	std::swap(self->panes[0].workingSet, self->panes[1].workingSet);
	const auto &top = self->panes[0].workingSet;
	app_settings().topWorkingSetName = ((nullptr != top) && (nullptr != top->get_control_function())) ? top->get_control_function()->get_NAME().get_full_name() : 0u;
	self->pending.topWorkingSetName = app_settings().topWorkingSetName;
	app_settings_save();
	self->server.needRedraw = true;
	self->update_pane_overlays();
}

// ---- VT terület -------------------------------------------------------------------------

void UiShell::create_vt_area(lv_obj_t *screen)
{
	vtArea = plain(screen);
	lv_obj_set_pos(vtArea, vt_layout::CONTENT_X, vt_layout::CONTENT_Y);
	lv_obj_set_size(vtArea, vt_layout::CONTENT_W, vt_layout::CONTENT_H);

	if (vt_layout::PORTRAIT)
	{
		create_pane(0);
		create_pane(1);
		maskArea = panes[0].mask;
		softKeyArea = panes[0].softKeys;
	}
	else
	{
		maskArea = plain(vtArea);
		lv_obj_set_pos(maskArea, 0, 0);
		lv_obj_set_size(maskArea, vt_layout::MASK_SIZE, vt_layout::MASK_SIZE);
		lv_obj_set_style_bg_color(maskArea, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(maskArea, LV_OPA_COVER, 0);

		softKeyArea = plain(vtArea);
		lv_obj_set_pos(softKeyArea, vt_layout::MASK_SIZE, 0);
		lv_obj_set_size(softKeyArea, vt_layout::SOFTKEY_W, vt_layout::PANE_H);
		lv_obj_set_style_bg_color(softKeyArea, lv_color_make(0x30, 0x30, 0x30), 0);
		lv_obj_set_style_bg_opa(softKeyArea, LV_OPA_COVER, 0);
	}

	// Állapot panel, amikor nincs aktív gép
	statusPanel = plain(vtArea);
	lv_obj_set_size(statusPanel, vt_layout::CONTENT_W, vt_layout::CONTENT_H);
	lv_obj_set_style_bg_color(statusPanel, lv_color_make(0x10, 0x13, 0x17), 0);
	lv_obj_set_style_bg_opa(statusPanel, LV_OPA_COVER, 0);

	lv_obj_t *title = text(statusPanel, "ISOBUS Virtual Terminal", 36, COLOUR_TEXT, true);
	lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 120);
	statusLabel = text(statusPanel, "", 22, COLOUR_DIM);
	lv_obj_set_style_text_align(statusLabel, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 200);
}

void UiShell::refresh_status()
{
	const auto can = isobus_task::status();
	net_status_t net;
	net_get_status(&net);

	char buffer[400];
	std::string wifi = tr("Wi-Fi: kikapcsolva", "Wi-Fi: off");
	if (NET_MODE_OFF != net.mode)
	{
		wifi = std::string("Wi-Fi: ") + net.ssid + (net.connected ? (std::string("  (http://") + net.ip + ")") : std::string(tr("  (nincs kapcsolat)", "  (not connected)")));
	}
	std::snprintf(buffer,
	              sizeof(buffer),
	              tr("Várakozás ISOBUS gépre...\n\nCAN: %s   cím: %s   buszterhelés: %.0f%%\nVT%u, verzió %u\n%s", "Waiting for an ISOBUS machine...\n\nCAN: %s   address: %s   bus load: %.0f%%\nVT%u, version %u\n%s"),
	              can.canRunning ? (can.diagnosis.empty() ? tr("rendben", "OK") : can.diagnosis.c_str()) : tr("HIBA", "ERROR"),
	              can.addressValid ? (std::string("0x") + vt_text::hex_encode(&can.address, 1)).c_str() : "nincs",
	              static_cast<double>(can.busloadPercent),
	              static_cast<unsigned>(app_settings().vtFunctionInstance + 1),
	              static_cast<unsigned>(app_settings().vtVersion),
	              wifi.c_str());
	lv_label_set_text(statusLabel, buffer);
}

void UiShell::show_identify()
{
	if (nullptr == identifyOverlay)
	{
		identifyOverlay = plain(lv_layer_top());
		lv_obj_set_size(identifyOverlay, 360, 240);
		lv_obj_center(identifyOverlay);
		lv_obj_set_style_bg_color(identifyOverlay, COLOUR_ACCENT, 0);
		lv_obj_set_style_bg_opa(identifyOverlay, LV_OPA_COVER, 0);
		lv_obj_set_style_radius(identifyOverlay, 16, 0);
		lv_obj_remove_flag(identifyOverlay, LV_OBJ_FLAG_CLICKABLE);
		char number[8];
		std::snprintf(number, sizeof(number), "VT%u", static_cast<unsigned>(app_settings().vtFunctionInstance + 1));
		lv_obj_t *label = text(identifyOverlay, number, 120, lv_color_black(), true);
		lv_obj_center(label);
	}
	lv_obj_remove_flag(identifyOverlay, LV_OBJ_FLAG_HIDDEN);
	identifyUntilMs = lv_tick_get() + 3000;
}

// ---- Beállítások ----------------------------------------------------------------------------

lv_obj_t *UiShell::add_page(const char *symbol, const char *tileName, const char *title)
{
	// Csempe: ikon + felirat; érintésre a csoport oldala jelenik meg
	lv_obj_t *tile = lv_button_create(pageTiles);
	lv_obj_set_style_shadow_width(tile, 0, 0);
	const int perRow = vt_layout::PORTRAIT ? 4 : 8;
	const int tileWidth = (vt_layout::CONTENT_W - 2 * 12 - (perRow - 1) * 8) / perRow;
	lv_obj_set_size(tile, tileWidth, 92);
	lv_obj_set_style_bg_color(tile, COLOUR_PANEL, 0);
	lv_obj_set_style_bg_color(tile, lv_color_make(0x3A, 0x33, 0x20), LV_STATE_CHECKED);
	lv_obj_set_style_border_color(tile, COLOUR_ACCENT, LV_STATE_CHECKED);
	lv_obj_set_style_border_width(tile, 3, LV_STATE_CHECKED);
	lv_obj_set_style_shadow_width(tile, 0, 0);
	lv_obj_set_style_radius(tile, 10, 0);
	lv_obj_set_style_pad_all(tile, 4, 0);
	lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(tile, 4, 0);
	lv_obj_t *icon = lv_label_create(tile);
	lv_label_set_text(icon, symbol);
	lv_obj_set_style_text_font(icon, &lv_font_montserrat_36, 0);
	lv_obj_set_style_text_color(icon, COLOUR_ACCENT, 0);
	lv_obj_t *caption = text(tile, tileName, 18, COLOUR_TEXT);
	lv_obj_set_width(caption, lv_pct(100));
	lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(caption, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_set_user_data(tile, reinterpret_cast<void *>(static_cast<std::uintptr_t>(pages.size())));
	lv_obj_add_event_cb(tile, on_page_tile, LV_EVENT_CLICKED, this);
	tiles.push_back(tile);

	// Oldal: csak ez az egy csoport, a legtöbb görgetés nélkül elfér
	lv_obj_t *page = lv_obj_create(pageArea);
	lv_obj_set_size(page, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(page, COLOUR_PANEL, 0);
	lv_obj_set_style_border_width(page, 0, 0);
	lv_obj_set_style_radius(page, 10, 0);
	lv_obj_set_style_pad_all(page, 16, 0);
	lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(page, 12, 0);
	lv_obj_set_scroll_dir(page, LV_DIR_VER);
	lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
	text(page, title, 24, COLOUR_ACCENT, true);
	pages.push_back(page);
	return page;
}

void UiShell::select_page(std::size_t index)
{
	if (index >= pages.size())
	{
		return;
	}
	currentPage = index;
	for (std::size_t i = 0; i < pages.size(); i++)
	{
		if (i == index)
		{
			lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
			lv_obj_add_state(tiles[i], LV_STATE_CHECKED);
			lv_obj_scroll_to_y(pages[i], 0, LV_ANIM_OFF);
		}
		else
		{
			lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
			lv_obj_remove_state(tiles[i], LV_STATE_CHECKED);
		}
	}
}

void UiShell::on_page_tile(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto *tile = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	self->select_page(static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(tile))));
}

lv_obj_t *UiShell::add_row(lv_obj_t *section, const char *label)
{
	lv_obj_t *row = plain(section);
	lv_obj_set_width(row, lv_pct(100));
	lv_obj_set_height(row, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	text(row, label, 20, COLOUR_TEXT);
	return row;
}

lv_obj_t *UiShell::add_dropdown(lv_obj_t *section, const char *label, const char *options, std::uint32_t selected)
{
	lv_obj_t *row = add_row(section, label);
	lv_obj_t *dropdown = lv_dropdown_create(row);
	lv_dropdown_set_options(dropdown, options);
	lv_dropdown_set_selected(dropdown, selected);
	lv_obj_set_width(dropdown, 360);
	lv_obj_set_style_text_font(dropdown, vt_fonts::ui(20), 0);
	lv_obj_set_style_text_font(lv_dropdown_get_list(dropdown), vt_fonts::ui(22), 0);
	return dropdown;
}

lv_obj_t *UiShell::add_textarea(lv_obj_t *section, const char *label, const std::string &value, bool password)
{
	lv_obj_t *row = add_row(section, label);
	lv_obj_t *area = lv_textarea_create(row);
	lv_textarea_set_one_line(area, true);
	lv_textarea_set_password_mode(area, password);
	lv_textarea_set_text(area, value.c_str());
	lv_obj_set_width(area, 360);
	lv_obj_set_style_text_font(area, vt_fonts::ui(20), 0);
	lv_obj_add_event_cb(area, on_textarea_focus, LV_EVENT_ALL, this);
	return area;
}

void UiShell::create_settings(lv_obj_t *screen)
{
	settingsView = lv_obj_create(screen);
	lv_obj_set_pos(settingsView, vt_layout::CONTENT_X, vt_layout::CONTENT_Y);
	lv_obj_set_size(settingsView, vt_layout::CONTENT_W, vt_layout::CONTENT_H);
	lv_obj_set_style_bg_color(settingsView, lv_color_make(0x14, 0x17, 0x1c), 0);
	lv_obj_set_style_border_width(settingsView, 0, 0);
	lv_obj_set_style_radius(settingsView, 0, 0);
	lv_obj_set_style_pad_all(settingsView, 12, 0);
	lv_obj_set_style_pad_row(settingsView, 10, 0);
	lv_obj_set_flex_flow(settingsView, LV_FLEX_FLOW_COLUMN);
	lv_obj_remove_flag(settingsView, LV_OBJ_FLAG_SCROLLABLE); // csak az oldalak görögnek, ha kell
	lv_obj_add_flag(settingsView, LV_OBJ_FLAG_HIDDEN);

	// Csoport csempék (fekvőben egy sor, állóban kettő)
	pageTiles = plain(settingsView);
	lv_obj_set_width(pageTiles, lv_pct(100));
	lv_obj_set_height(pageTiles, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(pageTiles, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_column(pageTiles, 8, 0);
	lv_obj_set_style_pad_row(pageTiles, 8, 0);

	pageArea = plain(settingsView);
	lv_obj_set_width(pageArea, lv_pct(100));
	lv_obj_set_flex_grow(pageArea, 1);

	// -- Terminál --
	lv_obj_t *terminal = add_page(LV_SYMBOL_HOME, tr("Terminál", "Terminal"), tr("Terminál", "Terminal"));
	std::uint32_t languageIndex = 0;
	for (std::uint32_t i = 0; i < (sizeof(LANGUAGES) / sizeof(LANGUAGES[0])); i++)
	{
		if (pending.language == LANGUAGES[i].code)
		{
			languageIndex = i;
		}
	}
	uiLanguageDropdown = add_dropdown(terminal, tr("Menü nyelve", "Menu language"), "Magyar\nEnglish", (1u == pending.uiLanguage) ? 1u : 0u);
	languageDropdown = add_dropdown(terminal, tr("Nyelv (a gépeknek küldve)", "Language (sent to machines)"), "Magyar\nEnglish\nDeutsch", languageIndex);
	lv_obj_t *splashRow = add_row(terminal, tr("Indulóképernyő", "Splash screen"));
	splashSwitch = lv_switch_create(splashRow);
	lv_obj_set_size(splashSwitch, 70, 36);
	if (pending.showSplash)
	{
		lv_obj_add_state(splashSwitch, LV_STATE_CHECKED);
	}
	if (board::display_rotation_supported())
	{
		layoutDropdown = add_dropdown(terminal, tr("Elrendezés", "Layout"), tr("Fekvő - 1 gép\nÁlló - 2 gép", "Landscape - 1 machine\nPortrait - 2 machines"),
		                              pending.portraitLayout ? 1u : 0u);
		// Azonnal érvényes (az érintés is vele fordul), külön mentés nélkül megmarad
		lv_obj_t *flipRow = add_row(terminal, tr("Kijelző fejjel lefelé (180°)", "Display upside down (180°)"));
		lv_obj_t *flipSwitch = lv_switch_create(flipRow);
		lv_obj_set_size(flipSwitch, 70, 36);
		if (board::display_flipped())
		{
			lv_obj_add_state(flipSwitch, LV_STATE_CHECKED);
		}
		lv_obj_add_event_cb(
		  flipSwitch,
		  [](lv_event_t *event) {
			  lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(event));
			  board::set_display_flipped(lv_obj_has_state(target, LV_STATE_CHECKED));
		  },
		  LV_EVENT_VALUE_CHANGED,
		  nullptr);
	}

	// -- ISOBUS / CAN --
	lv_obj_t *isobusPage = add_page(LV_SYMBOL_SHUFFLE, "ISOBUS", "ISOBUS / CAN");
	versionDropdown = add_dropdown(isobusPage, tr("Jelentett VT verzió", "Reported VT version"), "VT3\nVT4\nVT5\nVT6", static_cast<std::uint32_t>(pending.vtVersion - 3));
	instanceDropdown = add_dropdown(isobusPage, tr("Terminál száma", "Terminal number"), "VT1\nVT2\nVT3\nVT4", pending.vtFunctionInstance);
	canTimingDropdown = add_dropdown(isobusPage, tr("CAN időzítés", "CAN timing"),
	                                 tr("ISOBUS (87,5%)\nISOBUS tűrő (SJW 2)\nESP alap (régi)", "ISOBUS (87.5%)\nISOBUS tolerant (SJW 2)\nESP default (old)"), pending.canTiming);

	// -- Wi-Fi --
	lv_obj_t *wifi = add_page(LV_SYMBOL_WIFI, "Wi-Fi", tr("Wi-Fi és frissítés", "Wi-Fi and update"));
	wifiDropdown = add_dropdown(wifi, tr("Wi-Fi mód", "Wi-Fi mode"), tr("Kikapcsolva\nSaját hálózat (AP)\nCsatlakozás hálózathoz", "Off\nOwn network (AP)\nJoin a network"),
	                            static_cast<std::uint32_t>(pending.wifiMode));
	apPasswordArea = add_textarea(wifi, tr("Saját hálózat jelszava", "Own network password"), pending.apPassword, false);
	staSsidArea = add_textarea(wifi, tr("Hálózat neve (kliens)", "Network name (client)"), pending.staSsid, false);
	staPasswordArea = add_textarea(wifi, tr("Hálózat jelszava (kliens)", "Network password (client)"), pending.staPassword, true);
	lv_obj_t *otaHint = text(wifi,
	                         tr("Frissítés: csatlakozz a terminál Wi-Fi hálózatára, nyisd meg böngészőben a 192.168.4.1 címet (vagy az Infó oldalon látható címet), és töltsd fel az app .bin fájlt.",
	                            "Update: join the terminal's Wi-Fi network, open 192.168.4.1 (or the address on the Info page) in a browser and upload the app .bin file."),
	                         16, COLOUR_DIM);
	lv_label_set_long_mode(otaHint, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(otaHint, lv_pct(100));

	// -- Mentett poolok --
	lv_obj_t *pools = add_page(LV_SYMBOL_DIRECTORY, tr("Poolok", "Pools"), tr("Mentett object poolok", "Stored object pools"));
	poolList = plain(pools);
	lv_obj_set_width(poolList, lv_pct(100));
	lv_obj_set_height(poolList, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(poolList, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(poolList, 6, 0);
	lv_obj_t *deleteAll = button(pools, tr("Összes mentett pool törlése", "Delete all stored pools"), lv_color_make(0x80, 0x30, 0x30));
	lv_obj_add_event_cb(deleteAll, on_delete_all_pools, LV_EVENT_CLICKED, this);

	// -- Joystick (AUX-N) --
	lv_obj_t *auxSection = add_page(LV_SYMBOL_GPS, "AUX-N", "Joystick (AUX-N)");
	lv_obj_t *auxText = text(auxSection,
	                         tr("A joystick gombjainak hozzárendelése a gépek funkcióihoz. A hozzárendelést a terminál megjegyzi, és minden indításkor elküldi a gépnek.",
	                            "Assign joystick buttons to machine functions. The terminal remembers the assignments and sends them to the machine at every start."),
	                         18, COLOUR_DIM);
	lv_label_set_long_mode(auxText, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(auxText, lv_pct(100));
	lv_obj_t *auxButton = button(auxSection, tr(LV_SYMBOL_SHUFFLE " Hozzárendelések", LV_SYMBOL_SHUFFLE " Assignments"), lv_color_make(0x2E, 0x6D, 0xB4));
	lv_obj_add_event_cb(auxButton, on_open_aux, LV_EVENT_CLICKED, this);

	// -- Hang --
	lv_obj_t *sound = add_page(LV_SYMBOL_VOLUME_MAX, tr("Hang", "Sound"), tr("Hangjelzés", "Sound"));
	lv_obj_t *volumeRow = add_row(sound, tr("Hangerő", "Volume"));
	volumeSlider = lv_slider_create(volumeRow);
	lv_obj_set_width(volumeSlider, 300);
	lv_slider_set_range(volumeSlider, 0, 100);
	lv_slider_set_value(volumeSlider, pending.audioVolume, LV_ANIM_OFF);
	lv_obj_add_event_cb(volumeSlider, on_volume, LV_EVENT_VALUE_CHANGED, this);
	lv_obj_t *testButton = button(sound, tr(LV_SYMBOL_VOLUME_MAX " Hangpróba", LV_SYMBOL_VOLUME_MAX " Sound test"), lv_color_make(0x3A, 0x41, 0x4A));
	lv_obj_add_event_cb(testButton, on_sound_test, LV_EVENT_CLICKED, this);

	// -- SD-kártya --
	lv_obj_t *sd = add_page(LV_SYMBOL_SD_CARD, "SD", tr("SD-kártya (napló)", "SD card (log)"));
	sdInfoLabel = text(sd, "", 18, COLOUR_DIM);
	lv_label_set_long_mode(sdInfoLabel, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(sdInfoLabel, lv_pct(100));
	lv_obj_t *sdLogRow = add_row(sd, tr("Napló mentése a kártyára", "Save log to the card"));
	sdLogSwitch = lv_switch_create(sdLogRow);
	lv_obj_set_size(sdLogSwitch, 70, 36);
	if (pending.sdLog)
	{
		lv_obj_add_state(sdLogSwitch, LV_STATE_CHECKED);
	}
	lv_obj_add_event_cb(sdLogSwitch, on_sd_switch, LV_EVENT_VALUE_CHANGED, this);
	lv_obj_t *sdCanRow = add_row(sd, tr("CAN forgalom mentése (hibakereséshez)", "Save CAN traffic (for debugging)"));
	sdCanSwitch = lv_switch_create(sdCanRow);
	lv_obj_set_size(sdCanSwitch, 70, 36);
	if (pending.sdCanTrace)
	{
		lv_obj_add_state(sdCanSwitch, LV_STATE_CHECKED);
	}
	lv_obj_add_event_cb(sdCanSwitch, on_sd_switch, LV_EVENT_VALUE_CHANGED, this);
	lv_obj_t *sdButtons = plain(sd);
	lv_obj_set_width(sdButtons, lv_pct(100));
	lv_obj_set_height(sdButtons, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(sdButtons, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_column(sdButtons, 12, 0);
	lv_obj_set_style_pad_row(sdButtons, 12, 0);
	lv_obj_t *sdDelete = button(sdButtons, tr(LV_SYMBOL_TRASH " Régi naplók törlése", LV_SYMBOL_TRASH " Delete old logs"), lv_color_make(0x80, 0x30, 0x30));
	lv_obj_add_event_cb(sdDelete, on_sd_delete, LV_EVENT_CLICKED, this);
	sdFormatButton = button(sdButtons, tr(LV_SYMBOL_SD_CARD " Kártya formázása (FAT32)", LV_SYMBOL_SD_CARD " Format card (FAT32)"), lv_color_make(0x80, 0x30, 0x30));
	lv_obj_add_event_cb(sdFormatButton, on_sd_format, LV_EVENT_CLICKED, this);
	update_sd_info();

	// -- Infó / hibakeresés --
	lv_obj_t *debug = add_page(LV_SYMBOL_EYE_OPEN, tr("Infó", "Info"), tr("Infó és hibakeresés", "Info and debugging"));
	infoLabel = text(debug, "", 18, COLOUR_DIM);
	lv_label_set_long_mode(infoLabel, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(infoLabel, lv_pct(100));
	lv_obj_t *dumpRow = add_row(debug, tr("Feltöltött poolok mentése (dump)", "Save uploaded pools (dump)"));
	dumpSwitch = lv_switch_create(dumpRow);
	lv_obj_set_size(dumpSwitch, 70, 36);
	if (pending.dumpReceivedPools)
	{
		lv_obj_add_state(dumpSwitch, LV_STATE_CHECKED);
	}
	lv_obj_t *credits = text(debug, tr("HOME MADE VT  ·  Készítette: Balogh Dávid & Claude", "HOME MADE VT  ·  Made by Dávid Balogh & Claude"), 18, COLOUR_DIM);
	lv_obj_set_width(credits, lv_pct(100));
	lv_obj_set_style_text_align(credits, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_top(credits, 12, 0);

	// -- Gombok (mindig látszanak) --
	lv_obj_t *buttons = plain(settingsView);
	lv_obj_set_width(buttons, lv_pct(100));
	lv_obj_set_height(buttons, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(buttons, 16, 0);
	lv_obj_t *save = button(buttons, tr("Mentés és újraindítás", "Save and restart"), lv_color_make(0x2E, 0x7D, 0x32));
	lv_obj_add_event_cb(save, on_save_restart, LV_EVENT_CLICKED, this);
	lv_obj_t *restart = button(buttons, tr("Újraindítás", "Restart"), lv_color_make(0x45, 0x4f, 0x5a));
	lv_obj_add_event_cb(restart, on_restart, LV_EVENT_CLICKED, this);

	select_page(0);

	// Billentyűzet a szövegmezőkhöz (a képernyő alján, csak szerkesztéskor)
	keyboard = lv_keyboard_create(lv_layer_top());
	lv_obj_set_size(keyboard, vt_layout::CONTENT_W, 280);
	lv_obj_align(keyboard, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
	lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_28, 0);
	lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(keyboard, on_keyboard_done, LV_EVENT_ALL, this);
}

void UiShell::show_settings(bool show)
{
	settingsVisible = show;
	if (show)
	{
		lv_obj_remove_flag(settingsView, LV_OBJ_FLAG_HIDDEN);
		select_page(currentPage);
		lastPoolsCounter = 0xFFFFFFFF; // lista frissítés
		refresh_settings_info();
	}
	else
	{
		aux.close();
		lv_obj_add_flag(settingsView, LV_OBJ_FLAG_HIDDEN);
		lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
		server.needRedraw = true;
	}
	lv_obj_set_style_bg_color(settingsButton, show ? COLOUR_ACCENT : lv_color_make(0x35, 0x3d, 0x48), 0);
}

void UiShell::refresh_settings_info()
{
	const auto can = isobus_task::status();
	net_status_t net;
	net_get_status(&net);

	std::size_t objects = 0;
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		auto active = server.active_working_set();
		if (nullptr != active)
		{
			objects = active->get_object_tree().size();
		}
	}

	char buffer[600];
	std::snprintf(buffer,
	              sizeof(buffer),
	              tr("Firmware: %s (%s)\nChip: %s\nCAN: %s, saját cím: 0x%02X, buszterhelés: %.0f%%\n"
	                 "CAN keretek: fogadott %u, adási hiba %u, vételi hiba %u, buszhiba %u\n"
	                 "Wi-Fi: %s  IP: %s  %s\nWeb / OTA: http://%s\n"
	                 "Szabad RAM: %u kB, PSRAM: %u kB\nAktív pool objektumai: %u, helykitöltő: %u",
	                 "Firmware: %s (%s)\nChip: %s\nCAN: %s, own address: 0x%02X, bus load: %.0f%%\n"
	                 "CAN frames: received %u, tx errors %u, rx errors %u, bus errors %u\n"
	                 "Wi-Fi: %s  IP: %s  %s\nWeb / OTA: http://%s\n"
	                 "Free RAM: %u kB, PSRAM: %u kB\nActive pool objects: %u, placeholders: %u"),
	              board::firmware_version().c_str(),
	              board::board_name().c_str(),
	              board::chip_description().c_str(),
	              can.canRunning ? (can.diagnosis.empty() ? tr("rendben", "OK") : can.diagnosis.c_str()) : tr("HIBA", "ERROR"),
	              static_cast<unsigned>(can.address),
	              static_cast<double>(can.busloadPercent),
	              static_cast<unsigned>(can.framesReceived),
	              static_cast<unsigned>(can.txErrors),
	              static_cast<unsigned>(can.rxErrors),
	              static_cast<unsigned>(can.busErrors),
	              (NET_MODE_OFF == net.mode) ? tr("ki", "off") : net.ssid,
	              net.ip,
	              (net.ota_progress_percent >= 0) ? tr("(OTA folyamatban)", "(OTA in progress)") : "",
	              net.ip,
	              static_cast<unsigned>(board::free_internal_ram() / 1024u),
	              static_cast<unsigned>(board::free_psram() / 1024u),
	              static_cast<unsigned>(objects),
	              static_cast<unsigned>(renderer.unsupported_count()));
	lv_label_set_text(infoLabel, buffer);
}

void UiShell::refresh_pool_list()
{
	lv_obj_clean(poolList);
	const auto pools = server.storage().list_all();
	if (pools.empty())
	{
		text(poolList, tr("Nincs mentett pool.", "No stored pools."), 18, COLOUR_DIM);
		return;
	}
	for (std::size_t i = 0; i < pools.size(); i++)
	{
		const auto &pool = pools[i];
		lv_obj_t *row = plain(poolList);
		lv_obj_set_width(row, lv_pct(100));
		lv_obj_set_height(row, LV_SIZE_CONTENT);
		lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
		lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

		char description[160];
		std::snprintf(description, sizeof(description), "%s  \"%s\"  %u kB", pool.clientName.c_str(), printable_label(pool.label).c_str(), static_cast<unsigned>((pool.sizeBytes + 1023u) / 1024u));
		text(row, description, 17, COLOUR_TEXT);

		lv_obj_t *remove = lv_button_create(row);
		lv_obj_set_style_shadow_width(remove, 0, 0);
		lv_obj_set_size(remove, 120, 44);
		lv_obj_set_style_bg_color(remove, lv_color_make(0x80, 0x30, 0x30), 0);
		lv_obj_t *label = text(remove, tr("Törlés", "Delete"), 18, lv_color_white(), true);
		lv_obj_center(label);
		// Az elérési út a gomb törlésekor felszabadul
		auto *path = new std::string(pool.path);
		lv_obj_add_event_cb(remove, on_delete_pool, LV_EVENT_CLICKED, this);
		lv_obj_set_user_data(remove, path);
		lv_obj_add_event_cb(
		  remove, [](lv_event_t *event) { delete static_cast<std::string *>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(event)))); }, LV_EVENT_DELETE, nullptr);
	}
}

// ---- Ciklikus frissítés -----------------------------------------------------------------------

void UiShell::tick()
{
	const std::uint32_t now = lv_tick_get();
	aux.tick();
	if (settingsVisible && ((now - lastSdInfoMs) >= 1000u))
	{
		lastSdInfoMs = now;
		update_sd_info();
		if ((0 != sdFormatArmedMs) && ((now - sdFormatArmedMs) > 5000u) && (nullptr != sdFormatButton))
		{
			sdFormatArmedMs = 0;
			lv_label_set_text(lv_obj_get_child(sdFormatButton, 0), tr(LV_SYMBOL_SD_CARD " Kártya formázása (FAT32)", LV_SYMBOL_SD_CARD " Format card (FAT32)"));
		}
	}

	// Ha az ISOBUS task éppen dolgozik, most kihagyjuk (nem blokkoljuk a kijelzőt)
	std::unique_lock<std::recursive_mutex> lock(server.mutex(), std::try_to_lock);
	if (!lock.owns_lock())
	{
		return;
	}

	input.tick();

	// Nyomva tartott gomb, de az ujj már nincs a kijelzőn (pl. újrarajzolás közben)
	if (server.any_key_held())
	{
		lv_indev_t *indev = lv_indev_get_next(nullptr);
		while ((nullptr != indev) && (LV_INDEV_TYPE_POINTER != lv_indev_get_type(indev)))
		{
			indev = lv_indev_get_next(indev);
		}
		if ((nullptr != indev) && (LV_INDEV_STATE_RELEASED == lv_indev_get_state(indev)))
		{
			server.release_all_keys();
		}
	}

	if (server.identifyRequested)
	{
		server.identifyRequested = false;
		show_identify();
	}
	if ((0 != identifyUntilMs) && (static_cast<std::int32_t>(now - identifyUntilMs) >= 0))
	{
		identifyUntilMs = 0;
		lv_obj_add_flag(identifyOverlay, LV_OBJ_FLAG_HIDDEN);
	}

	if (server.needSidebarRefresh && ((now - lastSidebarMs) >= SIDEBAR_INTERVAL_MS))
	{
		server.needSidebarRefresh = false;
		lastSidebarMs = now;
		refresh_sidebar();
	}

	if (vt_layout::PORTRAIT)
	{
		assign_panes();
	}
	const bool hasActive = vt_layout::PORTRAIT ? ((nullptr != panes[0].workingSet) || (nullptr != panes[1].workingSet))
	                                           : ((nullptr != server.active_working_set()) && server.is_ready(server.active_working_set()));
	if (hasActive != hadActiveWorkingSet)
	{
		hadActiveWorkingSet = hasActive;
		if (hasActive)
		{
			lv_obj_add_flag(statusPanel, LV_OBJ_FLAG_HIDDEN);
		}
		else
		{
			lv_obj_remove_flag(statusPanel, LV_OBJ_FLAG_HIDDEN);
			renderer.clear();
			if (secondRenderer)
			{
				secondRenderer->clear();
			}
		}
		server.needRedraw = true;
	}

	// Újraépítés. Amíg az ujj a kijelzőn van, nem építjük újra (legfeljebb MAX_PRESS_DEFER_MS-ig):
	// az újraépítés törölné a megnyomott gombot, és a felengedés elveszne (nem működő érintés).
	// Az újraépítések között legalább kétszer annyi idő marad, mint amennyi egy újraépítés volt,
	// hogy az érintés feldolgozására is jusson idő.
	const bool pressed = pointer_pressed();
	if (!pressed)
	{
		pressStartMs = 0;
	}
	else if (0 == pressStartMs)
	{
		pressStartMs = now;
	}
	const bool deferForPress = pressed && ((now - pressStartMs) < MAX_PRESS_DEFER_MS);
	const std::uint32_t interval = std::max<std::uint32_t>(REBUILD_INTERVAL_MS, 2u * lastRebuildDurationMs);
	if (hasActive && !settingsVisible && server.needRedraw && !deferForPress && ((now - lastRebuildMs) >= interval))
	{
		server.needRedraw = false;
		lastRebuildMs = now;
		renderer.rebuild();
		if (secondRenderer)
		{
			secondRenderer->rebuild();
		}
		lastRebuildDurationMs = lv_tick_get() - now;
		rebuildCount++;
		rebuildTotalMs += lastRebuildDurationMs;
		rebuildMaxMs = std::max(rebuildMaxMs, lastRebuildDurationMs);
		rebuildCreated += renderer.last_created_count() + (secondRenderer ? secondRenderer->last_created_count() : 0u);
	}
	if ((now - lastRebuildLogMs) >= 10000u)
	{
		if (0u != rebuildCount)
		{
			VT_LOGI(TAG, "Frissítés: %u db / 10 mp, átlag %u ms, max %u ms, átlag %u újrarajzolt objektum", static_cast<unsigned>(rebuildCount),
			        static_cast<unsigned>(rebuildTotalMs / rebuildCount), static_cast<unsigned>(rebuildMaxMs),
			        static_cast<unsigned>(rebuildCreated / rebuildCount));
		}
		lastRebuildLogMs = now;
		rebuildCount = 0;
		rebuildTotalMs = 0;
		rebuildMaxMs = 0;
		rebuildCreated = 0;
	}

	std::uint64_t dumpName = 0;
	std::vector<std::vector<std::uint8_t>> dumpParts;
	const bool haveDump = server.take_pending_dump(dumpName, dumpParts);
	VersionWriteQueue::Job versionJob;
	const bool haveVersion = server.take_pending_version(versionJob);

	lock.unlock();

	if (haveDump)
	{
		server.storage().write_dump(dumpName, dumpParts);
	}
	if (haveVersion)
	{
		// A flash írás alatt a kijelző egy pillanatra megáll, de a CAN oldal (VT státusz) fut tovább
		const bool ok = server.storage().save_replace(versionJob.clientName, versionJob.label, versionJob.data);
		lock.lock();
		server.finish_pending_version(versionJob, ok);
		lock.unlock();
	}

	if ((now - lastStatusMs) >= STATUS_INTERVAL_MS)
	{
		lastStatusMs = now;
		if (!hasActive)
		{
			refresh_status();
		}
		if (settingsVisible)
		{
			refresh_settings_info();
		}
	}

	if (settingsVisible && (server.poolsChangedCounter != lastPoolsCounter))
	{
		lastPoolsCounter = server.poolsChangedCounter;
		refresh_pool_list();
	}

	if (brightnessDirty && ((now - lastBrightnessChangeMs) >= BRIGHTNESS_SAVE_DELAY_MS))
	{
		brightnessDirty = false;
		app_settings_save();
	}
}

// ---- Események ----------------------------------------------------------------------------------

void UiShell::on_timer(lv_timer_t *timer)
{
	static_cast<UiShell *>(lv_timer_get_user_data(timer))->tick();
}

void UiShell::on_settings_button(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	self->show_settings(!self->settingsVisible);
}

void UiShell::on_working_set_tile(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto *tile = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	const auto index = reinterpret_cast<std::size_t>(lv_obj_get_user_data(tile));
	if (index >= self->tileWorkingSets.size())
	{
		return;
	}
	{
		std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
		self->server.activate(self->tileWorkingSets[index]);
	}
	if (self->settingsVisible)
	{
		self->show_settings(false);
	}
}

void UiShell::on_brightness(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	const auto value = static_cast<std::uint8_t>(lv_slider_get_value(self->brightnessSlider));
	board::set_brightness(value);
	app_settings().brightnessPercent = value;
	self->pending.brightnessPercent = value;
	self->brightnessDirty = true;
	self->lastBrightnessChangeMs = lv_tick_get();
}

void UiShell::on_textarea_focus(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto *area = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	const lv_event_code_t code = lv_event_get_code(event);
	if ((LV_EVENT_FOCUSED == code) || (LV_EVENT_CLICKED == code))
	{
		lv_keyboard_set_textarea(self->keyboard, area);
		lv_obj_remove_flag(self->keyboard, LV_OBJ_FLAG_HIDDEN);
		lv_obj_scroll_to_view_recursive(area, LV_ANIM_ON);
	}
}

void UiShell::on_keyboard_done(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	const lv_event_code_t code = lv_event_get_code(event);
	if ((LV_EVENT_READY == code) || (LV_EVENT_CANCEL == code))
	{
		lv_obj_add_flag(self->keyboard, LV_OBJ_FLAG_HIDDEN);
		lv_obj_t *area = lv_keyboard_get_textarea(self->keyboard);
		if (nullptr != area)
		{
			lv_obj_remove_state(area, LV_STATE_FOCUSED);
		}
	}
}

void UiShell::on_save_restart(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto &s = self->pending;
	s.vtVersion = static_cast<std::uint8_t>(3 + lv_dropdown_get_selected(self->versionDropdown));
	const std::uint32_t language = lv_dropdown_get_selected(self->languageDropdown);
	if (language < (sizeof(LANGUAGES) / sizeof(LANGUAGES[0])))
	{
		s.language = LANGUAGES[language].code;
		s.country = LANGUAGES[language].country;
	}
	s.vtFunctionInstance = static_cast<std::uint8_t>(lv_dropdown_get_selected(self->instanceDropdown));
	s.canTiming = static_cast<std::uint8_t>(lv_dropdown_get_selected(self->canTimingDropdown));
	s.uiLanguage = static_cast<std::uint8_t>(lv_dropdown_get_selected(self->uiLanguageDropdown));
	if (nullptr != self->layoutDropdown)
	{
		s.portraitLayout = (1u == lv_dropdown_get_selected(self->layoutDropdown));
	}
	s.wifiMode = static_cast<WifiMode>(lv_dropdown_get_selected(self->wifiDropdown));
	s.apPassword = lv_textarea_get_text(self->apPasswordArea);
	s.staSsid = lv_textarea_get_text(self->staSsidArea);
	s.staPassword = lv_textarea_get_text(self->staPasswordArea);
	s.dumpReceivedPools = lv_obj_has_state(self->dumpSwitch, LV_STATE_CHECKED);
	s.showSplash = lv_obj_has_state(self->splashSwitch, LV_STATE_CHECKED);
	s.audioVolume = static_cast<std::uint8_t>(lv_slider_get_value(self->volumeSlider));
	s.sdLog = lv_obj_has_state(self->sdLogSwitch, LV_STATE_CHECKED);
	s.sdCanTrace = lv_obj_has_state(self->sdCanSwitch, LV_STATE_CHECKED);

	if (!s.apPassword.empty() && (s.apPassword.size() < 8))
	{
		VT_LOGW(TAG, "A Wi-Fi jelszó legalább 8 karakter legyen, különben nyílt hálózat lesz");
	}

	app_settings() = s;
	app_settings_save();
	VT_LOGI(TAG, "Beállítások mentve, újraindítás");
	board::restart();
}

void UiShell::on_restart(lv_event_t *)
{
	board::restart();
}

void UiShell::on_delete_pool(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	auto *target = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	auto *path = static_cast<std::string *>(lv_obj_get_user_data(target));
	if (nullptr != path)
	{
		self->server.storage().remove_path(*path);
	}
	self->server.poolsChangedCounter++; // a lista a következő ütemben frissül (nem a saját eseményén belül)
}

void UiShell::on_delete_all_pools(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	self->server.storage().remove_everything();
	self->server.poolsChangedCounter++;
}

void UiShell::on_open_aux(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	self->aux.open(lv_screen_active(), vt_layout::CONTENT_X, vt_layout::CONTENT_Y, vt_layout::CONTENT_W, vt_layout::CONTENT_H);
}

void UiShell::on_volume(lv_event_t *event)
{
	auto *slider = static_cast<lv_obj_t *>(lv_event_get_target(event));
	board::audio_set_master_volume(static_cast<std::uint8_t>(lv_slider_get_value(slider)));
}

void UiShell::on_sound_test(lv_event_t *)
{
	board::audio_signal(2, 2000, 150, 120, 100);
}

void UiShell::update_sd_info()
{
	if (nullptr == sdInfoLabel)
	{
		return;
	}
	const auto status = board::sd_status();
	char buffer[260];
	if (status.formatting)
	{
		std::snprintf(buffer, sizeof(buffer), tr("Formázás folyamatban... (nagy kártyán fél percig is tarthat)", "Formatting... (may take half a minute on a large card)"));
	}
	else if (status.mounted)
	{
		std::snprintf(buffer, sizeof(buffer), tr("Kártya: %u MB, szabad %u MB. Aktuális napló: %s\nA naplók a weboldalon (http://192.168.4.1) is letölthetők.", "Card: %u MB, free %u MB. Current log: %s\nLogs can also be downloaded from the web page (http://192.168.4.1)."),
		              static_cast<unsigned>(status.totalMb), static_cast<unsigned>(status.freeMb), status.currentLog.c_str());
	}
	else
	{
		std::snprintf(buffer, sizeof(buffer),
		              tr("Nincs használható SD-kártya. Ha van bent kártya, de nem FAT32 (pl. exFAT), a \"Kártya formázása\" gombbal előkészíthető. Kártyát csak kikapcsolt állapotban tegyél be.", "No usable SD card. If a card is inserted but is not FAT32 (e.g. exFAT), prepare it with \"Format card\". Insert cards only with the power off."));
	}
	if (!status.formatting && !status.formatMessage.empty())
	{
		std::strncat(buffer, "\n", sizeof(buffer) - std::strlen(buffer) - 1);
		std::strncat(buffer, status.formatMessage.c_str(), sizeof(buffer) - std::strlen(buffer) - 1);
	}
	lv_label_set_text(sdInfoLabel, buffer);
}

void UiShell::on_sd_switch(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	// Azonnal érvényes (a mentés gombbal tartósan is megmarad)
	board::sd_set_logging(lv_obj_has_state(self->sdLogSwitch, LV_STATE_CHECKED), lv_obj_has_state(self->sdCanSwitch, LV_STATE_CHECKED));
}

void UiShell::on_sd_delete(lv_event_t *event)
{
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	const int deleted = board::sd_delete_logs();
	self->update_sd_info();
	if (nullptr != self->sdInfoLabel)
	{
		char buffer[64];
		std::snprintf(buffer, sizeof(buffer), tr("\n%d régi naplófájl törölve.", "\n%d old log files deleted."), deleted);
		lv_label_ins_text(self->sdInfoLabel, LV_LABEL_POS_LAST, buffer);
	}
}

void UiShell::on_sd_format(lv_event_t *event)
{
	// Két érintés kell (5 mp-en belül): minden adat törlődik a kártyáról
	auto *self = static_cast<UiShell *>(lv_event_get_user_data(event));
	const std::uint32_t now = lv_tick_get();
	lv_obj_t *label = lv_obj_get_child(self->sdFormatButton, 0);
	if ((0 == self->sdFormatArmedMs) || ((now - self->sdFormatArmedMs) > 5000u))
	{
		self->sdFormatArmedMs = (0 == now) ? 1 : now;
		lv_label_set_text(label, tr(LV_SYMBOL_WARNING " Biztos? Minden adat törlődik! Érintsd meg újra", LV_SYMBOL_WARNING " Sure? All data is erased! Tap again"));
		return;
	}
	self->sdFormatArmedMs = 0;
	lv_label_set_text(label, tr(LV_SYMBOL_SD_CARD " Kártya formázása (FAT32)", LV_SYMBOL_SD_CARD " Format card (FAT32)"));
	board::sd_format_start();
	self->update_sd_info();
}
