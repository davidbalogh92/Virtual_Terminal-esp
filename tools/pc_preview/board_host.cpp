// PC-s helyettesítő a board.hpp függvényekhez
#include "board.hpp"

#include <cstdlib>

namespace board
{
	bool display_start()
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
	void restart()
	{
		std::exit(0);
	}
} // namespace board
