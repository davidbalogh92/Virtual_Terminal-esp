// A képernyő felosztása (fekvő): Waveshare 7B 1024 x 600, Guition JC8012 (VT_BOARD_JC8012) 1280 x 800
//
//  +--------+----------------------------+-------------+
//  | oldal- |                            | softkey     |
//  | sáv    |   Data Mask  600 x 600     | 2 oszlop    |
//  | 112 px |   (JC8012: 800 x 800)      | x 6 sor     |
//  +--------+----------------------------+-------------+
#pragma once

#include "board.hpp"

namespace vt_layout
{
	constexpr int SCREEN_W = board::SCREEN_WIDTH;
	constexpr int SCREEN_H = board::SCREEN_HEIGHT;

#ifdef VT_BOARD_JC8012
	constexpr int SIDEBAR_W = 128;
#else
	constexpr int SIDEBAR_W = 112;
#endif

	constexpr int MASK_X = SIDEBAR_W;
	constexpr int MASK_SIZE = SCREEN_H; ///< A VT ezt jelenti a gépeknek data mask méretnek (négyzet, teljes magasság)

	constexpr int SOFTKEY_X = MASK_X + MASK_SIZE;
	constexpr int SOFTKEY_W = SCREEN_W - SOFTKEY_X;
	constexpr int SOFTKEY_COLUMNS = 2;
	constexpr int SOFTKEY_ROWS = 6;
	constexpr int SOFTKEY_SLOTS = SOFTKEY_COLUMNS * SOFTKEY_ROWS; ///< Fizikai softkey-ek száma
	constexpr int SOFTKEY_CELL_W = SOFTKEY_W / SOFTKEY_COLUMNS;
	constexpr int SOFTKEY_CELL_H = SCREEN_H / SOFTKEY_ROWS;

	/// A jelentett softkey méret (négyzet, hogy az ikonok ne torzuljanak).
	/// A cella ennél nagyobb; a gomb háttere kitölti a cellát, a tartalom középen van.
#ifdef VT_BOARD_JC8012
	constexpr int SOFTKEY_DESIGNATOR = 120;
#else
	constexpr int SOFTKEY_DESIGNATOR = 92;
#endif
} // namespace vt_layout
