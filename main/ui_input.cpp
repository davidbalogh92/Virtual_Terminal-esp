// Beviteli párbeszédablakok (lásd ui_input.hpp)
#include "ui_input.hpp"
#include "ui_text.hpp"

#include "vt_fonts.hpp"
#include "vt_layout.hpp"
#include "vt_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace
{
	using ObjectType = isobus::VirtualTerminalObjectType;

	lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_color_t colour, int width)
	{
		lv_obj_t *button = lv_button_create(parent);
		lv_obj_set_style_shadow_width(button, 0, 0);
		lv_obj_set_size(button, width, 64);
		lv_obj_set_style_bg_color(button, colour, 0);
		lv_obj_t *label = lv_label_create(button);
		lv_label_set_text(label, text);
		lv_obj_set_style_text_font(label, vt_fonts::ui(24, true), 0);
		lv_obj_center(label);
		return button;
	}
} // namespace

UiInput::UiInput(EspVtServer &vtServer, VtRenderer &vtRenderer) :
  server(vtServer),
  renderer(vtRenderer)
{
}

lv_obj_t *UiInput::create_modal(const char *title, int width, int height)
{
	modal = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(modal);
	lv_obj_set_size(modal, vt_layout::SCREEN_W, vt_layout::SCREEN_H);
	lv_obj_set_style_bg_color(modal, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(modal, LV_OPA_60, 0);
	lv_obj_add_flag(modal, LV_OBJ_FLAG_CLICKABLE); // ne menjen át az érintés a VT-re

	lv_obj_t *panel = lv_obj_create(modal);
	lv_obj_set_size(panel, width, height);
	lv_obj_center(panel);
	lv_obj_set_style_bg_color(panel, lv_color_make(0x26, 0x2b, 0x33), 0);
	lv_obj_set_style_border_color(panel, lv_color_make(0x55, 0x60, 0x70), 0);
	lv_obj_set_style_radius(panel, 10, 0);
	lv_obj_set_style_pad_all(panel, 12, 0);
	lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

	lv_obj_t *titleLabel = lv_label_create(panel);
	lv_label_set_text(titleLabel, title);
	lv_obj_set_style_text_font(titleLabel, vt_fonts::ui(22, true), 0);
	lv_obj_set_style_text_color(titleLabel, lv_color_white(), 0);
	lv_obj_align(titleLabel, LV_ALIGN_TOP_LEFT, 0, 0);
	return panel;
}

void UiInput::open(std::uint16_t id, ObjectType type)
{
	if (nullptr != modal)
	{
		close();
	}
	objectId = id;
	objectType = type;
	workingSet = server.active_working_set();
	server.abortedInputObject = isobus::NULL_OBJECT_ID;

	switch (type)
	{
		case ObjectType::InputNumber:
			open_number();
			break;
		case ObjectType::InputList:
			open_list();
			break;
		case ObjectType::InputString:
			open_string();
			break;
		default:
			server.cancel_input(id);
			break;
	}
}

void UiInput::open_number()
{
	auto object = (nullptr != workingSet) ? workingSet->get_object_by_id(objectId) : nullptr;
	if ((nullptr == object) || (ObjectType::InputNumber != object->get_object_type()))
	{
		server.cancel_input(objectId);
		return;
	}
	auto number = std::static_pointer_cast<isobus::InputNumber>(object);
	offset = number->get_offset();
	scale = number->get_scale();
	decimals = number->get_number_of_decimals();
	minRaw = number->get_minimum_value();
	maxRaw = number->get_maximum_value();
	minDisplayed = vt_text::scaled_value(minRaw, offset, scale);
	maxDisplayed = vt_text::scaled_value(maxRaw, offset, scale);
	if (minDisplayed > maxDisplayed)
	{
		std::swap(minDisplayed, maxDisplayed); // negatív skála
	}

	std::uint32_t raw = number->get_value();
	if (isobus::NULL_OBJECT_ID != number->get_variable_reference())
	{
		auto variable = workingSet->get_object_by_id(number->get_variable_reference());
		if ((nullptr != variable) && (ObjectType::NumberVariable == variable->get_object_type()))
		{
			raw = std::static_pointer_cast<isobus::NumberVariable>(variable)->get_value();
		}
	}

	vt_text::NumberFormat format;
	format.decimals = decimals;
	format.decimalSymbol = '.';
	const std::string current = vt_text::format_number(vt_text::scaled_value(raw, offset, scale), format);

	lv_obj_t *panel = create_modal(tr("Érték megadása", "Enter value"), 620, 560);

	char range[96];
	vt_text::NumberFormat rangeFormat;
	rangeFormat.decimals = decimals;
	rangeFormat.decimalSymbol = server.decimal_symbol();
	std::snprintf(range, sizeof(range), tr("Tartomány: %s ... %s", "Range: %s ... %s"),
	              vt_text::format_number(minDisplayed, rangeFormat).c_str(),
	              vt_text::format_number(maxDisplayed, rangeFormat).c_str());
	lv_obj_t *rangeLabel = lv_label_create(panel);
	lv_label_set_text(rangeLabel, range);
	lv_obj_set_style_text_font(rangeLabel, vt_fonts::ui(18), 0);
	lv_obj_set_style_text_color(rangeLabel, lv_color_make(0xB0, 0xB8, 0xC0), 0);
	lv_obj_align(rangeLabel, LV_ALIGN_TOP_LEFT, 0, 34);

	textArea = lv_textarea_create(panel);
	lv_textarea_set_one_line(textArea, true);
	lv_textarea_set_text(textArea, current.c_str());
	lv_textarea_set_accepted_chars(textArea, "0123456789.,-+");
	lv_obj_set_width(textArea, 596);
	lv_obj_set_style_text_font(textArea, vt_fonts::ui(36, true), 0);
	lv_obj_align(textArea, LV_ALIGN_TOP_LEFT, 0, 64);
	lv_obj_add_event_cb(textArea, on_keyboard, LV_EVENT_ALL, this);
	lv_obj_add_state(textArea, LV_STATE_FOCUSED);

	errorLabel = lv_label_create(panel);
	lv_label_set_text(errorLabel, "");
	lv_obj_set_style_text_font(errorLabel, vt_fonts::ui(18, true), 0);
	lv_obj_set_style_text_color(errorLabel, lv_color_make(0xFF, 0x60, 0x60), 0);
	lv_obj_align(errorLabel, LV_ALIGN_TOP_LEFT, 0, 132);

	lv_obj_t *keyboard = lv_keyboard_create(panel);
	lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
	lv_keyboard_set_textarea(keyboard, textArea);
	lv_obj_set_size(keyboard, 596, 360);
	lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_28, 0);
	lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
}

