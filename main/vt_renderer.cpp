// VT objektumfa → LVGL (lásd vt_renderer.hpp)
#include "vt_renderer.hpp"

#include "vt_fonts.hpp"
#include "vt_layout.hpp"
#include "vt_log.hpp"
#include "vt_text.hpp"

// lv_image_cache_drop() nincs az lvgl.h-ban (9.5)
#if __has_include("src/misc/cache/lv_cache.h")
#include "src/misc/cache/lv_cache.h"
#else
#include "misc/cache/lv_cache.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace
{
	constexpr const char *TAG = "vt_render";
	constexpr int MAX_DEPTH = 24; ///< Védelem az egymásra mutató ObjectPointer-ek ellen
	constexpr std::size_t IMAGE_CACHE_LIMIT_BYTES = 12u * 1024u * 1024u;
	constexpr std::uint32_t FULL_REBUILD_INTERVAL_MS = 30000u;
	constexpr double PI = 3.14159265358979323846;

	using ObjectType = isobus::VirtualTerminalObjectType;

	std::uint32_t pack(std::uint8_t role, ObjectType type, std::uint16_t id)
	{
		return (static_cast<std::uint32_t>(role) << 24) | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(type)) << 16) | id;
	}

	/// Szög (fok, matematikai irány: 3 órától az óramutatóval ellentétesen) → pont a körön
	lv_point_precise_t point_on_circle(float centre, float radius, float angleDegrees)
	{
		const double radians = angleDegrees * PI / 180.0;
		lv_point_precise_t point;
		point.x = static_cast<lv_value_precise_t>(centre + radius * std::cos(radians));
		point.y = static_cast<lv_value_precise_t>(centre - radius * std::sin(radians));
		return point;
	}

	float position_in_range(std::uint32_t value, std::uint32_t minValue, std::uint32_t maxValue)
	{
		if (maxValue <= minValue)
		{
			return 0.0f;
		}
		const float position = (static_cast<float>(value) - static_cast<float>(minValue)) / static_cast<float>(maxValue - minValue);
		return std::min(1.0f, std::max(0.0f, position));
	}
} // namespace

VtRenderer::ImageBuffer::~ImageBuffer()
{
	if (nullptr != buffer)
	{
		lv_image_cache_drop(buffer);
		lv_draw_buf_destroy(buffer);
		buffer = nullptr;
	}
}

VtRenderer::VtRenderer(EspVtServer &vtServer) :
  server(vtServer)
{
}

void VtRenderer::set_areas(lv_obj_t *mask, lv_obj_t *softKeys)
{
	maskArea = mask;
	softKeyArea = softKeys;
}

int VtRenderer::sc(int value, const Context &ctx) const
{
	return static_cast<int>(std::lround(static_cast<float>(value) * ctx.scale));
}

lv_color_t VtRenderer::colour(std::uint8_t index, const Context &ctx) const
{
	const auto c = ctx.workingSet->get_colour(index);
	return lv_color_make(static_cast<std::uint8_t>(c.r * 255.0f + 0.5f), static_cast<std::uint8_t>(c.g * 255.0f + 0.5f), static_cast<std::uint8_t>(c.b * 255.0f + 0.5f));
}

lv_obj_t *VtRenderer::make_box(lv_obj_t *parent, int x, int y, int w, int h, const Context &ctx)
{
	lv_obj_t *box = lv_obj_create(parent);
	lv_obj_remove_style_all(box);
	lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
	lv_obj_set_pos(box, sc(x, ctx), sc(y, ctx));
	lv_obj_set_size(box, std::max(0, sc(w, ctx)), std::max(0, sc(h, ctx)));
	return box;
}

void VtRenderer::make_interactive(lv_obj_t *object, Role role, std::uint16_t objectId, ObjectType type)
{
	lv_obj_add_flag(object, LV_OBJ_FLAG_CLICKABLE);
	// Azonnali visszajelzés nyomáskor (nem kell hozzá újraépítés): sárga keret
	// (border_post: a gyerek objektumok, pl. képek fölé rajzolódik)
	lv_obj_set_style_border_width(object, 4, LV_STATE_PRESSED);
	lv_obj_set_style_border_color(object, lv_color_make(0xFF, 0xB0, 0x20), LV_STATE_PRESSED);
	lv_obj_set_style_border_opa(object, LV_OPA_COVER, LV_STATE_PRESSED);
	lv_obj_set_style_border_post(object, true, LV_STATE_PRESSED);
	lv_obj_set_user_data(object, reinterpret_cast<void *>(static_cast<std::uintptr_t>(pack(static_cast<std::uint8_t>(role), type, objectId))));
	lv_obj_add_event_cb(object, on_event, LV_EVENT_ALL, this);
}

void VtRenderer::clear()
{
	if (nullptr != maskArea)
	{
		lv_obj_clean(maskArea);
	}
	if (nullptr != softKeyArea)
	{
		lv_obj_clean(softKeyArea);
	}
	maskRoot = RetainedNode();
	softKeysValid = false;
	lastWorkingSet.reset();
}

void VtRenderer::next_soft_key_page()
{
	softKeyPage++;
	server.needRedraw = true;
}

void VtRenderer::rebuild()
{
	if ((nullptr == maskArea) || (nullptr == softKeyArea))
	{
		return;
	}
	createdCount = 0;

	if (imageCacheBytes > IMAGE_CACHE_LIMIT_BYTES)
	{
		// A még kirajzolt képek a saját hivatkozásuk miatt életben maradnak
		imageCache.clear();
		imageCacheBytes = 0;
	}

	auto workingSet = workingSetSource ? workingSetSource() : server.active_working_set();
	if ((nullptr == workingSet) || !server.is_ready(workingSet))
	{
		clear();
		return;
	}

	const std::uint32_t now = lv_tick_get();
	const std::uint16_t maskId = server.mask_id_of(workingSet);
	auto mask = workingSet->get_object_by_id(maskId);
	const bool maskValid = (nullptr != mask) && ((ObjectType::DataMask == mask->get_object_type()) || (ObjectType::AlarmMask == mask->get_object_type()));

	// Teljes újraépítés: más gép, más maszk, más háttér, vagy biztonsági okból 30 mp-enként
	// (pl. színpaletta változás, amit az aláírás nem követ)
	bool full = (workingSet != lastWorkingSet) || (maskId != lastMaskId) || !maskRoot.valid || ((now - lastFullRebuildMs) >= FULL_REBUILD_INTERVAL_MS);
	if (maskValid && (mask->get_background_color() != lastMaskBackground))
	{
		full = true;
	}
	if (workingSet != lastWorkingSet)
	{
		softKeyPage = 0;
	}

	Context ctx;
	ctx.workingSet = workingSet;
	ctx.scale = 1.0f;

	if (full)
	{
		lv_obj_clean(maskArea);
		lv_obj_clean(softKeyArea);
		maskRoot = RetainedNode();
		softKeysValid = false;
		lastWorkingSet = workingSet;
		lastMaskId = maskId;
		lastFullRebuildMs = now;

		if (maskValid)
		{
			lastMaskBackground = mask->get_background_color();
			lv_obj_t *background = make_box(maskArea, 0, 0, vt_layout::MASK_SIZE, vt_layout::MASK_SIZE, ctx);
			lv_obj_set_style_bg_color(background, colour(mask->get_background_color(), ctx), 0);
			lv_obj_set_style_bg_opa(background, LV_OPA_COVER, 0);
			maskRoot.inner = background;
			maskRoot.valid = true;
		}
		else
		{
			lv_obj_t *label = lv_label_create(maskArea);
			lv_label_set_text_fmt(label, "Nincs megjeleníthető maszk (ID %u)", static_cast<unsigned>(maskId));
			lv_obj_set_style_text_font(label, vt_fonts::ui(20), 0);
			lv_obj_set_style_text_color(label, lv_color_white(), 0);
			lv_obj_center(label);
		}
	}

	unsupportedCount = 0;
	if (maskValid && (nullptr != maskRoot.inner))
	{
		for (auto &kid : maskRoot.kids)
		{
			kid.second.used = false;
		}
		int run = 0;
		ctx.node = &maskRoot;
		ctx.runIndex = &run;
		render_children(maskRoot.inner, *mask, 0, 0, ctx);
		ctx.node = nullptr;
		ctx.runIndex = nullptr;
		sweep(maskRoot);
	}

	// Softkey-ek: ritkán változnak, egyben frissülnek, ha bármi változott bennük
	const std::uint16_t softKeyMaskId = server.soft_key_mask_id_of(workingSet);
	if (softKeyMaskId != lastSoftKeyMask)
	{
		softKeyPage = 0;
		lastSoftKeyMask = softKeyMaskId;
	}
	std::uint64_t softKeySignature = 0x5350u;
	{
		auto softKeyMask = workingSet->get_object_by_id(softKeyMaskId);
		softKeySignature = softKeySignature * 1099511628211ull + softKeyMaskId;
		softKeySignature = softKeySignature * 1099511628211ull + static_cast<std::uint64_t>(softKeyPage);
		if (nullptr != softKeyMask)
		{
			softKeySignature = softKeySignature * 1099511628211ull + subtree_signature(softKeyMask, ctx, 0);
		}
	}
	if (!softKeysValid || (softKeySignature != lastSoftKeySignature))
	{
		lv_obj_clean(softKeyArea);
		const std::uint32_t before = unsupportedCount;
		render_soft_keys(softKeyMaskId, ctx);
		softKeyPlaceholders = unsupportedCount - before;
		lastSoftKeySignature = softKeySignature;
		softKeysValid = true;
	}
	else
	{
		unsupportedCount += softKeyPlaceholders;
	}

	if (unsupportedCount > 0)
	{
		VT_LOGD(TAG, "%u objektum helykitöltővel", static_cast<unsigned>(unsupportedCount));
	}
}

