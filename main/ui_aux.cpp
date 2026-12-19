// Joystick (AUX-N) hozzárendelés képernyő (lásd ui_aux.hpp)
#include "ui_aux.hpp"
#include "ui_text.hpp"

#include "vt_aux.hpp"
#include "vt_fonts.hpp"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>

namespace
{
	const lv_color_t COLOUR_BACKGROUND = lv_color_make(0x1A, 0x1E, 0x24);
	const lv_color_t COLOUR_PANEL = lv_color_make(0x22, 0x27, 0x2E);
	const lv_color_t COLOUR_ROW = lv_color_make(0x2B, 0x31, 0x39);
	const lv_color_t COLOUR_ACCENT = lv_color_make(0xFF, 0xB0, 0x20);
	const lv_color_t COLOUR_TEXT = lv_color_make(0xE8, 0xE8, 0xE8);
	const lv_color_t COLOUR_DIM = lv_color_make(0x9A, 0xA4, 0xAE);
	const lv_color_t COLOUR_OK = lv_color_make(0x4C, 0xC0, 0x5A);
	const lv_color_t COLOUR_ERROR = lv_color_make(0xE0, 0x50, 0x50);
	constexpr int ICON = 64;
	constexpr std::uint32_t REFRESH_MS = 500;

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
		lv_obj_set_style_pad_hor(b, 20, 0);
		lv_obj_t *label = text(b, content, 20, lv_color_white(), true);
		lv_obj_center(label);
		return b;
	}

	lv_obj_t *icon_box(lv_obj_t *parent, int size)
	{
		lv_obj_t *box = plain(parent);
		lv_obj_set_size(box, size, size);
		lv_obj_set_style_bg_color(box, lv_color_make(0x3A, 0x41, 0x4A), 0);
		lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
		lv_obj_set_style_radius(box, 6, 0);
		lv_obj_set_style_clip_corner(box, true, 0);
		lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
		return box;
	}

	const char *state_text(EspVtServer::AuxState state, lv_color_t &colour)
	{
		switch (state)
		{
			case EspVtServer::AuxState::Ok:
				colour = COLOUR_OK;
				return tr(LV_SYMBOL_OK " Rendben", LV_SYMBOL_OK " OK");
			case EspVtServer::AuxState::Pending:
				colour = COLOUR_ACCENT;
				return tr("Küldés...", "Sending...");
			case EspVtServer::AuxState::Waiting:
				colour = COLOUR_DIM;
				return tr("Joystick nincs jelen", "Joystick not present");
			case EspVtServer::AuxState::Error:
				colour = COLOUR_ERROR;
				return tr(LV_SYMBOL_WARNING " A gép elutasította", LV_SYMBOL_WARNING " Rejected by the machine");
			case EspVtServer::AuxState::None:
			default:
				colour = COLOUR_DIM;
				return tr("Nincs hozzárendelve", "Not assigned");
		}
	}
} // namespace

UiAux::UiAux(EspVtServer &vtServer, VtRenderer &vtRenderer) :
  server(vtServer),
  renderer(vtRenderer)
{
}

