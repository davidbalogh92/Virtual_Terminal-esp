/* Silead GSL3680 érintésvezérlő (Guition JC8012P4A1C, I2C 0x40) – egyszerű, lekérdezéses meghajtó.
 * A vezérlő minden bekapcsoláskor I2C-n kapja meg a firmware-ét (gsl3680_fw.h).
 * Az inicializálás és a koordináta átszámítás a github.com/chickymonkey/guition-10.1-inch-esp32-p4
 * gsl3680 komponensét követi (MIT), ami a gyártó guition-jc/esp_lcd_touch_gsl3680 portja. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Indítás: reset, firmware betöltés, ellenőrzés (néhány száz ms). true, ha működik.
bool gsl3680_init(i2c_master_bus_handle_t bus, int resetGpio, int intGpio, uint16_t panelWidth, uint16_t panelHeight);

/// Az első érintési pont a panel natív (álló) koordinátáiban. true, ha van érintés.
/// I2C hibánál az előző állapotot adja vissza (egy hibás olvasás nem engedi fel az ujjat).
bool gsl3680_read(uint16_t *x, uint16_t *y);

#ifdef __cplusplus
}
#endif