// ---- Részleges frissítés -------------------------------------------------------------

bool VtRenderer::is_container_type(ObjectType type)
{
	return (ObjectType::Container == type) || (ObjectType::Button == type) || (ObjectType::InputList == type) || (ObjectType::OutputList == type);
}

void VtRenderer::set_inner(Context &ctx, lv_obj_t *inner) const
{
	if (nullptr != ctx.node)
	{
		ctx.node->inner = inner;
	}
}

void VtRenderer::place(lv_obj_t *object, Context &ctx) const
{
	if (nullptr == ctx.runIndex)
	{
		return;
	}
	const int index = (*ctx.runIndex)++;
	if (lv_obj_get_index(object) != index)
	{
		lv_obj_move_to_index(object, index);
	}
}

void VtRenderer::delete_objects(RetainedNode &node)
{
	for (lv_obj_t *object : node.objects)
	{
		lv_obj_delete(object);
	}
	node.objects.clear();
	node.kids.clear();
	node.inner = nullptr;
	node.valid = false;
}

void VtRenderer::sweep(RetainedNode &node)
{
	for (auto it = node.kids.begin(); it != node.kids.end();)
	{
		if (!it->second.used)
		{
			delete_objects(it->second);
			it = node.kids.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void VtRenderer::render(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	if ((nullptr == object) || (ctx.depth > MAX_DEPTH))
	{
		return;
	}
	if (nullptr == ctx.node)
	{
		render_object(parent, object, x, y, ctx);
		return;
	}

	const ObjectType type = object->get_object_type();
	if (ObjectType::ObjectPointer == type)
	{
		// Átlátszó: a mutatott objektum a szülő gyerekeként szerepel
		auto pointer = std::static_pointer_cast<isobus::ObjectPointer>(object);
		if (isobus::NULL_OBJECT_ID != pointer->get_value())
		{
			ctx.depth++;
			render(parent, ctx.workingSet->get_object_by_id(pointer->get_value()), x, y, ctx);
			ctx.depth--;
		}
		return;
	}

	// Kulcs: objektum + hely; ugyanaz az objektum ugyanott többször is szerepelhet (mutatók)
	std::uint64_t key = static_cast<std::uint64_t>(object->get_id()) | (static_cast<std::uint64_t>(static_cast<std::uint16_t>(x)) << 16) | (static_cast<std::uint64_t>(static_cast<std::uint16_t>(y)) << 32);
	RetainedNode *parentNode = ctx.node;
	auto found = parentNode->kids.find(key);
	while ((found != parentNode->kids.end()) && found->second.used)
	{
		key += (1ull << 48);
		found = parentNode->kids.find(key);
	}
	RetainedNode &node = parentNode->kids[key];
	const std::uint64_t signature = node_signature(object, ctx);

	if (node.valid && (node.signature == signature))
	{
		// Változatlan: marad, csak a helye (z-sorrend) igazodik
		node.used = true;
		for (lv_obj_t *lvObject : node.objects)
		{
			place(lvObject, ctx);
		}
		unsupportedCount += node.placeholders;
		if (is_container_type(type) && (nullptr != node.inner))
		{
			ctx.depth++;
			render_kids_retained(node, object, ctx);
			ctx.depth--;
		}
		return;
	}

	// Új vagy megváltozott: újra létrehozzuk (a gyerekeivel együtt)
	delete_objects(node);
	node.signature = signature;
	node.valid = true;
	node.used = true;
	createdCount++;

	const std::uint32_t childrenBefore = lv_obj_get_child_count(parent);
	const std::uint32_t placeholdersBefore = unsupportedCount;
	int localRun = 0;
	RetainedNode *savedNode = ctx.node;
	int *savedRun = ctx.runIndex;
	ctx.node = &node;
	ctx.runIndex = &localRun;
	render_object(parent, object, x, y, ctx);
	ctx.node = savedNode;
	ctx.runIndex = savedRun;
	node.placeholders = is_container_type(type) ? 0 : static_cast<std::uint16_t>(unsupportedCount - placeholdersBefore);

	const std::uint32_t childrenAfter = lv_obj_get_child_count(parent);
	for (std::uint32_t i = childrenBefore; i < childrenAfter; i++)
	{
		node.objects.push_back(lv_obj_get_child(parent, static_cast<std::int32_t>(i)));
	}
	for (lv_obj_t *lvObject : node.objects)
	{
		place(lvObject, ctx);
	}
}

void VtRenderer::render_kids_retained(RetainedNode &node, const std::shared_ptr<isobus::VTObject> &object, Context &ctx)
{
	for (auto &kid : node.kids)
	{
		kid.second.used = false;
	}
	int run = 0;
	RetainedNode *savedNode = ctx.node;
	int *savedRun = ctx.runIndex;
	ctx.node = &node;
	ctx.runIndex = &run;

	switch (object->get_object_type())
	{
		case ObjectType::Container:
		case ObjectType::Button:
			render_children(node.inner, *object, 0, 0, ctx);
			break;

		case ObjectType::InputList:
		case ObjectType::OutputList:
		{
			auto list = std::static_pointer_cast<isobus::ListVTObject>(object);
			const std::uint32_t index = variable_value(list->get_variable_reference(), list->get_value(), ctx);
			if (index < object->get_number_children())
			{
				render(node.inner, ctx.workingSet->get_object_by_id(object->get_child_id(static_cast<std::uint16_t>(index))), 0, 0, ctx);
			}
		}
		break;

		default:
			break;
	}

	ctx.node = savedNode;
	ctx.runIndex = savedRun;
	sweep(node);
}

namespace
{
	/// Egyszerű 64 bites hash összefűzés az aláírásokhoz
	class Hasher
	{
	public:
		void add(std::uint64_t value)
		{
			hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
			hash *= 1099511628211ull;
		}
		void add(const std::string &text)
		{
			add(text.size());
			for (const char c : text)
			{
				hash ^= static_cast<std::uint8_t>(c);
				hash *= 1099511628211ull;
			}
		}
		std::uint64_t value() const
		{
			return hash;
		}

	private:
		std::uint64_t hash = 1469598103934665603ull;
	};
} // namespace

std::uint64_t VtRenderer::font_signature(std::uint16_t fontAttributesId, const Context &ctx) const
{
	Hasher h;
	h.add(fontAttributesId);
	auto object = ctx.workingSet->get_object_by_id(fontAttributesId);
	if ((nullptr != object) && (ObjectType::FontAttributes == object->get_object_type()))
	{
		auto font = std::static_pointer_cast<isobus::FontAttributes>(object);
		h.add(font->get_colour());
		h.add(font->get_font_width_pixels());
		h.add(font->get_font_height_pixels());
		h.add(static_cast<std::uint64_t>(font->get_type()));
		h.add(font->get_style(isobus::FontAttributes::FontStyleBits::Bold));
		h.add(font->get_style(isobus::FontAttributes::FontStyleBits::ProportionalFontRendering));
		h.add(font->get_style(isobus::FontAttributes::FontStyleBits::Underlined));
		h.add(font->get_style(isobus::FontAttributes::FontStyleBits::CrossedOut));
		h.add(font->get_style(isobus::FontAttributes::FontStyleBits::Inverted));
	}
	return h.value();
}

std::uint64_t VtRenderer::line_signature(std::uint16_t lineAttributesId, const Context &ctx) const
{
	Hasher h;
	h.add(lineAttributesId);
	auto object = ctx.workingSet->get_object_by_id(lineAttributesId);
	if ((nullptr != object) && (ObjectType::LineAttributes == object->get_object_type()))
	{
		h.add(object->get_background_color());
		h.add(object->get_width());
	}
	return h.value();
}

std::uint64_t VtRenderer::fill_signature(std::uint16_t fillAttributesId, const Context &ctx) const
{
	Hasher h;
	h.add(fillAttributesId);
	auto object = ctx.workingSet->get_object_by_id(fillAttributesId);
	if ((nullptr != object) && (ObjectType::FillAttributes == object->get_object_type()))
	{
		auto fill = std::static_pointer_cast<isobus::FillAttributes>(object);
		h.add(static_cast<std::uint64_t>(fill->get_type()));
		h.add(fill->get_background_color());
	}
	return h.value();
}

std::string VtRenderer::string_text(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx) const
{
	auto text = std::static_pointer_cast<isobus::StringVTObject>(object);
	return vt_text::vt_string_to_utf8(text->displayed_value(ctx.workingSet->get_object_tree()), font_type(text->get_font_attributes(), ctx));
}

std::uint64_t VtRenderer::node_signature(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx) const
{
	Hasher h;
	const ObjectType type = object->get_object_type();
	h.add(static_cast<std::uint64_t>(type));
	h.add(object->get_width());
	h.add(object->get_height());
	h.add(object->get_background_color());
	h.add(ctx.interactive);

	switch (type)
	{
		case ObjectType::Container:
			h.add(std::static_pointer_cast<isobus::Container>(object)->get_hidden());
			break;

		case ObjectType::OutputString:
		case ObjectType::InputString:
		{
			auto text = std::static_pointer_cast<isobus::StringVTObject>(object);
			h.add(string_text(object, ctx));
			h.add(font_signature(text->get_font_attributes(), ctx));
			h.add(static_cast<std::uint64_t>(text->get_horizontal_justification()));
			h.add(static_cast<std::uint64_t>(text->get_vertical_justification()));
			h.add(text->get_option(isobus::StringVTObject::Options::AutoWrap));
			h.add(text->get_option(isobus::StringVTObject::Options::Transparent));
			if (ObjectType::InputString == type)
			{
				h.add(std::static_pointer_cast<isobus::InputString>(object)->get_enabled());
			}
		}
		break;

		case ObjectType::OutputNumber:
		case ObjectType::InputNumber:
		{
			auto number = std::static_pointer_cast<isobus::NumberVTObject>(object);
			const std::uint32_t raw = variable_value(number->get_variable_reference(), number->get_value(), ctx);
			h.add(number_text(*object, raw, number->get_font_attributes(), ctx));
			h.add(font_signature(number->get_font_attributes(), ctx));
			h.add(static_cast<std::uint64_t>(number->get_horizontal_justification()));
			h.add(static_cast<std::uint64_t>(number->get_vertical_justification()));
			h.add(number->get_option(isobus::NumberVTObject::Options::Transparent));
			if (ObjectType::InputNumber == type)
			{
				h.add(std::static_pointer_cast<isobus::InputNumber>(object)->get_option2(isobus::InputNumber::Options2::Enabled));
			}
		}
		break;

		case ObjectType::OutputRectangle:
		{
			auto rectangle = std::static_pointer_cast<isobus::OutputRectangle>(object);
			h.add(line_signature(rectangle->get_line_attributes(), ctx));
			h.add(rectangle->get_line_suppression_bitfield());
			h.add(fill_signature(rectangle->get_fill_attributes(), ctx));
		}
		break;

		case ObjectType::OutputEllipse:
		{
			auto ellipse = std::static_pointer_cast<isobus::OutputEllipse>(object);
			h.add(line_signature(ellipse->get_line_attributes(), ctx));
			h.add(fill_signature(ellipse->get_fill_attributes(), ctx));
		}
		break;

		case ObjectType::OutputLine:
		{
			auto line = std::static_pointer_cast<isobus::OutputLine>(object);
			h.add(line_signature(line->get_line_attributes(), ctx));
			h.add(static_cast<std::uint64_t>(line->get_line_direction()));
		}
		break;

		case ObjectType::OutputPolygon:
		{
			auto polygon = std::static_pointer_cast<isobus::OutputPolygon>(object);
			h.add(line_signature(polygon->get_line_attributes(), ctx));
			h.add(fill_signature(polygon->get_fill_attributes(), ctx));
			h.add(static_cast<std::uint64_t>(polygon->get_type()));
			h.add(polygon->get_number_of_points());
			for (std::uint8_t i = 0; i < polygon->get_number_of_points(); i++)
			{
				const auto point = polygon->get_point(i);
				h.add((static_cast<std::uint64_t>(static_cast<std::uint16_t>(point.xValue)) << 16) | static_cast<std::uint16_t>(point.yValue));
			}
		}
		break;

		case ObjectType::PictureGraphic:
		{
			auto picture = std::static_pointer_cast<isobus::PictureGraphic>(object);
			h.add(reinterpret_cast<std::uintptr_t>(object.get()));
			h.add(picture->get_actual_width());
			h.add(picture->get_actual_height());
			h.add(picture->get_raw_data().size());
			h.add(picture->get_option(isobus::PictureGraphic::Options::Transparent));
			h.add(picture->get_transparency_colour());
		}
		break;

		case ObjectType::OutputMeter:
		{
			auto meter = std::static_pointer_cast<isobus::OutputMeter>(object);
			h.add(meter->get_option(isobus::OutputMeter::Options::DeflectionDirection));
			h.add(meter->get_option(isobus::OutputMeter::Options::DrawBorder));
			h.add(meter->get_option(isobus::OutputMeter::Options::DrawArc));
			h.add(meter->get_option(isobus::OutputMeter::Options::DrawTicks));
			h.add(meter->get_start_angle());
			h.add(meter->get_end_angle());
			h.add(meter->get_arc_and_tick_colour());
			h.add(meter->get_border_colour());
			h.add(meter->get_needle_colour());
			h.add(meter->get_number_of_ticks());
			h.add(meter->get_min_value());
			h.add(meter->get_max_value());
			h.add(variable_value(meter->get_variable_reference(), meter->get_value(), ctx));
		}
		break;

		case ObjectType::OutputLinearBarGraph:
		{
			auto bar = std::static_pointer_cast<isobus::OutputLinearBarGraph>(object);
			h.add(bar->get_option(isobus::OutputLinearBarGraph::Options::AxisOrientation));
			h.add(bar->get_option(isobus::OutputLinearBarGraph::Options::Direction));
			h.add(bar->get_option(isobus::OutputLinearBarGraph::Options::BarGraphType));
			h.add(bar->get_option(isobus::OutputLinearBarGraph::Options::DrawTargetLine));
			h.add(bar->get_option(isobus::OutputLinearBarGraph::Options::DrawBorder));
			h.add(bar->get_colour());
			h.add(bar->get_target_line_colour());
			h.add(bar->get_min_value());
			h.add(bar->get_max_value());
			h.add(variable_value(bar->get_variable_reference(), bar->get_value(), ctx));
			h.add(variable_value(bar->get_target_value_reference(), bar->get_target_value(), ctx));
		}
		break;

		case ObjectType::OutputArchedBarGraph:
		{
			auto bar = std::static_pointer_cast<isobus::OutputArchedBarGraph>(object);
			h.add(bar->get_option(isobus::OutputArchedBarGraph::Options::Deflection));
			h.add(bar->get_option(isobus::OutputArchedBarGraph::Options::DrawBorder));
			h.add(bar->get_option(isobus::OutputArchedBarGraph::Options::DrawTargetLine));
			h.add(bar->get_start_angle());
			h.add(bar->get_end_angle());
			h.add(bar->get_bar_graph_width());
			h.add(bar->get_colour());
			h.add(bar->get_target_line_colour());
			h.add(bar->get_min_value());
			h.add(bar->get_max_value());
			h.add(variable_value(bar->get_variable_reference(), bar->get_value(), ctx));
			h.add(variable_value(bar->get_target_value_reference(), bar->get_target_value(), ctx));
		}
		break;

		case ObjectType::Button:
		{
			auto button = std::static_pointer_cast<isobus::Button>(object);
			h.add(button->get_option(isobus::Button::Options::Latchable));
			h.add(button->get_option(isobus::Button::Options::CurrentButtonStateIfLatchable));
			h.add(button->get_option(isobus::Button::Options::NoBorder));
			h.add(button->get_option(isobus::Button::Options::SuppressBorder));
			h.add(button->get_option(isobus::Button::Options::TransparentBackground));
			h.add(button->get_option(isobus::Button::Options::Disabled));
			h.add(button->get_border_colour());
			h.add(server.is_key_held(object->get_id()));
		}
		break;

		case ObjectType::InputList:
		case ObjectType::OutputList:
		{
			auto list = std::static_pointer_cast<isobus::ListVTObject>(object);
			h.add(variable_value(list->get_variable_reference(), list->get_value(), ctx));
			h.add(object->get_number_children());
			if (ObjectType::InputList == type)
			{
				h.add(std::static_pointer_cast<isobus::InputList>(object)->get_option(isobus::InputList::Options::Enabled));
			}
		}
		break;

		case ObjectType::InputBoolean:
		{
			auto input = std::static_pointer_cast<isobus::InputBoolean>(object);
			h.add(font_signature(input->get_foreground_colour_object_id(), ctx));
			h.add(variable_value(input->get_variable_reference(), input->get_value(), ctx));
			h.add(input->get_enabled());
		}
		break;

		case ObjectType::Key:
			h.add(server.is_key_held(object->get_id()));
			break;

		case ObjectType::ObjectPointer:
			h.add(std::static_pointer_cast<isobus::ObjectPointer>(object)->get_value());
			break;

		default:
			break;
	}
	return h.value();
}

std::uint64_t VtRenderer::subtree_signature(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx, int depth) const
{
	if ((nullptr == object) || (depth > MAX_DEPTH))
	{
		return 0;
	}
	Hasher h;
	h.add(object->get_id());
	h.add(node_signature(object, ctx));
	if (ObjectType::ObjectPointer == object->get_object_type())
	{
		const std::uint16_t target = std::static_pointer_cast<isobus::ObjectPointer>(object)->get_value();
		if (isobus::NULL_OBJECT_ID != target)
		{
			h.add(subtree_signature(ctx.workingSet->get_object_by_id(target), ctx, depth + 1));
		}
		return h.value();
	}
	for (std::uint16_t i = 0; i < object->get_number_children(); i++)
	{
		h.add(object->get_child_id(i));
		h.add((static_cast<std::uint64_t>(static_cast<std::uint16_t>(object->get_child_x(i))) << 16) | static_cast<std::uint16_t>(object->get_child_y(i)));
		h.add(subtree_signature(ctx.workingSet->get_object_by_id(object->get_child_id(i)), ctx, depth + 1));
	}
	return h.value();
}

void VtRenderer::render_children(lv_obj_t *parent, const isobus::VTObject &object, int offsetX, int offsetY, Context &ctx)
{
	for (std::uint16_t i = 0; i < object.get_number_children(); i++)
	{
		auto child = ctx.workingSet->get_object_by_id(object.get_child_id(i));
		if (nullptr != child)
		{
			render(parent, child, offsetX + object.get_child_x(i), offsetY + object.get_child_y(i), ctx);
		}
	}
}

void VtRenderer::render_object(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	if ((nullptr == object) || (ctx.depth > MAX_DEPTH))
	{
		return;
	}
	ctx.depth++;

	switch (object->get_object_type())
	{
		case ObjectType::Container:
		{
			auto container = std::static_pointer_cast<isobus::Container>(object);
			if (!container->get_hidden())
			{
				lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
				set_inner(ctx, box);
				render_children(box, *object, 0, 0, ctx);
			}
		}
		break;

		case ObjectType::ObjectPointer:
		{
			auto pointer = std::static_pointer_cast<isobus::ObjectPointer>(object);
			if (isobus::NULL_OBJECT_ID != pointer->get_value())
			{
				render(parent, ctx.workingSet->get_object_by_id(pointer->get_value()), x, y, ctx);
			}
		}
		break;

		case ObjectType::OutputString:
		case ObjectType::InputString:
		{
			auto text = std::static_pointer_cast<isobus::StringVTObject>(object);
			lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
			const std::uint8_t type = font_type(text->get_font_attributes(), ctx);
			const std::string utf8 = vt_text::vt_string_to_utf8(text->displayed_value(ctx.workingSet->get_object_tree()), type);
			render_text(box,
			            utf8,
			            text->get_font_attributes(),
			            static_cast<std::uint8_t>(text->get_horizontal_justification()),
			            static_cast<std::uint8_t>(text->get_vertical_justification()),
			            text->get_option(isobus::StringVTObject::Options::AutoWrap),
			            text->get_option(isobus::StringVTObject::Options::Transparent),
			            object->get_background_color(),
			            ctx);

			if (ObjectType::InputString == object->get_object_type())
			{
				auto input = std::static_pointer_cast<isobus::InputString>(object);
				if (!input->get_enabled())
				{
					lv_obj_set_style_opa(box, LV_OPA_60, 0);
				}
				else if (ctx.interactive)
				{
					make_interactive(box, Role::Input, object->get_id(), ObjectType::InputString);
				}
			}
		}
		break;

		case ObjectType::OutputNumber:
		case ObjectType::InputNumber:
		{
			auto number = std::static_pointer_cast<isobus::NumberVTObject>(object);
			lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
			const std::uint32_t raw = variable_value(number->get_variable_reference(), number->get_value(), ctx);
			render_text(box,
			            number_text(*object, raw, number->get_font_attributes(), ctx),
			            number->get_font_attributes(),
			            static_cast<std::uint8_t>(number->get_horizontal_justification()),
			            static_cast<std::uint8_t>(number->get_vertical_justification()),
			            false,
			            number->get_option(isobus::NumberVTObject::Options::Transparent),
			            object->get_background_color(),
			            ctx);

			if (ObjectType::InputNumber == object->get_object_type())
			{
				auto input = std::static_pointer_cast<isobus::InputNumber>(object);
				if (!input->get_option2(isobus::InputNumber::Options2::Enabled))
				{
					lv_obj_set_style_opa(box, LV_OPA_60, 0);
				}
				else if (ctx.interactive)
				{
					make_interactive(box, Role::Input, object->get_id(), ObjectType::InputNumber);
				}
			}
		}
		break;

		case ObjectType::OutputRectangle:
			render_rectangle(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputEllipse:
			render_ellipse(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputLine:
			render_line(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputPolygon:
			render_polygon(parent, object, x, y, ctx);
			break;

		case ObjectType::PictureGraphic:
			render_picture(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputMeter:
			render_meter(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputLinearBarGraph:
			render_linear_bar(parent, object, x, y, ctx);
			break;

		case ObjectType::OutputArchedBarGraph:
			render_arched_bar(parent, object, x, y, ctx);
			break;

		case ObjectType::Button:
			render_button(parent, object, x, y, ctx);
			break;

		case ObjectType::InputList:
			render_list(parent, object, x, y, ctx, true);
			break;

		case ObjectType::OutputList:
			render_list(parent, object, x, y, ctx, false);
			break;

		case ObjectType::InputBoolean:
			render_boolean(parent, object, x, y, ctx);
			break;

		// Nem látható objektumok: nincs teendő
		case ObjectType::NumberVariable:
		case ObjectType::StringVariable:
		case ObjectType::FontAttributes:
		case ObjectType::LineAttributes:
		case ObjectType::FillAttributes:
		case ObjectType::InputAttributes:
		case ObjectType::ExtendedInputAttributes:
		case ObjectType::Macro:
		case ObjectType::ColourMap:
		case ObjectType::ObjectLabelRefrenceList:
		case ObjectType::AuxiliaryFunctionType1:
		case ObjectType::AuxiliaryFunctionType2:
		case ObjectType::AuxiliaryInputType1:
		case ObjectType::AuxiliaryInputType2:
		case ObjectType::AuxiliaryControlDesignatorType2:
			break;

		default:
			render_placeholder(parent, object, x, y, ctx);
			break;
	}
	ctx.depth--;
}

// ---- Szöveg és szám --------------------------------------------------------------------

std::uint8_t VtRenderer::font_type(std::uint16_t fontAttributesId, const Context &ctx) const
{
	auto object = ctx.workingSet->get_object_by_id(fontAttributesId);
	if ((nullptr != object) && (ObjectType::FontAttributes == object->get_object_type()))
	{
		return static_cast<std::uint8_t>(std::static_pointer_cast<isobus::FontAttributes>(object)->get_type());
	}
	return 0;
}

std::uint32_t VtRenderer::variable_value(std::uint16_t variableId, std::uint32_t fallback, const Context &ctx) const
{
	if (isobus::NULL_OBJECT_ID == variableId)
	{
		return fallback;
	}
	auto variable = ctx.workingSet->get_object_by_id(variableId);
	if ((nullptr != variable) && (ObjectType::NumberVariable == variable->get_object_type()))
	{
		return std::static_pointer_cast<isobus::NumberVariable>(variable)->get_value();
	}
	return fallback;
}

std::string VtRenderer::number_text(const isobus::VTObject &object, std::uint32_t rawValue, std::uint16_t fontAttributesId, const Context &ctx) const
{
	const auto &number = static_cast<const isobus::NumberVTObject &>(object);
	vt_text::NumberFormat format;
	format.decimals = number.get_number_of_decimals();
	format.exponential = number.get_format();
	format.leadingZeros = number.get_option(isobus::NumberVTObject::Options::DisplayLeadingZeros);
	format.zeroAsBlank = number.get_option(isobus::NumberVTObject::Options::DisplayZeroAsBlank);
	format.truncate = number.get_option(isobus::NumberVTObject::Options::Truncate);
	format.decimalSymbol = server.decimal_symbol();

	auto font = ctx.workingSet->get_object_by_id(fontAttributesId);
	if ((nullptr != font) && (ObjectType::FontAttributes == font->get_object_type()))
	{
		const std::uint8_t charWidth = std::static_pointer_cast<isobus::FontAttributes>(font)->get_font_width_pixels();
		if (charWidth > 0)
		{
			format.fieldWidthChars = static_cast<std::uint16_t>(object.get_width() / charWidth);
		}
	}
	return vt_text::format_number(vt_text::scaled_value(rawValue, number.get_offset(), number.get_scale()), format);
}

void VtRenderer::render_text(lv_obj_t *box, const std::string &utf8, std::uint16_t fontAttributesId, std::uint8_t hJust, std::uint8_t vJust, bool wrap, bool transparent, std::uint8_t backgroundColour, const Context &ctx)
{
	lv_color_t textColour = lv_color_black();
	lv_color_t bgColour = colour(backgroundColour, ctx);
	int cellWidth = 8;
	int cellHeight = 12;
	bool bold = false;
	bool proportional = false;
	bool underline = false;
	bool crossed = false;
	bool inverted = false;

	auto object = ctx.workingSet->get_object_by_id(fontAttributesId);
	if ((nullptr != object) && (ObjectType::FontAttributes == object->get_object_type()))
	{
		auto font = std::static_pointer_cast<isobus::FontAttributes>(object);
		textColour = colour(font->get_colour(), ctx);
		cellWidth = std::max<int>(1, font->get_font_width_pixels());
		cellHeight = std::max<int>(1, font->get_font_height_pixels());
		bold = font->get_style(isobus::FontAttributes::FontStyleBits::Bold);
		proportional = font->get_style(isobus::FontAttributes::FontStyleBits::ProportionalFontRendering);
		underline = font->get_style(isobus::FontAttributes::FontStyleBits::Underlined);
		crossed = font->get_style(isobus::FontAttributes::FontStyleBits::CrossedOut);
		inverted = font->get_style(isobus::FontAttributes::FontStyleBits::Inverted);
	}

	if (inverted)
	{
		std::swap(textColour, bgColour);
		transparent = false;
	}
	if (!transparent)
	{
		lv_obj_set_style_bg_color(box, bgColour, 0);
		lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
	}
	if (utf8.empty())
	{
		return;
	}

	int letterSpacing = 0;
	const lv_font_t *lvFont = vt_fonts::for_cell(sc(cellWidth, ctx), sc(cellHeight, ctx), bold, proportional, letterSpacing);

	lv_obj_t *label = lv_label_create(box);
	lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
	lv_label_set_text(label, utf8.c_str());
	lv_obj_set_style_text_font(label, lvFont, 0);
	lv_obj_set_style_text_color(label, textColour, 0);
	lv_obj_set_style_text_letter_space(label, letterSpacing, 0);
	lv_obj_set_style_text_line_space(label, 0, 0);
	lv_obj_set_width(label, lv_obj_get_style_width(box, LV_PART_MAIN));
	lv_label_set_long_mode(label, wrap ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_CLIP);

	lv_text_align_t align = LV_TEXT_ALIGN_LEFT;
	if (1 == hJust)
	{
		align = LV_TEXT_ALIGN_CENTER;
	}
	else if (2 == hJust)
	{
		align = LV_TEXT_ALIGN_RIGHT;
	}
	lv_obj_set_style_text_align(label, align, 0);

	int decor = LV_TEXT_DECOR_NONE;
	if (underline)
	{
		decor |= LV_TEXT_DECOR_UNDERLINE;
	}
	if (crossed)
	{
		decor |= LV_TEXT_DECOR_STRIKETHROUGH;
	}
	lv_obj_set_style_text_decor(label, static_cast<lv_text_decor_t>(decor), 0);

	if (1 == vJust)
	{
		lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
	}
	else if (2 == vJust)
	{
		lv_obj_align(label, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	}
	else
	{
		lv_obj_align(label, LV_ALIGN_TOP_LEFT, 0, 0);
	}
}

// ---- Grafikus elemek ---------------------------------------------------------------------

void VtRenderer::apply_line_attributes(lv_obj_t *box, std::uint16_t lineAttributesId, const Context &ctx, int &lineWidth, lv_color_t &lineColour) const
{
	lineWidth = 0;
	lineColour = lv_color_black();
	auto object = ctx.workingSet->get_object_by_id(lineAttributesId);
	if ((nullptr != object) && (ObjectType::LineAttributes == object->get_object_type()))
	{
		lineColour = colour(object->get_background_color(), ctx);
		lineWidth = object->get_width();
		if (lineWidth > 0)
		{
			lineWidth = std::max(1, sc(lineWidth, ctx));
		}
	}
	if ((nullptr != box) && (lineWidth > 0))
	{
		lv_obj_set_style_border_color(box, lineColour, 0);
		lv_obj_set_style_border_width(box, lineWidth, 0);
		lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);
	}
}

void VtRenderer::render_rectangle(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto rectangle = std::static_pointer_cast<isobus::OutputRectangle>(object);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);

	int lineWidth = 0;
	lv_color_t lineColour;
	apply_line_attributes(box, rectangle->get_line_attributes(), ctx, lineWidth, lineColour);

	if (lineWidth > 0)
	{
		const std::uint8_t suppression = rectangle->get_line_suppression_bitfield();
		int sides = LV_BORDER_SIDE_NONE;
		if (0 == (suppression & 0x01))
		{
			sides |= LV_BORDER_SIDE_TOP;
		}
		if (0 == (suppression & 0x02))
		{
			sides |= LV_BORDER_SIDE_RIGHT;
		}
		if (0 == (suppression & 0x04))
		{
			sides |= LV_BORDER_SIDE_BOTTOM;
		}
		if (0 == (suppression & 0x08))
		{
			sides |= LV_BORDER_SIDE_LEFT;
		}
		lv_obj_set_style_border_side(box, static_cast<lv_border_side_t>(sides), 0);
	}

	auto fillObject = ctx.workingSet->get_object_by_id(rectangle->get_fill_attributes());
	if ((nullptr != fillObject) && (ObjectType::FillAttributes == fillObject->get_object_type()))
	{
		auto fill = std::static_pointer_cast<isobus::FillAttributes>(fillObject);
		switch (fill->get_type())
		{
			case isobus::FillAttributes::FillType::FillWithLineColor:
				lv_obj_set_style_bg_color(box, lineColour, 0);
				lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
				break;

			case isobus::FillAttributes::FillType::FillWithSpecifiedColorInFillColorAttribute:
			case isobus::FillAttributes::FillType::FillWithPatternGivenByFillPatternAttribute: // minta helyett a kitöltő szín
				lv_obj_set_style_bg_color(box, colour(fill->get_background_color(), ctx), 0);
				lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
				break;

			default:
				break;
		}
	}
}

void VtRenderer::render_ellipse(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	// Ív-szeletek (nyitott ellipszis, szelet) helyett teljes ellipszis: a gyakorlatban ritkák
	auto ellipse = std::static_pointer_cast<isobus::OutputEllipse>(object);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
	lv_obj_set_style_radius(box, LV_RADIUS_CIRCLE, 0);

	int lineWidth = 0;
	lv_color_t lineColour;
	apply_line_attributes(box, ellipse->get_line_attributes(), ctx, lineWidth, lineColour);

	auto fillObject = ctx.workingSet->get_object_by_id(ellipse->get_fill_attributes());
	if ((nullptr != fillObject) && (ObjectType::FillAttributes == fillObject->get_object_type()))
	{
		auto fill = std::static_pointer_cast<isobus::FillAttributes>(fillObject);
		if (isobus::FillAttributes::FillType::FillWithLineColor == fill->get_type())
		{
			lv_obj_set_style_bg_color(box, lineColour, 0);
			lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
		}
		else if (isobus::FillAttributes::FillType::NoFill != fill->get_type())
		{
			lv_obj_set_style_bg_color(box, colour(fill->get_background_color(), ctx), 0);
			lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
		}
	}
}

void VtRenderer::render_line(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto line = std::static_pointer_cast<isobus::OutputLine>(object);
	const int w = sc(object->get_width(), ctx);
	const int h = sc(object->get_height(), ctx);

	int lineWidth = 0;
	lv_color_t lineColour;
	apply_line_attributes(nullptr, line->get_line_attributes(), ctx, lineWidth, lineColour);
	if (lineWidth <= 0)
	{
		return;
	}

	// Vízszintes / függőleges vonal: egyszerű kitöltött téglalap (éles, gyors)
	if ((h <= 1) || (w <= 1))
	{
		lv_obj_t *box = make_box(parent, x, y, 0, 0, ctx);
		lv_obj_set_size(box, std::max(w, (w <= 1) ? lineWidth : w), std::max(h, (h <= 1) ? lineWidth : h));
		lv_obj_set_style_bg_color(box, lineColour, 0);
		lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
		return;
	}

	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
	lv_obj_t *canvas = make_canvas(box, w, h);
	if (nullptr == canvas)
	{
		return;
	}
	lv_layer_t layer;
	lv_canvas_init_layer(canvas, &layer);
	lv_draw_line_dsc_t dsc;
	lv_draw_line_dsc_init(&dsc);
	dsc.color = lineColour;
	dsc.width = lineWidth;
	if (isobus::OutputLine::LineDirection::TopLeftToBottomRight == line->get_line_direction())
	{
		dsc.p1.x = 0;
		dsc.p1.y = 0;
		dsc.p2.x = w - 1;
		dsc.p2.y = h - 1;
	}
	else
	{
		dsc.p1.x = 0;
		dsc.p1.y = h - 1;
		dsc.p2.x = w - 1;
		dsc.p2.y = 0;
	}
	lv_draw_line(&layer, &dsc);
	lv_canvas_finish_layer(canvas, &layer);
}

lv_obj_t *VtRenderer::make_canvas(lv_obj_t *box, int w, int h)
{
	if ((w <= 0) || (h <= 0))
	{
		return nullptr;
	}
	lv_draw_buf_t *buffer = lv_draw_buf_create(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
	if (nullptr == buffer)
	{
		VT_LOGW(TAG, "Nincs memória vászonhoz (%dx%d)", w, h);
		return nullptr;
	}
	lv_draw_buf_clear(buffer, nullptr);
	lv_obj_t *canvas = lv_canvas_create(box);
	lv_obj_remove_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
	lv_canvas_set_draw_buf(canvas, buffer);
	lv_obj_add_event_cb(canvas, on_canvas_deleted, LV_EVENT_DELETE, buffer);
	return canvas;
}

void VtRenderer::on_canvas_deleted(lv_event_t *event)
{
	auto *buffer = static_cast<lv_draw_buf_t *>(lv_event_get_user_data(event));
	if (nullptr != buffer)
	{
		lv_image_cache_drop(buffer);
		lv_draw_buf_destroy(buffer);
	}
}

void VtRenderer::render_polygon(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto polygon = std::static_pointer_cast<isobus::OutputPolygon>(object);
	const int w = sc(object->get_width(), ctx);
	const int h = sc(object->get_height(), ctx);
	const std::uint8_t count = polygon->get_number_of_points();
	if (count < 2)
	{
		return;
	}

	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
	lv_obj_t *canvas = make_canvas(box, w, h);
	if (nullptr == canvas)
	{
		return;
	}

	std::vector<lv_point_precise_t> points;
	for (std::uint8_t i = 0; i < count; i++)
	{
		const auto point = polygon->get_point(i);
		lv_point_precise_t p;
		p.x = static_cast<lv_value_precise_t>(point.xValue * ctx.scale);
		p.y = static_cast<lv_value_precise_t>(point.yValue * ctx.scale);
		points.push_back(p);
	}

	lv_layer_t layer;
	lv_canvas_init_layer(canvas, &layer);

	// Kitöltés: háromszög-legyezővel (konvex sokszögre pontos)
	auto fillObject = ctx.workingSet->get_object_by_id(polygon->get_fill_attributes());
	int lineWidth = 0;
	lv_color_t lineColour;
	apply_line_attributes(nullptr, polygon->get_line_attributes(), ctx, lineWidth, lineColour);

	if ((count >= 3) && (nullptr != fillObject) && (ObjectType::FillAttributes == fillObject->get_object_type()) &&
	    (isobus::OutputPolygon::PolygonType::Open != polygon->get_type()))
	{
		auto fill = std::static_pointer_cast<isobus::FillAttributes>(fillObject);
		if (isobus::FillAttributes::FillType::NoFill != fill->get_type())
		{
			lv_draw_triangle_dsc_t tri;
			lv_draw_triangle_dsc_init(&tri);
			tri.color = (isobus::FillAttributes::FillType::FillWithLineColor == fill->get_type()) ? lineColour : colour(fill->get_background_color(), ctx);
			tri.opa = LV_OPA_COVER;
			for (std::uint8_t i = 1; (i + 1) < count; i++)
			{
				tri.p[0] = points[0];
				tri.p[1] = points[i];
				tri.p[2] = points[i + 1];
				lv_draw_triangle(&layer, &tri);
			}
		}
	}

	if (lineWidth > 0)
	{
		lv_draw_line_dsc_t dsc;
		lv_draw_line_dsc_init(&dsc);
		dsc.color = lineColour;
		dsc.width = lineWidth;
		const bool closed = (isobus::OutputPolygon::PolygonType::Open != polygon->get_type());
		const std::uint8_t segments = closed ? count : static_cast<std::uint8_t>(count - 1);
		for (std::uint8_t i = 0; i < segments; i++)
		{
			dsc.p1 = points[i];
			dsc.p2 = points[(i + 1) % count];
			lv_draw_line(&layer, &dsc);
		}
	}
	lv_canvas_finish_layer(canvas, &layer);
}

std::shared_ptr<VtRenderer::ImageBuffer> VtRenderer::picture_buffer(const std::shared_ptr<isobus::VTObject> &object, int outW, int outH, const Context &ctx)
{
	const ImageKey key(object.get(), outW, outH);
	auto found = imageCache.find(key);
	if (found != imageCache.end())
	{
		return found->second;
	}

	auto picture = std::static_pointer_cast<isobus::PictureGraphic>(object);
	const int actualW = picture->get_actual_width();
	const int actualH = picture->get_actual_height();
	auto &raw = picture->get_raw_data();
	if ((actualW <= 0) || (actualH <= 0) || (raw.size() < static_cast<std::size_t>(actualW) * static_cast<std::size_t>(actualH)))
	{
		return nullptr;
	}

	auto image = std::make_shared<ImageBuffer>();
	image->buffer = lv_draw_buf_create(static_cast<std::uint32_t>(outW), static_cast<std::uint32_t>(outH), LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
	if (nullptr == image->buffer)
	{
		VT_LOGW(TAG, "Nincs memória képhez (%dx%d)", outW, outH);
		return nullptr;
	}
	image->bytes = static_cast<std::size_t>(image->buffer->header.stride) * static_cast<std::size_t>(outH);

	// Paletta előre kiszámolva (256 szín)
	lv_color32_t palette[256];
	for (int i = 0; i < 256; i++)
	{
		const auto c = ctx.workingSet->get_colour(static_cast<std::uint8_t>(i));
		palette[i].red = static_cast<std::uint8_t>(c.r * 255.0f + 0.5f);
		palette[i].green = static_cast<std::uint8_t>(c.g * 255.0f + 0.5f);
		palette[i].blue = static_cast<std::uint8_t>(c.b * 255.0f + 0.5f);
		palette[i].alpha = 0xFF;
	}
	const bool transparent = picture->get_option(isobus::PictureGraphic::Options::Transparent);
	const std::uint8_t transparentIndex = picture->get_transparency_colour();

	// Legközelebbi szomszéd skálázás: éles ikonok, nincs elmosódás
	for (int row = 0; row < outH; row++)
	{
		const int sourceRow = std::min(actualH - 1, (row * actualH) / outH);
		auto *destination = reinterpret_cast<lv_color32_t *>(image->buffer->data + static_cast<std::size_t>(row) * image->buffer->header.stride);
		const std::uint8_t *source = raw.data() + static_cast<std::size_t>(sourceRow) * static_cast<std::size_t>(actualW);
		for (int column = 0; column < outW; column++)
		{
			const std::uint8_t index = source[std::min(actualW - 1, (column * actualW) / outW)];
			destination[column] = palette[index];
			if (transparent && (index == transparentIndex))
			{
				destination[column].alpha = 0;
			}
		}
	}

	imageCache[key] = image;
	imageCacheBytes += image->bytes;
	return image;
}

void VtRenderer::on_image_deleted(lv_event_t *event)
{
	auto *holder = static_cast<std::shared_ptr<ImageBuffer> *>(lv_event_get_user_data(event));
	delete holder;
}

void VtRenderer::render_picture(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	const int w = sc(object->get_width(), ctx);
	const int h = std::max(1, sc(object->get_height(), ctx));
	if (w <= 0)
	{
		return;
	}

	// A PictureGraphic magassága a szélességből és az eredeti arányból adódik
	auto picture = std::static_pointer_cast<isobus::PictureGraphic>(object);
	int outH = h;
	if ((picture->get_actual_width() > 0) && (picture->get_actual_height() > 0))
	{
		outH = std::max(1, static_cast<int>(std::lround(static_cast<double>(w) * picture->get_actual_height() / picture->get_actual_width())));
	}

	auto image = picture_buffer(object, w, outH, ctx);
	if (nullptr == image)
	{
		render_placeholder(parent, object, x, y, ctx);
		return;
	}

	lv_obj_t *img = lv_image_create(parent);
	lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_pos(img, sc(x, ctx), sc(y, ctx));
	lv_image_set_src(img, image->buffer);
	lv_obj_add_event_cb(img, on_image_deleted, LV_EVENT_DELETE, new std::shared_ptr<ImageBuffer>(image));
}

void VtRenderer::render_meter(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto meter = std::static_pointer_cast<isobus::OutputMeter>(object);
	const int size = sc(object->get_width(), ctx);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_width(), ctx);
	lv_obj_t *canvas = make_canvas(box, size, size);
	if (nullptr == canvas)
	{
		return;
	}

	const float centre = static_cast<float>(size) / 2.0f;
	const float radius = centre - 1.0f;
	const bool clockwise = meter->get_option(isobus::OutputMeter::Options::DeflectionDirection);
	const float startAngle = meter->get_start_angle() * 2.0f;
	int sweep = ((meter->get_end_angle() - meter->get_start_angle()) * 2) % 360;
	if (sweep <= 0)
	{
		sweep += 360;
	}
	const float minAngle = clockwise ? startAngle + static_cast<float>(sweep) : startAngle;
	const float signedSweep = clockwise ? -static_cast<float>(sweep) : static_cast<float>(sweep);

	lv_layer_t layer;
	lv_canvas_init_layer(canvas, &layer);

	const lv_color_t arcColour = colour(meter->get_arc_and_tick_colour(), ctx);

	if (meter->get_option(isobus::OutputMeter::Options::DrawBorder))
	{
		lv_obj_set_style_border_color(box, colour(meter->get_border_colour(), ctx), 0);
		lv_obj_set_style_border_width(box, 1, 0);
	}

	if (meter->get_option(isobus::OutputMeter::Options::DrawArc))
	{
		lv_draw_arc_dsc_t arc;
		lv_draw_arc_dsc_init(&arc);
		arc.color = arcColour;
		arc.width = std::max(1, sc(2, ctx));
		arc.center.x = static_cast<int32_t>(centre);
		arc.center.y = static_cast<int32_t>(centre);
		arc.radius = static_cast<std::uint16_t>(std::max(1.0f, radius));
		// LVGL szögek: 3 órától az óramutató irányában
		const float a1 = std::min(minAngle, minAngle + signedSweep);
		const float a2 = std::max(minAngle, minAngle + signedSweep);
		arc.start_angle = static_cast<lv_value_precise_t>(360.0f - a2);
		arc.end_angle = static_cast<lv_value_precise_t>(360.0f - a1);
		lv_draw_arc(&layer, &arc);
	}

	lv_draw_line_dsc_t line;
	lv_draw_line_dsc_init(&line);

	if (meter->get_option(isobus::OutputMeter::Options::DrawTicks) && (meter->get_number_of_ticks() > 0))
	{
		line.color = arcColour;
		line.width = 1;
		const float tickLength = std::max(2.0f, static_cast<float>(size) / 10.0f);
		const std::uint8_t ticks = meter->get_number_of_ticks();
		for (std::uint8_t i = 0; i < ticks; i++)
		{
			const float position = (1 == ticks) ? 0.5f : static_cast<float>(i) / static_cast<float>(ticks - 1);
			const float angle = minAngle + signedSweep * position;
			line.p1 = point_on_circle(centre, radius, angle);
			line.p2 = point_on_circle(centre, radius - tickLength, angle);
			lv_draw_line(&layer, &line);
		}
	}

	const std::uint32_t value = variable_value(meter->get_variable_reference(), meter->get_value(), ctx);
	const float position = position_in_range(value, meter->get_min_value(), meter->get_max_value());
	line.color = colour(meter->get_needle_colour(), ctx);
	line.width = std::max(2, sc(3, ctx));
	line.round_end = 1;
	line.p1.x = static_cast<lv_value_precise_t>(centre);
	line.p1.y = static_cast<lv_value_precise_t>(centre);
	line.p2 = point_on_circle(centre, radius - 2.0f, minAngle + signedSweep * position);
	lv_draw_line(&layer, &line);

	lv_canvas_finish_layer(canvas, &layer);
}

void VtRenderer::render_linear_bar(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto bar = std::static_pointer_cast<isobus::OutputLinearBarGraph>(object);
	const int w = sc(object->get_width(), ctx);
	const int h = sc(object->get_height(), ctx);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);

	const bool horizontal = bar->get_option(isobus::OutputLinearBarGraph::Options::AxisOrientation);
	const bool growsPositive = bar->get_option(isobus::OutputLinearBarGraph::Options::Direction);
	const bool lineOnly = bar->get_option(isobus::OutputLinearBarGraph::Options::BarGraphType);
	const lv_color_t barColour = colour(bar->get_colour(), ctx);
	const int length = horizontal ? w : h;

	const float valuePosition = position_in_range(variable_value(bar->get_variable_reference(), bar->get_value(), ctx), bar->get_min_value(), bar->get_max_value());
	const float targetPosition = position_in_range(variable_value(bar->get_target_value_reference(), bar->get_target_value(), ctx), bar->get_min_value(), bar->get_max_value());

	auto band = [&](float distance, float size, lv_color_t c) {
		lv_obj_t *rect = lv_obj_create(box);
		lv_obj_remove_style_all(rect);
		lv_obj_remove_flag(rect, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_style_bg_color(rect, c, 0);
		lv_obj_set_style_bg_opa(rect, LV_OPA_COVER, 0);
		const int d = static_cast<int>(std::lround(distance));
		const int s = std::max(1, static_cast<int>(std::lround(size)));
		if (horizontal)
		{
			lv_obj_set_pos(rect, growsPositive ? d : (w - d - s), 0);
			lv_obj_set_size(rect, s, h);
		}
		else
		{
			lv_obj_set_pos(rect, 0, growsPositive ? (h - d - s) : d);
			lv_obj_set_size(rect, w, s);
		}
	};

	if (lineOnly)
	{
		const float lineWidth = std::min(3.0f, static_cast<float>(length));
		band(valuePosition * (length - lineWidth), lineWidth, barColour);
	}
	else if (valuePosition > 0.0f)
	{
		band(0.0f, valuePosition * length, barColour);
	}

	if (bar->get_option(isobus::OutputLinearBarGraph::Options::DrawTargetLine))
	{
		band(targetPosition * (length - 1), 1.0f, colour(bar->get_target_line_colour(), ctx));
	}
	if (bar->get_option(isobus::OutputLinearBarGraph::Options::DrawBorder))
	{
		lv_obj_set_style_border_color(box, barColour, 0);
		lv_obj_set_style_border_width(box, std::max(1, sc(2, ctx)), 0);
	}
}

void VtRenderer::render_arched_bar(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto bar = std::static_pointer_cast<isobus::OutputArchedBarGraph>(object);
	const int w = sc(object->get_width(), ctx);
	const int h = sc(object->get_height(), ctx);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
	lv_obj_t *canvas = make_canvas(box, w, h);
	if (nullptr == canvas)
	{
		return;
	}

	const bool clockwise = bar->get_option(isobus::OutputArchedBarGraph::Options::Deflection);
	const float startAngle = bar->get_start_angle() * 2.0f;
	int sweep = ((bar->get_end_angle() - bar->get_start_angle()) * 2) % 360;
	if (sweep <= 0)
	{
		sweep += 360;
	}
	const float minAngle = clockwise ? startAngle + static_cast<float>(sweep) : startAngle;
	const float signedSweep = clockwise ? -static_cast<float>(sweep) : static_cast<float>(sweep);
	const float position = position_in_range(variable_value(bar->get_variable_reference(), bar->get_value(), ctx), bar->get_min_value(), bar->get_max_value());

	lv_layer_t layer;
	lv_canvas_init_layer(canvas, &layer);
	lv_draw_arc_dsc_t arc;
	lv_draw_arc_dsc_init(&arc);
	arc.center.x = w / 2;
	arc.center.y = h / 2;
	arc.radius = static_cast<std::uint16_t>(std::max(1, std::min(w, h) / 2 - 1));
	arc.width = std::max(1, sc(bar->get_bar_graph_width(), ctx));

	auto draw_span = [&](float from, float span, lv_color_t c) {
		const float a1 = std::min(from, from + span);
		const float a2 = std::max(from, from + span);
		if ((a2 - a1) < 0.5f)
		{
			return;
		}
		arc.color = c;
		arc.start_angle = static_cast<lv_value_precise_t>(360.0f - a2);
		arc.end_angle = static_cast<lv_value_precise_t>(360.0f - a1);
		lv_draw_arc(&layer, &arc);
	};

	const lv_color_t barColour = colour(bar->get_colour(), ctx);
	if (bar->get_option(isobus::OutputArchedBarGraph::Options::DrawBorder))
	{
		lv_draw_arc_dsc_t border = arc;
		border.width = 1;
		border.color = barColour;
		border.start_angle = 0;
		border.end_angle = 360;
		const float a1 = std::min(minAngle, minAngle + signedSweep);
		const float a2 = std::max(minAngle, minAngle + signedSweep);
		border.start_angle = static_cast<lv_value_precise_t>(360.0f - a2);
		border.end_angle = static_cast<lv_value_precise_t>(360.0f - a1);
		lv_draw_arc(&layer, &border);
	}
	draw_span(minAngle, signedSweep * position, barColour);

	if (bar->get_option(isobus::OutputArchedBarGraph::Options::DrawTargetLine))
	{
		const float target = position_in_range(variable_value(bar->get_target_value_reference(), bar->get_target_value(), ctx), bar->get_min_value(), bar->get_max_value());
		draw_span(minAngle + signedSweep * target - 1.0f, 2.0f, colour(bar->get_target_line_colour(), ctx));
	}
	lv_canvas_finish_layer(canvas, &layer);
}

// ---- Beviteli elemek és gombok ----------------------------------------------------------

void VtRenderer::render_button(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto button = std::static_pointer_cast<isobus::Button>(object);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);

	const bool latchedDown = button->get_option(isobus::Button::Options::Latchable) && button->get_option(isobus::Button::Options::CurrentButtonStateIfLatchable);
	const bool pressed = latchedDown || server.is_key_held(object->get_id());
	const bool noBorder = button->get_option(isobus::Button::Options::NoBorder);
	const bool suppressBorder = button->get_option(isobus::Button::Options::SuppressBorder);
	const int border = noBorder ? 0 : 4;

	if (!button->get_option(isobus::Button::Options::TransparentBackground))
	{
		lv_obj_set_style_bg_color(box, colour(object->get_background_color(), ctx), 0);
		lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
	}
	if (!noBorder && !suppressBorder)
	{
		lv_obj_set_style_border_color(box, colour(button->get_border_colour(), ctx), 0);
		lv_obj_set_style_border_width(box, std::max(1, sc(pressed ? 4 : 2, ctx)), 0);
		lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);
	}

	lv_obj_t *content = make_box(box, border, border, object->get_width() - 2 * border, object->get_height() - 2 * border, ctx);
	set_inner(ctx, content);
	render_children(content, *object, 0, 0, ctx);

	if (pressed)
	{
		lv_obj_t *shade = lv_obj_create(box);
		lv_obj_remove_style_all(shade);
		lv_obj_remove_flag(shade, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_size(shade, lv_pct(100), lv_pct(100));
		lv_obj_set_style_bg_color(shade, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(shade, LV_OPA_30, 0);
	}

	if (button->get_option(isobus::Button::Options::Disabled))
	{
		lv_obj_set_style_opa(box, LV_OPA_50, 0);
	}
	else if (ctx.interactive)
	{
		make_interactive(box, Role::Button, object->get_id(), ObjectType::Button);
	}
}

void VtRenderer::render_list(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx, bool input)
{
	auto list = std::static_pointer_cast<isobus::ListVTObject>(object);
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_height(), ctx);
	set_inner(ctx, box);

	const std::uint32_t index = variable_value(list->get_variable_reference(), list->get_value(), ctx);
	if (index < object->get_number_children())
	{
		auto item = ctx.workingSet->get_object_by_id(object->get_child_id(static_cast<std::uint16_t>(index)));
		if (nullptr != item)
		{
			render(box, item, 0, 0, ctx);
		}
	}

	if (input)
	{
		auto inputList = std::static_pointer_cast<isobus::InputList>(object);
		if (!inputList->get_option(isobus::InputList::Options::Enabled))
		{
			lv_obj_set_style_opa(box, LV_OPA_60, 0);
		}
		else if (ctx.interactive)
		{
			make_interactive(box, Role::Input, object->get_id(), ObjectType::InputList);
		}
	}
}

void VtRenderer::render_boolean(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	auto input = std::static_pointer_cast<isobus::InputBoolean>(object);
	// Az InputBoolean négyzet alakú: a szélesség a méret
	lv_obj_t *box = make_box(parent, x, y, object->get_width(), object->get_width(), ctx);
	lv_obj_set_style_bg_color(box, colour(object->get_background_color(), ctx), 0);
	lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);

	lv_color_t foreground = lv_color_black();
	auto fontObject = ctx.workingSet->get_object_by_id(input->get_foreground_colour_object_id());
	if ((nullptr != fontObject) && (ObjectType::FontAttributes == fontObject->get_object_type()))
	{
		foreground = colour(std::static_pointer_cast<isobus::FontAttributes>(fontObject)->get_colour(), ctx);
	}
	lv_obj_set_style_border_color(box, foreground, 0);
	lv_obj_set_style_border_width(box, 1, 0);

	if (0 != variable_value(input->get_variable_reference(), input->get_value(), ctx))
	{
		lv_obj_t *check = lv_label_create(box);
		lv_obj_remove_flag(check, LV_OBJ_FLAG_CLICKABLE);
		lv_label_set_text(check, "\xE2\x9C\x93"); // ✓
		lv_obj_set_style_text_font(check, vt_fonts::ui(std::max(8, sc(object->get_width(), ctx) - 4), true), 0);
		lv_obj_set_style_text_color(check, foreground, 0);
		lv_obj_center(check);
	}

	if (!input->get_enabled())
	{
		lv_obj_set_style_opa(box, LV_OPA_60, 0);
	}
	else if (ctx.interactive)
	{
		make_interactive(box, Role::Input, object->get_id(), ObjectType::InputBoolean);
	}
}

void VtRenderer::render_placeholder(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx)
{
	unsupportedCount++;
	const int w = (object->get_width() > 0) ? object->get_width() : 40;
	const int h = (object->get_height() > 0) ? object->get_height() : 20;
	lv_obj_t *box = make_box(parent, x, y, w, h, ctx);
	lv_obj_set_style_border_color(box, lv_color_make(0xFF, 0x00, 0xFF), 0);
	lv_obj_set_style_border_width(box, 1, 0);
	lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);

	lv_obj_t *label = lv_label_create(box);
	lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
	lv_label_set_text_fmt(label, "?%u", static_cast<unsigned>(static_cast<std::uint8_t>(object->get_object_type())));
	lv_obj_set_style_text_font(label, vt_fonts::ui(12), 0);
	lv_obj_set_style_text_color(label, lv_color_make(0xFF, 0x00, 0xFF), 0);
	lv_obj_align(label, LV_ALIGN_TOP_LEFT, 1, 0);
}

// ---- Softkey-ek ------------------------------------------------------------------------

void VtRenderer::render_soft_keys(std::uint16_t softKeyMaskId, Context &ctx)
{
	using namespace vt_layout;

	auto mask = ctx.workingSet->get_object_by_id(softKeyMaskId);
	lv_color_t maskBackground = lv_color_make(0x30, 0x30, 0x30);
	std::vector<std::shared_ptr<isobus::VTObject>> keys; // nullptr = üres hely

	if ((nullptr != mask) && (ObjectType::SoftKeyMask == mask->get_object_type()))
	{
		maskBackground = colour(mask->get_background_color(), ctx);
		for (std::uint16_t i = 0; i < mask->get_number_children(); i++)
		{
			auto child = ctx.workingSet->get_object_by_id(mask->get_child_id(i));
			if ((nullptr != child) && (ObjectType::ObjectPointer == child->get_object_type()))
			{
				const std::uint16_t target = std::static_pointer_cast<isobus::ObjectPointer>(child)->get_value();
				child = (isobus::NULL_OBJECT_ID == target) ? nullptr : ctx.workingSet->get_object_by_id(target);
			}
			keys.push_back(child);
		}
	}

	lv_obj_set_style_bg_color(softKeyArea, maskBackground, 0);
	lv_obj_set_style_bg_opa(softKeyArea, LV_OPA_COVER, 0);

	// Lapozás, ha több gomb van, mint fizikai hely
	const bool paging = keys.size() > static_cast<std::size_t>(SOFTKEY_SLOTS);
	const int perPage = paging ? (SOFTKEY_SLOTS - 1) : SOFTKEY_SLOTS;
	const int pages = paging ? static_cast<int>((keys.size() + perPage - 1) / perPage) : 1;
	if (softKeyPage >= pages)
	{
		softKeyPage = 0;
	}

	for (int slot = 0; slot < SOFTKEY_SLOTS; slot++)
	{
		// Az 1-6. gomb a külső (jobb szélső) oszlopban, felülről lefelé
		const int column = slot / SOFTKEY_ROWS;
		const int row = slot % SOFTKEY_ROWS;
		const int cellX = SOFTKEY_W - (column + 1) * SOFTKEY_CELL_W;
		const int cellY = row * SOFTKEY_CELL_H;

		lv_obj_t *cell = lv_obj_create(softKeyArea);
		lv_obj_remove_style_all(cell);
		lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_remove_flag(cell, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_pos(cell, cellX + 3, cellY + 3);
		lv_obj_set_size(cell, SOFTKEY_CELL_W - 6, SOFTKEY_CELL_H - 6);
		lv_obj_set_style_radius(cell, 6, 0);
		lv_obj_set_style_clip_corner(cell, true, 0);

		if (paging && (slot == (SOFTKEY_SLOTS - 1)))
		{
			lv_obj_set_style_bg_color(cell, lv_color_make(0x50, 0x50, 0x50), 0);
			lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
			lv_obj_t *label = lv_label_create(cell);
			lv_label_set_text_fmt(label, LV_SYMBOL_RIGHT " %d/%d", softKeyPage + 1, pages);
			lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
			lv_obj_set_style_text_color(label, lv_color_white(), 0);
			lv_obj_center(label);
			lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
			lv_obj_set_user_data(cell, reinterpret_cast<void *>(static_cast<std::uintptr_t>(pack(static_cast<std::uint8_t>(Role::PageKey), ObjectType::Key, 0))));
			lv_obj_add_event_cb(cell, on_event, LV_EVENT_ALL, this);
			continue;
		}

		const std::size_t keyIndex = static_cast<std::size_t>(softKeyPage * perPage + slot);
		std::shared_ptr<isobus::VTObject> key = (keyIndex < keys.size()) ? keys[keyIndex] : nullptr;

		if ((nullptr == key) || (ObjectType::Key != key->get_object_type()))
		{
			// Üres hely (vagy nem támogatott, pl. külső objektum mutató)
			lv_obj_set_style_bg_color(cell, maskBackground, 0);
			lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
			lv_obj_set_style_border_color(cell, lv_color_make(0x60, 0x60, 0x60), 0);
			lv_obj_set_style_border_width(cell, 1, 0);
			if (nullptr != key)
			{
				render_placeholder(cell, key, 4, 4, ctx);
			}
			continue;
		}

		const bool held = server.is_key_held(key->get_id());
		lv_obj_set_style_bg_color(cell, colour(key->get_background_color(), ctx), 0);
		lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
		lv_obj_set_style_border_color(cell, held ? lv_color_make(0xFF, 0xC0, 0x00) : lv_color_make(0x80, 0x80, 0x80), 0);
		lv_obj_set_style_border_width(cell, held ? 4 : 1, 0);

		// A gomb tartalma a jelentett méretben (92x92), a cella közepén
		lv_obj_t *content = lv_obj_create(cell);
		lv_obj_remove_style_all(content);
		lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_size(content, SOFTKEY_DESIGNATOR, SOFTKEY_DESIGNATOR);
		lv_obj_center(content);
		render_children(content, *key, 0, 0, ctx);

		if (ctx.interactive)
		{
			make_interactive(cell, Role::SoftKey, key->get_id(), ObjectType::Key);
		}
	}
}

// ---- Munkakészlet ikon -----------------------------------------------------------------

void VtRenderer::render_working_set_icon(lv_obj_t *parent, const WorkingSetPtr &workingSet, int boxSize)
{
	if ((nullptr == workingSet) || !server.is_ready(workingSet))
	{
		return;
	}
	auto object = workingSet->get_working_set_object();
	if (nullptr == object)
	{
		return;
	}
	render_designator(parent, workingSet, object->get_id(), boxSize);
}

void VtRenderer::render_designator(lv_obj_t *parent, const WorkingSetPtr &workingSet, std::uint16_t objectId, int boxSize)
{
	if ((nullptr == workingSet) || !server.is_ready(workingSet))
	{
		return;
	}
	auto object = workingSet->get_object_by_id(objectId);
	if (nullptr == object)
	{
		return;
	}

	Context ctx;
	ctx.workingSet = workingSet;
	ctx.interactive = false;
	ctx.scale = static_cast<float>(boxSize) / static_cast<float>(vt_layout::SOFTKEY_DESIGNATOR);

	lv_obj_t *box = make_box(parent, 0, 0, vt_layout::SOFTKEY_DESIGNATOR, vt_layout::SOFTKEY_DESIGNATOR, ctx);
	lv_obj_set_style_bg_color(box, colour(object->get_background_color(), ctx), 0);
	lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
	lv_obj_center(box);
	render_children(box, *object, 0, 0, ctx);
}

void VtRenderer::render_object_preview(lv_obj_t *parent, const WorkingSetPtr &workingSet, std::uint16_t objectId, float scale)
{
	if (nullptr == workingSet)
	{
		return;
	}
	Context ctx;
	ctx.workingSet = workingSet;
	ctx.interactive = false;
	ctx.scale = scale;
	render(parent, workingSet->get_object_by_id(objectId), 0, 0, ctx);
}

// ---- Érintés ----------------------------------------------------------------------------

void VtRenderer::on_event(lv_event_t *event)
{
	auto *self = static_cast<VtRenderer *>(lv_event_get_user_data(event));
	lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
	const lv_event_code_t code = lv_event_get_code(event);

	if ((LV_EVENT_PRESSED != code) && (LV_EVENT_RELEASED != code) && (LV_EVENT_PRESS_LOST != code) && (LV_EVENT_CLICKED != code))
	{
		return;
	}

	const auto packed = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(target)));
	const auto role = static_cast<Role>((packed >> 24) & 0xFF);
	const auto type = static_cast<ObjectType>((packed >> 16) & 0xFF);
	const auto objectId = static_cast<std::uint16_t>(packed & 0xFFFF);

	std::lock_guard<std::recursive_mutex> lock(self->server.mutex());

	switch (role)
	{
		case Role::SoftKey:
		case Role::Button:
		{
			const bool isSoftKey = (Role::SoftKey == role);
			if (LV_EVENT_PRESSED == code)
			{
				self->server.press_key(objectId, isSoftKey);
			}
			else if ((LV_EVENT_RELEASED == code) || (LV_EVENT_PRESS_LOST == code))
			{
				self->server.release_key(objectId, isSoftKey);
			}
		}
		break;

		case Role::Input:
		{
			if (LV_EVENT_CLICKED == code)
			{
				if (ObjectType::InputBoolean == type)
				{
					self->server.toggle_input_boolean(objectId);
				}
				else
				{
					self->server.open_input(objectId);
					if (self->onInputRequested)
					{
						self->onInputRequested(objectId, type);
					}
				}
			}
		}
		break;

		case Role::PageKey:
		{
			if (LV_EVENT_CLICKED == code)
			{
				self->next_soft_key_page();
			}
		}
		break;

		default:
			break;
	}
}
