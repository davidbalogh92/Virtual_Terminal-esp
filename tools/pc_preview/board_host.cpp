// PC-s helyettesítő a board.hpp függvényekhez
#include "board.hpp"

#include <cstdlib>

namespace board
{
	bool display_start(bool)
	{
		return true;
	}
	void set_brightness(std::uint8_t)
	{
	}
	bool lvgl_lock(int)
	{
		return true;
	}
	void lvgl_unlock()
	{
	}
	std::uint32_t free_internal_ram()
	{
		return 512u * 1024u;
	}
	std::uint32_t free_psram()
	{
		return 30u * 1024u * 1024u;
	}

	std::string memory_diag()
	{
		return {};
	}
	std::string chip_description()
	{
		return "PC előnézet";
	}
	std::string firmware_version()
	{
		return "preview";
	}
	std::string board_name()
	{
#ifdef VT_BOARD_JC8012
		return "Guition JC8012 (PC)";
#else
		return "Waveshare 7B (PC)";
#endif
	}
	static bool flipped = false;
	bool display_rotation_supported()
	{
#ifdef VT_BOARD_JC8012
		return true;
#else
		return false;
#endif
	}
	bool display_flipped()
	{
		return flipped;
	}
	void set_display_flipped(bool value)
	{
		flipped = value;
	}
	void restart()
	{
		std::exit(0);
	}

	void audio_signal(std::uint8_t, std::uint16_t, std::uint16_t, std::uint16_t, std::uint8_t)
	{
	}

	void audio_set_master_volume(std::uint8_t)
	{
	}

	SdCardStatus sd_status()
	{
		return {};
	}

	void sd_set_logging(bool, bool)
	{
	}

	int sd_delete_logs()
	{
		return 0;
	}

	bool sd_format_start()
	{
		return false;
	}
} // namespace board
