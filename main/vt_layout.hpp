// A képernyő felosztása (1024 x 600, fekvő)
//
//  +--------+----------------------------+-------------+
//  | oldal- |                            | softkey     |
//  | sáv    |   Data Mask  600 x 600     | 2 oszlop    |
//  | 112 px |                            | x 6 sor     |
//  +--------+----------------------------+-------------+
#pragma once

namespace vt_layout
{
	constexpr int SCREEN_W = 1024;
	constexpr int SCREEN_H = 600;

	constexpr int SIDEBAR_W = 112;

	constexpr int MASK_X = SIDEBAR_W;
	constexpr int MASK_SIZE = 600; ///< A VT ezt jelenti a gépeknek data mask méretnek

	constexpr int SOFTKEY_X = MASK_X + MASK_SIZE;
	constexpr int SOFTKEY_W = SCREEN_W - SOFTKEY_X;
	constexpr int SOFTKEY_COLUMNS = 2;
	constexpr int SOFTKEY_ROWS = 6;
	constexpr int SOFTKEY_SLOTS = SOFTKEY_COLUMNS * SOFTKEY_ROWS; ///< Fizikai softkey-ek száma
	constexpr int SOFTKEY_CELL_W = SOFTKEY_W / SOFTKEY_COLUMNS;
	constexpr int SOFTKEY_CELL_H = SCREEN_H / SOFTKEY_ROWS;

	/// A jelentett softkey méret (négyzet, hogy az ikonok ne torzuljanak).
	/// A cella ennél nagyobb; a gomb háttere kitölti a cellát, a tartalom középen van.
	constexpr int SOFTKEY_DESIGNATOR = 92;
} // namespace vt_layout