void UiInput::open_string()
{
	auto object = (nullptr != workingSet) ? workingSet->get_object_by_id(objectId) : nullptr;
	if ((nullptr == object) || (ObjectType::InputString != object->get_object_type()))
	{
		server.cancel_input(objectId);
		return;
	}
	auto input = std::static_pointer_cast<isobus::InputString>(object);
	fontType = 0;
	auto font = workingSet->get_object_by_id(input->get_font_attributes());
	if ((nullptr != font) && (ObjectType::FontAttributes == font->get_object_type()))
	{
		fontType = static_cast<std::uint8_t>(std::static_pointer_cast<isobus::FontAttributes>(font)->get_type());
	}
	std::string current = vt_text::vt_string_to_utf8(input->displayed_value(workingSet->get_object_tree()), fontType);
	while (!current.empty() && (' ' == current.back()))
	{
		current.pop_back(); // a kitöltő szóközök nélkül szerkesztjük
	}

	lv_obj_t *panel = create_modal(tr("Szöveg megadása", "Enter text"), 1000, 580);

	textArea = lv_textarea_create(panel);
	lv_textarea_set_one_line(textArea, true);
	lv_textarea_set_text(textArea, current.c_str());
	lv_obj_set_width(textArea, 976);
	lv_obj_set_style_text_font(textArea, vt_fonts::ui(30), 0);
	lv_obj_align(textArea, LV_ALIGN_TOP_LEFT, 0, 40);
	lv_obj_add_event_cb(textArea, on_keyboard, LV_EVENT_ALL, this);
	lv_obj_add_state(textArea, LV_STATE_FOCUSED);

	errorLabel = nullptr;

	lv_obj_t *keyboard = lv_keyboard_create(panel);
	lv_keyboard_set_textarea(keyboard, textArea);
	lv_obj_set_size(keyboard, 976, 400);
	lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_28, 0);
	lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
}

