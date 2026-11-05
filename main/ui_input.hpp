// Beviteli párbeszédablakok: szám (billentyűzet), lista (választó), szöveg (billentyűzet).
// LVGL taskból hívandó.
#pragma once

#include "lvgl.h"

#include "vt_renderer.hpp"
#include "vt_server.hpp"

#include <cstdint>

class UiInput
{
public:
	UiInput(EspVtServer &server, VtRenderer &renderer);

	/// A szerver mutex-ét tartva hívandó (a renderer érintés eseményéből jön)
	void open(std::uint16_t objectId, isobus::VirtualTerminalObjectType type);

	/// Ciklikus ellenőrzés: ha a gép lezárta a mezőt (ESC), a párbeszédablak bezárul
	void tick();

	bool is_open() const
	{
		return nullptr != modal;
	}

private:
	void open_number();
	void open_list();
	void open_string();
	lv_obj_t *create_modal(const char *title, int width, int height);
	void close();
	void confirm_number();
	void confirm_string();

	static void on_keyboard(lv_event_t *event);
	static void on_list_item(lv_event_t *event);
	static void on_cancel(lv_event_t *event);

	EspVtServer &server;
	VtRenderer &renderer;
	lv_obj_t *modal = nullptr;
	lv_obj_t *textArea = nullptr;
	lv_obj_t *errorLabel = nullptr;
	std::uint16_t objectId = isobus::NULL_OBJECT_ID;
	isobus::VirtualTerminalObjectType objectType = isobus::VirtualTerminalObjectType::InputNumber;
	EspVtServer::WorkingSetPtr workingSet;

	// Szám bevitelhez
	double minDisplayed = 0.0;
	double maxDisplayed = 0.0;
	std::int32_t offset = 0;
	float scale = 1.0f;
	std::uint32_t minRaw = 0;
	std::uint32_t maxRaw = 0;
	std::uint8_t decimals = 0;

	// Szöveg bevitelhez
	std::uint8_t fontType = 0;
};
