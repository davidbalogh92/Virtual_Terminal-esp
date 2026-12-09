// A képernyő felosztása. Indításkor egyszer be KELL állítani (configure), utána nem változik.
//
// Fekvő (Waveshare 7B 1024 x 600, Guition JC8012 1280 x 800), egy gép:
//  +--------+----------------------------+-------------+
//  | oldal- |                            | softkey     |
//  | sáv    |   Data Mask  600 x 600     | 2 oszlop    |
//  |        |   (JC8012: 800 x 800)      | x 6 sor     |
//  +--------+----------------------------+-------------+
//
// Álló (csak Guition JC8012, 800 x 1280), két gép egymás alatt:
//  +--------------------------+--------+
//  |  1. gép  Data Mask 600   | softkey|  600 px
//  +--------------------------+--------+
//  |  2. gép  Data Mask 600   | softkey|  600 px
//  +--------------------------+--------+
//  |  alsó sáv: beállítások, gépek, fényerő   |  80 px
//  +-----------------------------------+
#pragma once

#include "board.hpp"

namespace vt_layout
{
	inline bool PORTRAIT = false; ///< Álló, két gépes elrendezés
	inline int PANES = 1; ///< Egyszerre látható gépek száma

	inline int SCREEN_W = board::SCREEN_WIDTH;
	inline int SCREEN_H = board::SCREEN_HEIGHT;

#ifdef VT_BOARD_JC8012
	inline int SIDEBAR_W = 128;
#else
	inline int SIDEBAR_W = 112;
#endif
	inline int BAR_H = 0; ///< Álló módban az alsó sáv magassága (fekvőben 0)

	/// A rendszer felület (beállítások, AUX, állapot) területe
	inline int CONTENT_X = 0;
	inline int CONTENT_Y = 0;
	inline int CONTENT_W = 0;
	inline int CONTENT_H = 0;

	/// Egy gép (maszk + softkey sor) területe a CONTENT-en belül
	inline int PANE_W = 0;
	inline int PANE_H = 0;

	inline int MASK_X = 0;
	inline int MASK_SIZE = 0; ///< A VT ezt jelenti a gépeknek data mask méretnek (négyzet)

	inline int SOFTKEY_X = 0;
	inline int SOFTKEY_W = 0;
	inline int SOFTKEY_COLUMNS = 2;
	inline int SOFTKEY_ROWS = 6;
	inline int SOFTKEY_SLOTS = 12; ///< Fizikai softkey-ek száma
	inline int SOFTKEY_CELL_W = 0;
	inline int SOFTKEY_CELL_H = 0;

	/// A jelentett softkey méret (négyzet, hogy az ikonok ne torzuljanak).
	/// A cella ennél nagyobb; a gomb háttere kitölti a cellát, a tartalom középen van.
#ifdef VT_BOARD_JC8012
	inline int SOFTKEY_DESIGNATOR = 120;
#else
	inline int SOFTKEY_DESIGNATOR = 92;
#endif

	/// Az elrendezés beállítása (indításkor, a kijelző és a VT szerver előtt).
	/// portrait csak ott érvényes, ahol a lap támogatja (board::display_rotation_supported()).
	inline void configure(bool portrait)
	{
		PORTRAIT = portrait;
		if (!portrait)
		{
			PANES = 1;
			SCREEN_W = board::SCREEN_WIDTH;
			SCREEN_H = board::SCREEN_HEIGHT;
#ifdef VT_BOARD_JC8012
			SIDEBAR_W = 128;
			SOFTKEY_DESIGNATOR = 120;
#else
			SIDEBAR_W = 112;
			SOFTKEY_DESIGNATOR = 92;
#endif
			BAR_H = 0;
			CONTENT_X = SIDEBAR_W;
			CONTENT_Y = 0;
			CONTENT_W = SCREEN_W - SIDEBAR_W;
			CONTENT_H = SCREEN_H;
			PANE_W = CONTENT_W;
			PANE_H = SCREEN_H;
			MASK_X = SIDEBAR_W;
			MASK_SIZE = SCREEN_H;
		}
		else
		{
			PANES = 2;
			SCREEN_W = board::SCREEN_HEIGHT; // 800
			SCREEN_H = board::SCREEN_WIDTH; // 1280
			SIDEBAR_W = 0;
			BAR_H = 80;
			CONTENT_X = 0;
			CONTENT_Y = 0;
			CONTENT_W = SCREEN_W;
			CONTENT_H = SCREEN_H - BAR_H;
			PANE_W = SCREEN_W;
			PANE_H = CONTENT_H / 2; // 600
			MASK_X = 0;
			MASK_SIZE = PANE_H;
			SOFTKEY_DESIGNATOR = 92;
		}
		SOFTKEY_X = MASK_X + MASK_SIZE;
		SOFTKEY_W = SCREEN_W - SOFTKEY_X;
		SOFTKEY_SLOTS = SOFTKEY_COLUMNS * SOFTKEY_ROWS;
		SOFTKEY_CELL_W = SOFTKEY_W / SOFTKEY_COLUMNS;
		SOFTKEY_CELL_H = PANE_H / SOFTKEY_ROWS;
	}
} // namespace vt_layout
