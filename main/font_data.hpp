// A firmware-be ágyazott TTF betűkészletek (DejaVu, szabad licenc: fonts/LICENSE-DejaVu.txt).
// Teljes Latin-1/Latin-2 (ő, ű) készlet, ezért a magyar szövegek is helyesen jelennek meg.
#pragma once

#include <cstddef>
#include <cstdint>

namespace font_data
{
	struct Blob
	{
		const std::uint8_t *data = nullptr;
		std::size_t size = 0;
	};

	Blob mono(); ///< DejaVu Sans Mono – a VT szövegekhez (fix szélességű, mint a VT fontok)
	Blob mono_bold();
	Blob sans(); ///< DejaVu Sans – arányos VT fonthoz és a terminál saját felületéhez
	Blob sans_bold();
} // namespace font_data
