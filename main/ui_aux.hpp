// Joystick (AUX-N) hozzárendelés képernyő: a gépek AUX funkciói és a hozzájuk rendelt joystick gombok.
// Egy funkció érintésére megnyílik a választó: a joystick gombjának megnyomásával (tanuló mód) vagy a
// listából lehet bemenetet választani. LVGL taskból hívandó (a szerver hívásokat a mutex alatt végzi).
#pragma once

#include "lvgl.h"

#include "vt_renderer.hpp"
#include "vt_server.hpp"

#include <cstdint>
#include <utility>
#include <vector>

class UiAux
{
public:
	UiAux(EspVtServer &server, VtRenderer &renderer);

	/// A képernyő megnyitása a megadott szülőben (a beállítások területén)
	void open(lv_obj_t *parent, int x, int y, int width, int height);
	void close();
	bool is_open() const
	{
		return nullptr != overlay;
	}

	/// Ciklikus frissítés (az állapotok változnak, tanuló mód)
	void tick();

private:
	struct PickerInput
	{
		EspVtServer::WorkingSetPtr unit;
		std::uint16_t inputId = 0;
		std::uint8_t type = 0;
	};

	enum class Action : std::uint8_t
	{
		None,
		Close,
		SelectImplement,
		OpenPicker,
		PickInput,
		Remove,
		Preferred,
		Cancel
	};

	void run_pending_action();
	void rebuild();
	std::uint64_t state_signature() const;
	void open_picker(std::size_t functionIndex);
	void close_picker();
	void picker_message(const char *message, bool error);
	void assign(const EspVtServer::WorkingSetPtr &unit, std::uint16_t inputId);

	static void on_close(lv_event_t *event);
	static void on_implement(lv_event_t *event);
	static void on_function(lv_event_t *event);
	static void on_pick_input(lv_event_t *event);
	static void on_pick_remove(lv_event_t *event);
	static void on_pick_preferred(lv_event_t *event);
	static void on_pick_cancel(lv_event_t *event);

	EspVtServer &server;
	VtRenderer &renderer;

	lv_obj_t *overlay = nullptr;
	lv_obj_t *implementRow = nullptr;
	lv_obj_t *list = nullptr;
	lv_obj_t *hint = nullptr;
	lv_obj_t *picker = nullptr;
	lv_obj_t *pickerMessage = nullptr;

	std::vector<EspVtServer::WorkingSetPtr> implements;
	EspVtServer::WorkingSetPtr implement;
	std::vector<EspVtServer::AuxFunctionView> functions;
	std::vector<PickerInput> pickerInputs;
	std::uint16_t pickerFunctionId = 0;
	std::uint8_t pickerFunctionType = 0;
	std::uint64_t lastSignature = 0;
	std::uint32_t lastRefreshMs = 0;
	Action pendingAction = Action::None;
	std::size_t pendingIndex = 0;
};
