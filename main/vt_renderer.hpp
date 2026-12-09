// VT objektumfa → LVGL objektumok.
//
// Részleges (inkrementális) frissítés: az újraépítés bejárja az aktív maszk objektumfáját, és
// minden kirajzolt VT objektumhoz egy aláírást (hash) számol a megjelenést befolyásoló
// adataiból (érték, szöveg, színek, attribútumok). Ahol az aláírás nem változott, a meglévő
// LVGL objektum marad (nem kell újra létrehozni és újrarajzolni), csak a megváltozottak
// épülnek újra. Konténereknél (Container, Button, lista) a doboz megmarad, és a gyerekeken
// folytatódik az összevetés. Maszkváltáskor és biztonsági okból időnként teljes újraépítés van.
//
// Minden függvény az LVGL taskból hívandó, a szerver mutex-ét tartva.
#pragma once

#include "lvgl.h"

#include "vt_server.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

class VtRenderer
{
public:
	using WorkingSetPtr = EspVtServer::WorkingSetPtr;

	explicit VtRenderer(EspVtServer &server);

	void set_areas(lv_obj_t *maskArea, lv_obj_t *softKeyArea);

	/// Melyik gépet rajzolja (álló, két gépes mód); alapból az aktívat.
	/// Érintést csak az aktív gép kap (a nem aktív panelt a UiShell takarja le).
	void set_source(std::function<WorkingSetPtr()> source)
	{
		workingSetSource = std::move(source);
	}

	/// A teljes aktív maszk + softkey sor újrarajzolása
	void rebuild();

	/// Üres állapot (nincs aktív gép)
	void clear();

	/// Egy munkakészlet "névjegyének" (Working Set objektum) kirajzolása az oldalsávba
	void render_working_set_icon(lv_obj_t *parent, const WorkingSetPtr &workingSet, int boxSize);

	/// Softkey méretű jelölő (pl. AUX funkció / bemenet ikonja) kicsinyítve, boxSize x boxSize méretben
	void render_designator(lv_obj_t *parent, const WorkingSetPtr &workingSet, std::uint16_t objectId, int boxSize);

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
	/// Egy kirajzolt VT objektum megtartott LVGL objektumai (részleges frissítéshez)
	struct RetainedNode
	{
		std::uint64_t signature = 0;
		std::vector<lv_obj_t *> objects; ///< A szülőben létrehozott felső szintű LVGL objektumok
		lv_obj_t *inner = nullptr; ///< Konténernél: ide kerülnek a gyerekek
		std::map<std::uint64_t, RetainedNode> kids;
		std::uint16_t placeholders = 0;
		bool valid = false;
		bool used = false;
	};

	struct Context
	{
		WorkingSetPtr workingSet;
		float scale = 1.0f;
		int depth = 0;
		bool interactive = true; ///< Az ikon rajzolásnál nincs érintés
		RetainedNode *node = nullptr; ///< nullptr: nincs megtartás (ikon, előnézet)
		int *runIndex = nullptr; ///< A következő gyerek helye (z-sorrend) a node->inner-ben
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
	void render_object(lv_obj_t *parent, const std::shared_ptr<isobus::VTObject> &object, int x, int y, Context &ctx);
	void render_kids_retained(RetainedNode &node, const std::shared_ptr<isobus::VTObject> &object, Context &ctx);
	void set_inner(Context &ctx, lv_obj_t *inner) const;
	void place(lv_obj_t *object, Context &ctx) const;
	static void sweep(RetainedNode &node);
	static void delete_objects(RetainedNode &node);
	static bool is_container_type(isobus::VirtualTerminalObjectType type);
	std::uint64_t node_signature(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx) const;
	std::uint64_t subtree_signature(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx, int depth) const;
	std::uint64_t font_signature(std::uint16_t fontAttributesId, const Context &ctx) const;
	std::uint64_t line_signature(std::uint16_t lineAttributesId, const Context &ctx) const;
	std::uint64_t fill_signature(std::uint16_t fillAttributesId, const Context &ctx) const;
	std::string string_text(const std::shared_ptr<isobus::VTObject> &object, const Context &ctx) const;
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
	std::function<WorkingSetPtr()> workingSetSource;
	lv_obj_t *maskArea = nullptr;
	lv_obj_t *softKeyArea = nullptr;
	std::map<ImageKey, std::shared_ptr<ImageBuffer>> imageCache;
	std::size_t imageCacheBytes = 0;
	std::uint32_t unsupportedCount = 0;
	std::uint16_t lastSoftKeyMask = isobus::NULL_OBJECT_ID;
	WorkingSetPtr lastWorkingSet;
	int softKeyPage = 0;

	// Részleges frissítés állapota
	RetainedNode maskRoot;
	std::uint16_t lastMaskId = isobus::NULL_OBJECT_ID;
	std::uint8_t lastMaskBackground = 0;
	std::uint64_t lastSoftKeySignature = 0;
	bool softKeysValid = false;
	std::uint32_t softKeyPlaceholders = 0;
	std::uint32_t lastFullRebuildMs = 0;
	std::uint32_t createdCount = 0; ///< Az utolsó frissítésben létrehozott VT objektumok (napló)

public:
	/// Az utolsó frissítésben újonnan kirajzolt VT objektumok száma (napló)
	std::uint32_t last_created_count() const
	{
		return createdCount;
	}
};
