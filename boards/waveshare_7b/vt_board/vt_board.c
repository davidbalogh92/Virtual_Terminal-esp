/* Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (1024x600, GT911): a Waveshare BSP hívásai C-ben
 * (a BSP konfigurációs makrói C designated initializert használnak). */
#include <stdbool.h>
#include <stdint.h>

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "vt_board.h"

static const char *TAG = "board";

const char *vt_board_name(void)
{
	return "Waveshare 7B";
}

bool vt_board_display_start(bool portrait)
{
	(void)portrait; /* csak fekvő */
	bsp_display_cfg_t cfg = {
		.lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
		.rotation = ESP_LV_ADAPTER_ROTATE_0,
		.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
		.touch_flags = {
		  .swap_xy = 0,
		  .mirror_x = 1,
		  .mirror_y = 1,
		},
	};
	/* Az alapértelmezett 8 KB LVGL verem kevés (sok szöveg, TTF fontok, beállítások oldal):
	 * a túlcsordulás a szomszédos memóriát (pl. a VT szerver zárját) írta felül → összeomlás */
	cfg.lv_adapter_cfg.task_stack_size = 32 * 1024;
	cfg.lv_adapter_cfg.task_core_id = 0; /* az ISOBUS task az 1-es magon fut */
	lv_display_t *display = bsp_display_start_with_config(&cfg);
	if (display == NULL)
	{
		ESP_LOGE(TAG, "A kijelző nem indult el");
		return false;
	}
	bsp_display_backlight_on();
	return true;
}

void vt_board_set_brightness(int percent)
{
	if (percent < 5)
	{
		percent = 5; /* teljesen sötét kijelzőt ne lehessen beállítani */
	}
	if (percent > 100)
	{
		percent = 100;
	}
	bsp_display_brightness_set(percent);
}

bool vt_board_lock(int timeout_ms)
{
	return bsp_display_lock(timeout_ms);
}

void vt_board_unlock(void)
{
	bsp_display_unlock();
}

esp_codec_dev_handle_t vt_board_speaker_init(void)
{
	return bsp_audio_codec_speaker_init();
}

int vt_board_can_tx_gpio(void)
{
	return 22; /* TJA1051 a lapon */
}

int vt_board_can_rx_gpio(void)
{
	return 21;
}

bool vt_board_rotation_supported(void)
{
	return false;
}

bool vt_board_display_flipped(void)
{
	return false;
}

void vt_board_set_display_flipped(bool flipped)
{
	(void)flipped;
}

int vt_board_panel_variant(void)
{
	return 0;
}

void vt_board_set_panel_variant(int variant)
{
	(void)variant;
}

int vt_board_touch_flags(void)
{
	return 0;
}

void vt_board_set_touch_flags(int flags)
{
	(void)flags;
}
