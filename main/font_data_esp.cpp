// Beágyazott fontok elérése (a main/CMakeLists.txt EMBED_FILES sora teszi be őket)
#include "font_data.hpp"

extern "C" const std::uint8_t mono_start[] asm("_binary_DejaVuSansMono_ttf_start");
extern "C" const std::uint8_t mono_end[] asm("_binary_DejaVuSansMono_ttf_end");
extern "C" const std::uint8_t mono_bold_start[] asm("_binary_DejaVuSansMono_Bold_ttf_start");
extern "C" const std::uint8_t mono_bold_end[] asm("_binary_DejaVuSansMono_Bold_ttf_end");
extern "C" const std::uint8_t sans_start[] asm("_binary_DejaVuSans_ttf_start");
extern "C" const std::uint8_t sans_end[] asm("_binary_DejaVuSans_ttf_end");
extern "C" const std::uint8_t sans_bold_start[] asm("_binary_DejaVuSans_Bold_ttf_start");
extern "C" const std::uint8_t sans_bold_end[] asm("_binary_DejaVuSans_Bold_ttf_end");

namespace font_data
{
	Blob mono()
	{
		return { mono_start, static_cast<std::size_t>(mono_end - mono_start) };
	}
	Blob mono_bold()
	{
		return { mono_bold_start, static_cast<std::size_t>(mono_bold_end - mono_bold_start) };
	}
	Blob sans()
	{
		return { sans_start, static_cast<std::size_t>(sans_end - sans_start) };
	}
	Blob sans_bold()
	{
		return { sans_bold_start, static_cast<std::size_t>(sans_bold_end - sans_bold_start) };
	}
} // namespace font_data
