// VT objektumfa → LVGL objektumok.
//
// Egyszerű, robusztus módszer: ha a gép bármit változtat (érték, maszk, attribútum),
// a teljes data mask és softkey terület újraépül (max. ~10x/s). 600x600-as maszkon
// néhány tucat objektummal ez az ESP32-P4-en bőven belefér.
//
// Minden függvény az LVGL taskból hívandó, a szerver mutex-ét tartva.
#pragma once

#include "lvgl.h"

#include "vt_server.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <tuple>

class VtRenderer
{
public:
	using WorkingSetPtr = EspVtServer::WorkingSetPtr;

	explicit VtRenderer(EspVtServer &server);

	void set_areas(lv_obj_t *maskArea, lv_obj_t *softKeyArea);

	/// A teljes aktív maszk + softkey sor újrarajzolása
	void rebuild();

	/// Üres állapot (nincs aktív gép)
	void clear();

	/// Egy munkakészlet "névjegyének" (Working Set objektum) kirajzolása az oldalsávba
	void render_working_set_icon(lv_obj_t *parent, const WorkingSetPtr &workingSet, int boxSize);

	/// Egy objektum (pl. lista elem) kirajzolása érintés nélkül, a megadott szülőbe (0,0-tól)
	void render_object_preview(lv_obj_t *parent, const WorkingSetPtr &workingSet, std::uint16_t objectId, float scale);

	/// Ha a felhasználó beviteli mezőt érint (szám, lista, szöveg), ez hívódik
	std::function<void(std::uint16_t objectId, isobus::VirtualTerminalObjectType type)> onInputRequested;

	/// Hány objektumot nem tudott kirajzolni (helykitöltő) az utolsó újraépítésnél
	std::uint32_t unsupported_count() const
	{
		return unsupportedCount;
	}

	/// Ha a softkey-ek nem férnek el, a lapozó gomb ezt hívja
	void next_soft_key_page();

private:
	struct Context
	{
		WorkingSetPtr workingSet;
		float scale = 1.0f;
		int depth = 0;
		bool interactive = true; ///< Az ikon rajzolásnál nincs érintés
	};

	/// Képpuffer, amit a kép objektumok és a gyorsítótár közösen birtokolnak
	struct ImageBuffer
	{
		lv_draw_buf_t *buffer = nullptr;
		std::size_t bytes = 0;
		~ImageBuffer();
	};
	using ImageKey = std::tuple<const isobus::VTObject *, int, int>;

	enum class Role : std::uint8_t
	{
		None = 0,
		SoftKey = 1,
		Button = 2,
		Input = 3,
		PageKey = 4
	};

	int sc(int value, const Context &ctx) const;
	lv_color_t colour(std::uint8_t index, const Context &ctx) const;
	lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int w, int h, const Context &ctx);
	void make_interactive(lv_obj_t *object, Role role, std::uint16_t objectId, isobus::VirtualTerminalObjectType type);

	void render(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_children(lv_obj_t *parent, const isobus::VTObject &object, int offsetX, int offsetY, Context &ctx);
	void render_text(lv_obj_t *box, const std::string &utf8, std::uint16_t fontAttributesId, std::uint8_t hJust, std::uint8_t vJust, bool wrap, bool transparent, std::uint8_t backgroundColour, const Context &ctx);
	std::string number_text(const isobus::VTObject &object, std::uint32_t rawValue, std::uint16_t fontAttributesId, const Context &ctx) const;
	std::uint32_t variable_value(std::uint16_t variableId, std::uint32_t fallback, const Context &ctx) const;
	std::uint8_t font_type(std::uint16_t fontAttributesId, const Context &ctx) const;

	void render_rectangle(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_ellipse(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_line(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_polygon(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_picture(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_meter(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_linear_bar(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_arched_bar(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_button(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_list(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx, bool input);
	void render_boolean(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_placeholder(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_soft_keys(std::uint16_t softKeyMaskId, Context &ctx);

	lv_obj_t *make_canvas(lv_obj_t *box, int w, int h);
	void apply_line_attributes(lv_obj_t *box, std::uint16_t lineAttributesId, const Context &ctx, int &lineWidth, lv_color_t &lineColour) const;
	std::shared_ptr<ImageBuffer> picture_buffer(const std::shared_ptr<isobus::VTObject> &object, int outW, int outH, const Context &ctx);

	static void on_event(lv_event_t *event);
	static void on_image_deleted(lv_event_t *event);
	static void on_canvas_deleted(lv_event_t *event);

	EspVtServer &server;
	lv_obj_t *maskArea = nullptr;
	lv_obj_t *softKeyArea = nullptr;
	std::map<ImageKey, std::shared_ptr<ImageBuffer>> imageCache;
	std::size_t imageCacheBytes = 0;
	std::uint32_t unsupportedCount = 0;
	std::uint16_t lastSoftKeyMask = isobus::NULL_OBJECT_ID;
	WorkingSetPtr lastWorkingSet;
	int softKeyPage = 0;
};