void UiAux::open(lv_obj_t *parent, int x, int y, int width, int height)
{
	if (nullptr != overlay)
	{
		return;
	}
	overlay = lv_obj_create(parent);
	lv_obj_set_pos(overlay, x, y);
	lv_obj_set_size(overlay, width, height);
	lv_obj_set_style_bg_color(overlay, COLOUR_BACKGROUND, 0);
	lv_obj_set_style_border_width(overlay, 0, 0);
	lv_obj_set_style_radius(overlay, 0, 0);
	lv_obj_set_style_pad_all(overlay, 14, 0);
	lv_obj_set_flex_flow(overlay, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(overlay, 10, 0);
	lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);

	lv_obj_t *header = plain(overlay);
	lv_obj_set_width(header, lv_pct(100));
	lv_obj_set_height(header, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	text(header, tr("Joystick hozzárendelés (AUX-N)", "Joystick assignment (AUX-N)"), 26, COLOUR_ACCENT, true);
	lv_obj_t *back = button(header, tr(LV_SYMBOL_LEFT " Vissza", LV_SYMBOL_LEFT " Back"), lv_color_make(0x3A, 0x41, 0x4A));
	lv_obj_add_event_cb(back, on_close, LV_EVENT_CLICKED, this);

	hint = text(overlay, "", 18, COLOUR_DIM);
	lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(hint, lv_pct(100));

	implementRow = plain(overlay);
	lv_obj_set_width(implementRow, lv_pct(100));
	lv_obj_set_height(implementRow, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(implementRow, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(implementRow, 10, 0);

	list = lv_obj_create(overlay);
	lv_obj_set_width(list, lv_pct(100));
	lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_pad_all(list, 0, 0);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(list, 8, 0);

	implement.reset();
	lastSignature = 0;
	lastRefreshMs = 0;
	rebuild();
}

void UiAux::close()
{
	close_picker();
	if (nullptr != overlay)
	{
		lv_obj_delete(overlay);
		overlay = nullptr;
	}
	implementRow = nullptr;
	list = nullptr;
	hint = nullptr;
	implements.clear();
	functions.clear();
	implement.reset();
}

std::uint64_t UiAux::state_signature() const
{
	// Az állapot változásakor kell újraépíteni (gépek, funkciók, hozzárendelések, állapotok)
	std::uint64_t h = 1469598103934665603ull;
	auto add = [&h](std::uint64_t v) {
		h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	};
	add(reinterpret_cast<std::uintptr_t>(implement.get()));
	for (const auto &ws : implements)
	{
		add(reinterpret_cast<std::uintptr_t>(ws.get()));
	}
	for (const auto &f : functions)
	{
		add(f.functionId);
		add(f.inputUnitName);
		add(f.inputId);
		add(reinterpret_cast<std::uintptr_t>(f.inputUnit.get()));
		add(static_cast<std::uint64_t>(f.state));
		add(f.fromPreferred);
	}
	add(server.aux_input_units().size());
	return h;
}

void UiAux::rebuild()
{
	if (nullptr == overlay)
	{
		return;
	}
	std::lock_guard<std::recursive_mutex> lock(server.mutex());

	implements = server.aux_implements();
	if ((nullptr == implement) || (implements.end() == std::find(implements.begin(), implements.end(), implement)))
	{
		// Alapból az aktív gép, ha van AUX funkciója
		implement.reset();
		for (const auto &ws : implements)
		{
			if (ws == server.active_working_set())
			{
				implement = ws;
			}
		}
		if ((nullptr == implement) && !implements.empty())
		{
			implement = implements.front();
		}
	}
	functions = server.aux_functions(implement);
	const auto units = server.aux_input_units();

	const std::uint64_t signature = state_signature();
	if ((0 != lastSignature) && (signature == lastSignature))
	{
		return;
	}
	lastSignature = signature;

	if (units.empty())
	{
		lv_label_set_text(hint, tr(LV_SYMBOL_WARNING " Nincs betöltött joystick (AUX bemeneti egység). A tárolt hozzárendeléseket a VT elküldi, amint a joystick csatlakozik.", LV_SYMBOL_WARNING " No joystick (AUX input unit) loaded. The VT sends the stored assignments as soon as the joystick connects."));
	}
	else
	{
		lv_label_set_text(hint, tr("Érints meg egy funkciót, majd nyomd meg a joystick gombját (vagy válassz a listából). A hozzárendelést a VT megjegyzi.", "Tap a function, then press the joystick button (or pick from the list). The VT remembers the assignment."));
	}

	// Gépek
	lv_obj_clean(implementRow);
	for (std::size_t i = 0; i < implements.size(); i++)
	{
		lv_obj_t *tile = lv_button_create(implementRow);
		lv_obj_set_style_shadow_width(tile, 0, 0);
		lv_obj_set_size(tile, ICON + 16, ICON + 16);
		lv_obj_set_style_pad_all(tile, 0, 0);
		const bool selected = (implements[i] == implement);
		lv_obj_set_style_bg_color(tile, selected ? COLOUR_ACCENT : COLOUR_ROW, 0);
		lv_obj_t *box = icon_box(tile, ICON);
		lv_obj_center(box);
		renderer.render_working_set_icon(box, implements[i], ICON);
		lv_obj_set_user_data(tile, reinterpret_cast<void *>(i));
		lv_obj_add_event_cb(tile, on_implement, LV_EVENT_CLICKED, this);
	}

	// Funkciók
	lv_obj_clean(list);
	if (nullptr == implement)
	{
		text(list, tr("Nincs betöltve olyan gép, amelynek joystickkal vezérelhető (AUX) funkciója van.", "No machine with joystick-controllable (AUX) functions is loaded."), 20, COLOUR_DIM);
		return;
	}
	for (std::size_t i = 0; i < functions.size(); i++)
	{
		const auto &f = functions[i];
		lv_obj_t *row = lv_button_create(list);
		lv_obj_set_style_shadow_width(row, 0, 0);
		lv_obj_set_width(row, lv_pct(100));
		lv_obj_set_height(row, ICON + 16);
		lv_obj_set_style_bg_color(row, COLOUR_ROW, 0);
		lv_obj_set_style_pad_hor(row, 8, 0);
		lv_obj_set_style_pad_ver(row, 0, 0);
		lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
		lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_set_style_pad_column(row, 12, 0);
		lv_obj_set_user_data(row, reinterpret_cast<void *>(i));
		lv_obj_add_event_cb(row, on_function, LV_EVENT_CLICKED, this);

		lv_obj_t *functionIcon = icon_box(row, ICON);
		renderer.render_designator(functionIcon, implement, f.functionId, ICON);

		lv_obj_t *info = plain(row);
		lv_obj_set_width(info, 230);
		lv_obj_set_height(info, LV_SIZE_CONTENT);
		lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
		lv_obj_remove_flag(info, LV_OBJ_FLAG_CLICKABLE);
		text(info, vt_aux::type_name(f.type), 18, COLOUR_TEXT, true);
		char idText[32];
		std::snprintf(idText, sizeof(idText), tr("Funkció #%u", "Function #%u"), static_cast<unsigned>(f.functionId));
		text(info, idText, 15, COLOUR_DIM);

		text(row, LV_SYMBOL_RIGHT, 22, COLOUR_DIM);

		lv_obj_t *inputIcon = icon_box(row, ICON);
		if ((vt_aux::NULL_ID != f.inputId) && (nullptr != f.inputUnit))
		{
			renderer.render_designator(inputIcon, f.inputUnit, f.inputId, ICON);
		}
		else if (vt_aux::NULL_ID != f.inputId)
		{
			lv_obj_t *q = text(inputIcon, "?", 28, COLOUR_DIM, true);
			lv_obj_center(q);
		}

		lv_obj_t *status = plain(row);
		lv_obj_set_flex_grow(status, 1);
		lv_obj_set_height(status, LV_SIZE_CONTENT);
		lv_obj_set_flex_flow(status, LV_FLEX_FLOW_COLUMN);
		lv_obj_remove_flag(status, LV_OBJ_FLAG_CLICKABLE);
		lv_color_t colour = COLOUR_DIM;
		const char *stateText = state_text(f.state, colour);
		text(status, stateText, 18, colour, true);
		if (vt_aux::NULL_ID != f.inputId)
		{
			char inputText[48];
			std::snprintf(inputText, sizeof(inputText), tr("Bemenet #%u%s", "Input #%u%s"), static_cast<unsigned>(f.inputId), f.fromPreferred ? tr(" (a gép kedvence)", " (machine preferred)") : "");
			text(status, inputText, 15, COLOUR_DIM);
		}
	}
}

void UiAux::tick()
{
	if (nullptr == overlay)
	{
		return;
	}
	if (Action::None != pendingAction)
	{
		run_pending_action();
		if (nullptr == overlay)
		{
			return;
		}
	}
	if (nullptr != picker)
	{
		EspVtServer::WorkingSetPtr unit;
		std::uint16_t inputId = 0;
		bool learned = false;
		{
			std::lock_guard<std::recursive_mutex> lock(server.mutex());
			learned = server.aux_take_learned_input(unit, inputId);
		}
		if (learned)
		{
			bool compatible = false;
			for (const auto &input : pickerInputs)
			{
				if ((input.unit == unit) && (input.inputId == inputId))
				{
					compatible = true;
				}
			}
			if (compatible)
			{
				assign(unit, inputId);
				return;
			}
			picker_message(tr(LV_SYMBOL_WARNING " Ez a gomb nem illik ehhez a funkcióhoz (más típusú). Próbálj másikat.", LV_SYMBOL_WARNING " This button does not fit this function (different type). Try another."), true);
		}
		return;
	}
	const std::uint32_t now = lv_tick_get();
	if ((now - lastRefreshMs) >= REFRESH_MS)
	{
		lastRefreshMs = now;
		rebuild();
	}
}

void UiAux::open_picker(std::size_t functionIndex)
{
	if ((functionIndex >= functions.size()) || (nullptr == implement))
	{
		return;
	}
	close_picker();
	pickerFunctionId = functions[functionIndex].functionId;
	pickerFunctionType = functions[functionIndex].type;

	// Kompatibilis bemenetek az összes joystickról
	pickerInputs.clear();
	std::vector<EspVtServer::WorkingSetPtr> units;
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		units = server.aux_input_units();
		for (const auto &unit : units)
		{
			for (const auto &input : server.aux_inputs(unit))
			{
				if (vt_aux::types_compatible(pickerFunctionType, input.second))
				{
					pickerInputs.push_back({ unit, input.first, input.second });
				}
			}
		}
		server.aux_set_learn_mode(true);
	}

	picker = lv_obj_create(lv_layer_top());
	lv_obj_set_size(picker, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(picker, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(picker, LV_OPA_70, 0);
	lv_obj_set_style_border_width(picker, 0, 0);
	lv_obj_set_style_radius(picker, 0, 0);
	lv_obj_remove_flag(picker, LV_OBJ_FLAG_SCROLLABLE);

	lv_obj_t *panel = lv_obj_create(picker);
	lv_obj_set_size(panel, 860, 540);
	lv_obj_center(panel);
	lv_obj_set_style_bg_color(panel, COLOUR_PANEL, 0);
	lv_obj_set_style_border_width(panel, 0, 0);
	lv_obj_set_style_radius(panel, 12, 0);
	lv_obj_set_style_pad_all(panel, 16, 0);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(panel, 10, 0);
	lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

	lv_obj_t *titleRow = plain(panel);
	lv_obj_set_width(titleRow, lv_pct(100));
	lv_obj_set_height(titleRow, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(titleRow, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(titleRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(titleRow, 12, 0);
	lv_obj_t *functionIcon = icon_box(titleRow, ICON);
	renderer.render_designator(functionIcon, implement, pickerFunctionId, ICON);
	text(titleRow, tr("Nyomd meg a joystick gombját,\nvagy válassz a listából:", "Press the joystick button,\nor pick from the list:"), 22, COLOUR_TEXT, true);

	pickerMessage = text(panel, pickerInputs.empty() ? tr("Nincs ehhez a funkcióhoz illő joystick bemenet.", "No joystick input fits this function.") : vt_aux::type_name(pickerFunctionType), 18,
	                     pickerInputs.empty() ? COLOUR_ERROR : COLOUR_DIM);
	lv_label_set_long_mode(pickerMessage, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(pickerMessage, lv_pct(100));

	lv_obj_t *grid = lv_obj_create(panel);
	lv_obj_set_width(grid, lv_pct(100));
	lv_obj_set_flex_grow(grid, 1);
	lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(grid, 0, 0);
	lv_obj_set_style_pad_all(grid, 0, 0);
	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_row(grid, 10, 0);
	lv_obj_set_style_pad_column(grid, 10, 0);
	for (std::size_t i = 0; i < pickerInputs.size(); i++)
	{
		const auto &input = pickerInputs[i];
		lv_obj_t *cell = lv_button_create(grid);
		lv_obj_set_style_shadow_width(cell, 0, 0);
		lv_obj_set_size(cell, 108, 118);
		lv_obj_set_style_bg_color(cell, COLOUR_ROW, 0);
		lv_obj_set_style_pad_all(cell, 6, 0);
		lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_set_user_data(cell, reinterpret_cast<void *>(i));
		lv_obj_add_event_cb(cell, on_pick_input, LV_EVENT_CLICKED, this);
		lv_obj_t *box = icon_box(cell, 72);
		renderer.render_designator(box, input.unit, input.inputId, 72);
		char label[32];
		std::snprintf(label, sizeof(label), "#%u", static_cast<unsigned>(input.inputId));
		text(cell, label, 15, COLOUR_DIM);
	}

	lv_obj_t *buttons = plain(panel);
	lv_obj_set_width(buttons, lv_pct(100));
	lv_obj_set_height(buttons, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_t *remove = button(buttons, tr("Hozzárendelés törlése", "Remove assignment"), lv_color_make(0x80, 0x30, 0x30));
	lv_obj_add_event_cb(remove, on_pick_remove, LV_EVENT_CLICKED, this);
	lv_obj_t *preferred = button(buttons, tr("A gép kedvence", "Machine preferred"), lv_color_make(0x3A, 0x41, 0x4A));
	lv_obj_add_event_cb(preferred, on_pick_preferred, LV_EVENT_CLICKED, this);
	lv_obj_t *cancel = button(buttons, tr("Mégse", "Cancel"), lv_color_make(0x3A, 0x41, 0x4A));
	lv_obj_add_event_cb(cancel, on_pick_cancel, LV_EVENT_CLICKED, this);
}

void UiAux::close_picker()
{
	if (nullptr == picker)
	{
		return;
	}
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		server.aux_set_learn_mode(false);
	}
	lv_obj_delete(picker);
	picker = nullptr;
	pickerMessage = nullptr;
	pickerInputs.clear();
	lastSignature = 0; // a lista frissüljön
}

void UiAux::picker_message(const char *message, bool error)
{
	if (nullptr != pickerMessage)
	{
		lv_label_set_text(pickerMessage, message);
		lv_obj_set_style_text_color(pickerMessage, error ? COLOUR_ERROR : COLOUR_DIM, 0);
	}
}

void UiAux::assign(const EspVtServer::WorkingSetPtr &unit, std::uint16_t inputId)
{
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		server.aux_assign(implement, pickerFunctionId, unit, inputId);
	}
	close_picker();
	rebuild();
}

// Az eseménykezelők csak feljegyzik a teendőt: a megnyomott gombot (vagy az ősét) a saját
// eseményén belül törölni nem biztonságos, ezért a végrehajtás a tick()-ben történik.
void UiAux::on_close(lv_event_t *event)
{
	static_cast<UiAux *>(lv_event_get_user_data(event))->pendingAction = Action::Close;
}

void UiAux::on_implement(lv_event_t *event)
{
	auto *self = static_cast<UiAux *>(lv_event_get_user_data(event));
	self->pendingAction = Action::SelectImplement;
	self->pendingIndex = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(event))));
}

void UiAux::on_function(lv_event_t *event)
{
	auto *self = static_cast<UiAux *>(lv_event_get_user_data(event));
	self->pendingAction = Action::OpenPicker;
	self->pendingIndex = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(event))));
}

void UiAux::on_pick_input(lv_event_t *event)
{
	auto *self = static_cast<UiAux *>(lv_event_get_user_data(event));
	self->pendingAction = Action::PickInput;
	self->pendingIndex = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(event))));
}

