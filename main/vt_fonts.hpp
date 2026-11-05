// Betűkészlet kezelő: futásidőben, tetszőleges méretben rajzolt TTF fontok (LVGL Tiny TTF).
// Csak az LVGL taskból hívható.
#pragma once

#include "lvgl.h"

#include <cstdint>

namespace vt_fonts
{
	enum class Face : std::uint8_t
	{
		Mono,
		MonoBold,
		Sans,
		SansBold
	};

	/// Font adott "em" méretben (pixel). A méretek gyorsítótárban maradnak.
	const lv_font_t *get(Face face, int emPixels);

	/// VT karaktercellához illő font. letterSpacing: ennyi plusz pixel kell karakterenként,
	/// hogy a fix szélességű font pontosan kitöltse a cella szélességét.
	const lv_font_t *for_cell(int cellWidth, int cellHeight, bool bold, bool proportional, int &letterSpacing);

	/// A terminál saját felületének fontja (arányos)
	const lv_font_t *ui(int emPixels, bool bold = false);
} // namespace vt_fonts
