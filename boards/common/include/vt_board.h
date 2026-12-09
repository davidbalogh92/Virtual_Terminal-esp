/* A lapfüggő hardver (kijelző, érintés, háttérvilágítás, hangkodek, CAN lábak) közös felülete.
 * Minden lap a saját boards/<lap>/vt_board komponensében valósítja meg; a build a VT_BOARD
 * CMake változóval választ (CMakeLists.txt). A main ezen keresztül éri el a lapot. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_codec_dev.h"

#ifdef __cplusplus
extern "C" {
#endif

/// A lap rövid neve (pl. "Waveshare 7B", "Guition JC8012")
const char *vt_board_name(void);

/// Kijelző + érintés + LVGL indítása (az LVGL task is). true, ha sikerült.
/// portrait: álló elrendezés (csak ahol vt_board_rotation_supported()), egyébként fekvő.
bool vt_board_display_start(bool portrait);

/// Háttérvilágítás 5..100 %
void vt_board_set_brightness(int percent);

/// LVGL zár más taskból érkező LVGL hívásokhoz
bool vt_board_lock(int timeout_ms);
void vt_board_unlock(void);

/// A hangszóró kodek (16 bit, sztereó); NULL, ha nincs
esp_codec_dev_handle_t vt_board_speaker_init(void);

/// A CAN adó-vevő lábai
int vt_board_can_tx_gpio(void);
int vt_board_can_rx_gpio(void);

/// A kijelző 180°-os elforgatása (a lap fejjel lefelé is beépíthető). false, ha a lap nem támogatja.
bool vt_board_rotation_supported(void);
bool vt_board_display_flipped(void);
/// Azonnal érvényes és megmarad (NVS); LVGL zár alatt hívandó
void vt_board_set_display_flipped(bool flipped);

/// Panel változat (Guition JC8012: 1 = eredeti, 2 = 2026-os "New Panel"); 0, ha nincs választás.
/// A beállítás újraindítás után érvényes.
int vt_board_panel_variant(void);
void vt_board_set_panel_variant(int variant);

/// Érintés javítás bitek (1 = X tükrözés, 2 = Y tükrözés a panel natív irányában); azonnal érvényes
int vt_board_touch_flags(void);
void vt_board_set_touch_flags(int flags);

#ifdef __cplusplus
}
#endif