void UiInput::open_list()
{
	auto object = (nullptr != workingSet) ? workingSet->get_object_by_id(objectId) : nullptr;
	if ((nullptr == object) || (ObjectType::InputList != object->get_object_type()))
	{
		server.cancel_input(objectId);
		return;
	}

	const int itemW = std::max<int>(120, std::min<int>(object->get_width(), 560));
	const int itemH = std::max<int>(56, std::min<int>(object->get_height(), 200));
	lv_obj_t *panel = create_modal(tr("Válassz", "Choose"), itemW + 80, 560);

	lv_obj_t *list = lv_obj_create(panel);
	lv_obj_remove_style_all(list);
	lv_obj_set_size(list, itemW + 30, 420);
	lv_obj_align(list, LV_ALIGN_TOP_LEFT, 0, 36);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(list, 8, 0);
	lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);

	for (std::uint16_t i = 0; i < object->get_number_children(); i++)
	{
		lv_obj_t *item = lv_button_create(list);
		lv_obj_set_style_shadow_width(item, 0, 0);
		lv_obj_set_size(item, itemW + 8, itemH + 8);
		lv_obj_set_style_bg_color(item, lv_color_make(0x40, 0x48, 0x55), 0);
		lv_obj_set_style_pad_all(item, 4, 0);
		lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_user_data(item, reinterpret_cast<void *>(static_cast<std::uintptr_t>(i)));
		lv_obj_add_event_cb(item, on_list_item, LV_EVENT_CLICKED, this);

		lv_obj_t *content = lv_obj_create(item);
		lv_obj_remove_style_all(content);
		lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_size(content, object->get_width(), object->get_height());
		lv_obj_set_style_bg_color(content, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);
		lv_obj_center(content);
		renderer.render_object_preview(content, workingSet, object->get_child_id(i), 1.0f);
	}

	lv_obj_t *cancel = make_button(panel, tr("Mégse", "Cancel"), lv_color_make(0x80, 0x30, 0x30), 180);
	lv_obj_align(cancel, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
	lv_obj_add_event_cb(cancel, on_cancel, LV_EVENT_CLICKED, this);
}

void UiInput::close()
{
	if (nullptr != modal)
	{
		lv_obj_delete_async(modal);
	}
	modal = nullptr;
	textArea = nullptr;
	errorLabel = nullptr;
	workingSet.reset();
}

void UiInput::tick()
{
	if ((nullptr != modal) && (isobus::NULL_OBJECT_ID != objectId) && (server.abortedInputObject == objectId))
	{
		// A gép lezárta a beviteli mezőt
		server.abortedInputObject = isobus::NULL_OBJECT_ID;
		close();
	}
}

void UiInput::confirm_number()
{
	std::string text = lv_textarea_get_text(textArea);
	for (auto &c : text)
	{
		if (',' == c)
		{
			c = '.';
		}
	}
	char *end = nullptr;
	const double value = std::strtod(text.c_str(), &end);
	if (text.empty() || (end == text.c_str()))
	{
		lv_label_set_text(errorLabel, tr("Érvénytelen szám", "Invalid number"));
		return;
	}
	// Kis tűrés a kerekítés miatt
	const double tolerance = 0.5 * std::abs(static_cast<double>(scale));
	if ((value < (minDisplayed - tolerance)) || (value > (maxDisplayed + tolerance)))
	{
		lv_label_set_text(errorLabel, tr("A tartományon kívül esik", "Out of range"));
		return;
	}

	const std::uint32_t raw = vt_text::displayed_to_raw(value, offset, scale, minRaw, maxRaw);
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		server.commit_input_number(objectId, raw);
	}
	close();
}

void UiInput::confirm_string()
{
	const std::string value = vt_text::utf8_to_vt_string(lv_textarea_get_text(textArea), fontType);
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		server.commit_input_string(objectId, value);
	}
	close();
}

void UiInput::on_keyboard(lv_event_t *event)
{
	auto *self = static_cast<UiInput *>(lv_event_get_user_data(event));
	const lv_event_code_t code = lv_event_get_code(event);
	if (nullptr == self->modal)
	{
		return;
	}

	if (LV_EVENT_READY == code)
	{
		if (isobus::VirtualTerminalObjectType::InputNumber == self->objectType)
		{
			self->confirm_number();
		}
		else
		{
			self->confirm_string();
		}
	}
	else if (LV_EVENT_CANCEL == code)
	{
		{
			std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
			self->server.cancel_input(self->objectId);
		}
		self->close();
	}
}

void UiInput::on_list_item(lv_event_t *event)
{
	auto *self = static_cast<UiInput *>(lv_event_get_user_data(event));
	auto *target = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	const auto index = static_cast<std::uint8_t>(reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(target)));
	{
		std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
		self->server.commit_input_list(self->objectId, index);
	}
	self->close();
}

void UiInput::on_cancel(lv_event_t *event)
{
	auto *self = static_cast<UiInput *>(lv_event_get_user_data(event));
	{
		std::lock_guard<std::recursive_mutex> lock(self->server.mutex());
		self->server.cancel_input(self->objectId);
	}
	self->close();
}
