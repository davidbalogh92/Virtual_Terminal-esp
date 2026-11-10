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

	/// Hangjelzés (VT Control Audio Signal): activations db sípolás, 0 = a futó leállítása.
	/// A hangerő a gép által kért (0..100) és a terminál beállított hangerejének szorzata.
	void audio_signal(std::uint8_t activations, std::uint16_t frequencyHz, std::uint16_t onMs, std::uint16_t offMs, std::uint8_t volumePercent);

	/// A terminál hangereje (beállítások, 0..100)
	void audio_set_master_volume(std::uint8_t percent);

	/// SD-kártyás napló állapota
	struct SdCardStatus
	{
		bool mounted = false;
		std::uint32_t totalMb = 0;
		std::uint32_t freeMb = 0;
		std::string currentLog;
		bool formatting = false;
		std::string formatMessage;
	};
	SdCardStatus sd_status();

	/// Napló és CAN forgalom mentése a kártyára (azonnal érvényes)
	void sd_set_logging(bool systemLog, bool canTrace);

	/// A régi naplófájlok törlése; a törölt fájlok száma
	int sd_delete_logs();

	/// A kártya FAT32-re formázása a háttérben (minden adat törlődik)
	bool sd_format_start();
} // namespace board
