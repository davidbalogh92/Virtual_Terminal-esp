// board.hpp megvalósítás ESP-n (a lapfüggő részek a boards/<lap>/vt_board komponensben)
#include "board.hpp"

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "audio_esp.h"
#include "sdlog_esp.h"
#include "heap_diag_esp.h"
#include "esp_system.h"

#include <cstdio>

#include "vt_board.h"

namespace board
{
	bool display_start(bool portrait)
	{
		return vt_board_display_start(portrait);
	}

	void set_brightness(std::uint8_t percent)
	{
		vt_board_set_brightness(percent);
	}

	bool lvgl_lock(int timeoutMs)
	{
		return vt_board_lock(timeoutMs);
	}

	void lvgl_unlock()
	{
		vt_board_unlock();
	}

	std::uint32_t free_internal_ram()
	{
		return static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
	}

	std::uint32_t free_psram()
	{
		return static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
	}

	std::string memory_diag()
	{
		char buffer[256];
		heap_diag_format(buffer, sizeof(buffer));
		char largest[48];
		snprintf(largest, sizeof(largest), "; legnagyobb belső blokk: %u B",
		         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
		return std::string(buffer) + largest;
	}

	std::string chip_description()
	{
		esp_chip_info_t info;
		esp_chip_info(&info);
		char buffer[48];
		std::snprintf(buffer, sizeof(buffer), "ESP32-P4 rev%d.%d, %d mag", info.revision / 100, info.revision % 100, info.cores);
		return buffer;
	}

	std::string board_name()
	{
		return vt_board_name();
	}

	bool display_rotation_supported()
	{
		return vt_board_rotation_supported();
	}

	bool display_flipped()
	{
		return vt_board_display_flipped();
	}

	void set_display_flipped(bool flipped)
	{
		vt_board_set_display_flipped(flipped);
	}

	std::string firmware_version()
	{
		return esp_app_get_description()->version;
	}

	void restart()
	{
		esp_restart();
	}

	void audio_signal(std::uint8_t activations, std::uint16_t frequencyHz, std::uint16_t onMs, std::uint16_t offMs, std::uint8_t volumePercent)
	{
		::audio_signal(activations, frequencyHz, onMs, offMs, volumePercent);
	}

	void audio_set_master_volume(std::uint8_t percent)
	{
		::audio_set_master_volume(percent);
	}

	SdCardStatus sd_status()
	{
		sdlog_status_t raw;
		sdlog_get_status(&raw);
		SdCardStatus status;
		status.mounted = raw.mounted;
		status.totalMb = static_cast<std::uint32_t>(raw.totalBytes >> 20);
		status.freeMb = static_cast<std::uint32_t>(raw.freeBytes >> 20);
		status.currentLog = raw.currentLog;
		status.formatting = raw.formatting;
		status.formatMessage = raw.formatMessage;
		return status;
	}

	void sd_set_logging(bool systemLog, bool canTrace)
	{
		sdlog_set_enabled(systemLog, canTrace);
	}

	int sd_delete_logs()
	{
		return sdlog_delete_all();
	}

	bool sd_format_start()
	{
		return sdlog_format_start();
	}
} // namespace board
