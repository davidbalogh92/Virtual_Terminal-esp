// A lap-specifikus dolgok (kijelző, háttérvilágítás, LVGL zár) vékony absztrakciója.
// ESP-n a Waveshare BSP valósítja meg (board_esp.cpp).
#pragma once

#include <cstdint>
#include <string>

namespace board
{
	constexpr int SCREEN_WIDTH = 1024;
	constexpr int SCREEN_HEIGHT = 600;

	/// Kijelző + érintő + LVGL indítása. true ha sikerült.
	bool display_start();

	/// Háttérvilágítás 0..100 %
	void set_brightness(std::uint8_t percent);

	/// LVGL zár más taskból történő LVGL hívásokhoz (LVGL timer callbackben NEM kell)
	bool lvgl_lock(int timeoutMs);
	void lvgl_unlock();

	std::uint32_t free_internal_ram();
	std::uint32_t free_psram();

	/// Diagnosztikai memória összefoglaló (mutexek, belső RAM foglalások) – PC-n üres
	std::string memory_diag();

	/// Pl. "ESP32-P4 rev3.1"
	std::string chip_description();

	/// Firmware verzió (PROJECT_VER)
	std::string firmware_version();

	void restart();
} // namespace board