void UiAux::on_pick_remove(lv_event_t *event)
{
	static_cast<UiAux *>(lv_event_get_user_data(event))->pendingAction = Action::Remove;
}

void UiAux::on_pick_preferred(lv_event_t *event)
{
	static_cast<UiAux *>(lv_event_get_user_data(event))->pendingAction = Action::Preferred;
}

void UiAux::on_pick_cancel(lv_event_t *event)
{
	static_cast<UiAux *>(lv_event_get_user_data(event))->pendingAction = Action::Cancel;
}

void UiAux::run_pending_action()
{
	const Action action = pendingAction;
	const std::size_t index = pendingIndex;
	pendingAction = Action::None;
	switch (action)
	{
		case Action::Close:
			close();
			break;

		case Action::SelectImplement:
			if (index < implements.size())
			{
				implement = implements[index];
				lastSignature = 0;
				rebuild();
			}
			break;

		case Action::OpenPicker:
			open_picker(index);
			break;

		case Action::PickInput:
			if (index < pickerInputs.size())
			{
				const PickerInput input = pickerInputs[index];
				assign(input.unit, input.inputId);
			}
			break;

		case Action::Remove:
			assign(nullptr, isobus::NULL_OBJECT_ID);
			break;

		case Action::Preferred:
		{
			{
				std::lock_guard<std::recursive_mutex> lock(server.mutex());
				server.aux_reset_to_preferred(implement, pickerFunctionId);
			}
			close_picker();
			rebuild();
		}
		break;

		case Action::Cancel:
			close_picker();
			break;

		case Action::None:
		default:
			break;
	}
}
