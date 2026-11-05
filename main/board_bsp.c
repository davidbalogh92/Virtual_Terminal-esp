/* A Waveshare BSP hívásai C-ben (a BSP konfigurációs makrói C designated initializert használnak) */
#include <stdbool.h>
#include <stdint.h>

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"

static const char *TAG = "board";

bool board_bsp_display_start(void)
{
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
	cfg.lv_adapter_cfg.task_stack_size = 48 * 1024;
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

void board_bsp_set_brightness(int percent)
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

bool board_bsp_lock(int timeout_ms)
{
	return bsp_display_lock(timeout_ms);
}

void board_bsp_unlock(void)
{
	bsp_display_unlock();
}
