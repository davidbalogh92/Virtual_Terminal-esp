/* Guition JC8012P4A1 (10,1", JD9365 800x1280 MIPI-DSI panel, GSL3680 érintés, ES8311 hang).
 *
 * A panel álló (800x1280), a terminál fekvő (1280x800): az LVGL logikailag 1280x800-ban rajzol
 * (lv_display_set_rotation 90° vagy 270°), a flush a kirajzolt részt elforgatva közvetlenül a DPI
 * képkocka pufferbe írja. Az érintést natív koordinátákban adjuk, az LVGL forgatja.
 *
 * Lábak (a gyári kapcsolási rajz és BSP szerint):
 *   I2C (érintés 0x40, ES8311 0x18, RTC): SDA 7, SCL 8
 *   Kijelző: reset 27, háttérvilágítás PWM 23, DSI PHY táp: belső LDO 3 (2,5 V)
 *   Érintés: reset 22, INT 21
 *   Hang: MCLK 13, BCLK 12, WS 10, DOUT 9, DIN 11, erősítő engedélyezés 20
 *   CAN (külső SN65HVD230 modul az EXTEND1 bővítőn): TX 46, RX 45
 *
 * NVS ("board" névtér): flip (0/1), panel (1 = eredeti, 2 = 2026-os "New Panel"), touch (bitek:
 * 1 = X tükrözés, 2 = Y tükrözés). A weboldal /board címén is állíthatók (net_esp.c). */
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/ledc.h"
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gsl3680.h"
#include "jd9365_init.h"
#include "lvgl.h"
#include "nvs.h"
#include "vt_board.h"

static const char *TAG = "board";

#define PANEL_W 800
#define PANEL_H 1280
#define PANEL_BYTES_PER_PIXEL 2

#define PIN_I2C_SDA 7
#define PIN_I2C_SCL 8
#define PIN_LCD_RESET 27
#define PIN_BACKLIGHT 23
#define PIN_TOUCH_RESET 22
#define PIN_TOUCH_INT 21
#define PIN_I2S_MCLK 13
#define PIN_I2S_BCLK 12
#define PIN_I2S_WS 10
#define PIN_I2S_DOUT 9
#define PIN_I2S_DIN 11
#define PIN_PA_ENABLE 20
#define PIN_CAN_TX 46
#define PIN_CAN_RX 45

#define DSI_LANES 2
#define DSI_PHY_LDO_CHANNEL 3
#define DSI_PHY_LDO_MV 2500

#define LVGL_BUFFER_LINES 160 /* két ilyen puffer: amíg a PPA az egyiket másolja, az LVGL a másikba rajzol */
#define LVGL_TASK_STACK (32 * 1024)

#define NVS_NAMESPACE "board"

static i2c_master_bus_handle_t s_i2c;
static esp_lcd_panel_handle_t s_panel;
static uint8_t *s_frameBuffer;
static lv_display_t *s_display;
static ppa_client_handle_t s_ppa; /* NULL: szoftveres forgatás (tartalék) */
static bool s_touchOk;
static uint8_t s_touchFlags;
static bool s_flipped;
static bool s_portrait;

/* ---- Beállítások (NVS) ----------------------------------------------------------------------- */

static uint8_t nvs_get(const char *key, uint8_t fallback)
{
	nvs_handle_t handle;
	uint8_t value = fallback;
	if (ESP_OK == nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle))
	{
		nvs_get_u8(handle, key, &value);
		nvs_close(handle);
	}
	return value;
}

static void nvs_put(const char *key, uint8_t value)
{
	nvs_handle_t handle;
	if (ESP_OK == nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle))
	{
		nvs_set_u8(handle, key, value);
		nvs_commit(handle);
		nvs_close(handle);
	}
}

/* ---- I2C -------------------------------------------------------------------------------------- */

static bool i2c_start(void)
{
	if (NULL != s_i2c)
	{
		return true;
	}
	const i2c_master_bus_config_t config = {
		.i2c_port = I2C_NUM_0,
		.sda_io_num = PIN_I2C_SDA,
		.scl_io_num = PIN_I2C_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true,
	};
	if (ESP_OK != i2c_new_master_bus(&config, &s_i2c))
	{
		ESP_LOGE(TAG, "Az I2C busz nem indult el");
		s_i2c = NULL;
		return false;
	}
	return true;
}

/* ---- Háttérvilágítás -------------------------------------------------------------------------- */

static void backlight_start(void)
{
	const ledc_timer_config_t timer = {
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.duty_resolution = LEDC_TIMER_10_BIT,
		.timer_num = LEDC_TIMER_0,
		.freq_hz = 20000,
		.clk_cfg = LEDC_AUTO_CLK,
	};
	ledc_timer_config(&timer);
	const ledc_channel_config_t channel = {
		.gpio_num = PIN_BACKLIGHT,
		.speed_mode = LEDC_LOW_SPEED_MODE,
		.channel = LEDC_CHANNEL_0,
		.timer_sel = LEDC_TIMER_0,
		.duty = 0,
		.hpoint = 0,
	};
	ledc_channel_config(&channel);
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
	ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)(1023 * percent / 100));
	ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* ---- Panel ------------------------------------------------------------------------------------ */

typedef struct
{
	const uint8_t *init;
	size_t initSize;
	uint32_t pixelClockMhz;
	uint32_t laneMbps;
	uint32_t vsyncBackPorch;
} panel_variant_t;

static panel_variant_t panel_variant(void)
{
	if (1 == nvs_get("panel", 2))
	{
		const panel_variant_t v1 = { JD9365_INIT_V1, sizeof(JD9365_INIT_V1), 60, 1000, 8 };
		return v1;
	}
	const panel_variant_t v2 = { JD9365_INIT_V2, sizeof(JD9365_INIT_V2), 70, 1500, 10 };
	return v2;
}

static bool send_init(esp_lcd_panel_io_handle_t io, const uint8_t *table, size_t size)
{
	size_t index = 0;
	while ((index + 2) <= size)
	{
		const uint8_t command = table[index];
		const uint8_t length = table[index + 1];
		if ((index + 2 + length) > size)
		{
			return false;
		}
		if (ESP_OK != esp_lcd_panel_io_tx_param(io, command, (length > 0) ? &table[index + 2] : NULL, length))
		{
			ESP_LOGE(TAG, "Panel parancs hiba: 0x%02X", command);
			return false;
		}
		index += 2u + length;
	}
	return true;
}

static bool panel_start(void)
{
	const panel_variant_t variant = panel_variant();
	ESP_LOGI(TAG, "Panel: JD9365 %s (%u MHz, %u Mbps)", (variant.init == JD9365_INIT_V1) ? "V1" : "V2",
	         (unsigned)variant.pixelClockMhz, (unsigned)variant.laneMbps);

	static esp_ldo_channel_handle_t phyLdo;
	const esp_ldo_channel_config_t ldoConfig = {
		.chan_id = DSI_PHY_LDO_CHANNEL,
		.voltage_mv = DSI_PHY_LDO_MV,
	};
	if (ESP_OK != esp_ldo_acquire_channel(&ldoConfig, &phyLdo))
	{
		ESP_LOGE(TAG, "A DSI PHY táp (LDO) nem kapcsolható be");
		return false;
	}

	/* A phy_clk_src 0 marad: az IDF választ a chip revíziójához (a régi alapérték rev3-on leáll) */
	esp_lcd_dsi_bus_handle_t bus = NULL;
	const esp_lcd_dsi_bus_config_t busConfig = {
		.bus_id = 0,
		.num_data_lanes = DSI_LANES,
		.lane_bit_rate_mbps = variant.laneMbps,
	};
	if (ESP_OK != esp_lcd_new_dsi_bus(&busConfig, &bus))
	{
		ESP_LOGE(TAG, "A DSI busz nem indult el");
		return false;
	}

	esp_lcd_panel_io_handle_t io = NULL;
	const esp_lcd_dbi_io_config_t dbiConfig = {
		.virtual_channel = 0,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
	};
	if (ESP_OK != esp_lcd_new_panel_io_dbi(bus, &dbiConfig, &io))
	{
		ESP_LOGE(TAG, "A DSI parancs csatorna nem indult el");
		return false;
	}

	const esp_lcd_dpi_panel_config_t dpiConfig = {
		.virtual_channel = 0,
		.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
		.dpi_clock_freq_mhz = variant.pixelClockMhz,
		.pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,
		.num_fbs = 1,
		.video_timing = {
			.h_size = PANEL_W,
			.v_size = PANEL_H,
			.hsync_pulse_width = 20,
			.hsync_back_porch = 20,
			.hsync_front_porch = 40,
			.vsync_pulse_width = 4,
			.vsync_back_porch = variant.vsyncBackPorch,
			.vsync_front_porch = 20,
		},
	};
	if (ESP_OK != esp_lcd_new_panel_dpi(bus, &dpiConfig, &s_panel))
	{
		ESP_LOGE(TAG, "A DPI panel nem hozható létre");
		return false;
	}
	void *frameBuffer = NULL;
	if ((ESP_OK != esp_lcd_dpi_panel_get_frame_buffer(s_panel, 1, &frameBuffer)) || (NULL == frameBuffer))
	{
		ESP_LOGE(TAG, "Nincs képkocka puffer");
		return false;
	}
	s_frameBuffer = (uint8_t *)frameBuffer;

	/* Hardveres reset, utána 120 ms kell a SLPOUT előtt */
	const gpio_config_t resetConfig = {
		.pin_bit_mask = 1ULL << PIN_LCD_RESET,
		.mode = GPIO_MODE_OUTPUT,
	};
	gpio_config(&resetConfig);
	gpio_set_level(PIN_LCD_RESET, 1);
	vTaskDelay(pdMS_TO_TICKS(5));
	gpio_set_level(PIN_LCD_RESET, 0);
	vTaskDelay(pdMS_TO_TICKS(10));
	gpio_set_level(PIN_LCD_RESET, 1);
	const int64_t resetDone = esp_timer_get_time();

	if (ESP_OK != esp_lcd_panel_init(s_panel))
	{
		ESP_LOGE(TAG, "A DPI panel nem indult el");
		return false;
	}
	if (!send_init(io, variant.init, variant.initSize))
	{
		return false;
	}
	static const uint8_t COLMOD_RGB565 = 0x55;
	esp_lcd_panel_io_tx_param(io, 0x3A, &COLMOD_RGB565, 1);
	const int64_t waited = (esp_timer_get_time() - resetDone) / 1000;
	if (waited < 120)
	{
		vTaskDelay(pdMS_TO_TICKS(120 - waited));
	}
	esp_lcd_panel_io_tx_param(io, 0x11, NULL, 0); /* SLPOUT */
	vTaskDelay(pdMS_TO_TICKS(120));
	esp_lcd_panel_io_tx_param(io, 0x29, NULL, 0); /* DISPON */
	vTaskDelay(pdMS_TO_TICKS(20));

	memset(s_frameBuffer, 0, PANEL_W * PANEL_H * PANEL_BYTES_PER_PIXEL);
	esp_cache_msync(s_frameBuffer, PANEL_W * PANEL_H * PANEL_BYTES_PER_PIXEL, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	return true;
}

/* ---- LVGL ------------------------------------------------------------------------------------- */

static uint32_t tick_ms(void)
{
	return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Szoftveres tartalék: a logikai terület elforgatása / másolása a panel képkocka pufferébe */
static void flush_software(lv_display_t *display, const lv_area_t *area, const lv_area_t *target, uint8_t *pixels, uint32_t sourceStride)
{
	const int32_t width = lv_area_get_width(area);
	const int32_t height = lv_area_get_height(area);
	const uint32_t targetStride = PANEL_W * PANEL_BYTES_PER_PIXEL;
	uint8_t *destination = s_frameBuffer + ((size_t)target->y1 * targetStride) + ((size_t)target->x1 * PANEL_BYTES_PER_PIXEL);
	const lv_display_rotation_t rot = lv_display_get_rotation(display);
	if (LV_DISPLAY_ROTATION_0 == rot)
	{
		for (int32_t row = 0; row < height; row++)
		{
			memcpy(destination + (size_t)row * targetStride, pixels + (size_t)row * sourceStride, (size_t)width * PANEL_BYTES_PER_PIXEL);
		}
	}
	else
	{
		lv_draw_sw_rotate(pixels, destination, width, height, sourceStride, targetStride, rot, LV_COLOR_FORMAT_RGB565);
	}
	esp_cache_msync(s_frameBuffer + ((size_t)target->y1 * targetStride), (size_t)lv_area_get_height(target) * targetStride,
	                ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

/* PPA kész (megszakításban): a puffer újra az LVGL-é */
static bool ppa_done(ppa_client_handle_t client, ppa_event_data_t *event, void *userData)
{
	(void)client;
	(void)event;
	lv_display_flush_ready((lv_display_t *)userData);
	return false;
}

/* Hardveres forgatás és másolás a PPA-val (ESP32-P4 képfeldolgozó). Az LVGL forgatási iránya
 * (90 = az óramutatóval ellentétes) megegyezik a PPA szögeivel. A gyorsítótár kezelését
 * (bemenet visszaírás, kimenet érvénytelenítés) a PPA meghajtó végzi. */
static bool flush_ppa(lv_display_t *display, const lv_area_t *area, const lv_area_t *target, uint8_t *pixels, uint32_t sourceStride)
{
	ppa_srm_rotation_angle_t angle = PPA_SRM_ROTATION_ANGLE_0;
	switch (lv_display_get_rotation(display))
	{
	case LV_DISPLAY_ROTATION_90:
		angle = PPA_SRM_ROTATION_ANGLE_90;
		break;
	case LV_DISPLAY_ROTATION_180:
		angle = PPA_SRM_ROTATION_ANGLE_180;
		break;
	case LV_DISPLAY_ROTATION_270:
		angle = PPA_SRM_ROTATION_ANGLE_270;
		break;
	default:
		break;
	}
	ppa_srm_oper_config_t operation = {
		.in = {
			.buffer = pixels,
			.pic_w = sourceStride / PANEL_BYTES_PER_PIXEL,
			.pic_h = (uint32_t)lv_area_get_height(area),
			.block_w = (uint32_t)lv_area_get_width(area),
			.block_h = (uint32_t)lv_area_get_height(area),
			.block_offset_x = 0,
			.block_offset_y = 0,
			.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
		},
		.out = {
			.buffer = s_frameBuffer,
			.buffer_size = PANEL_W * PANEL_H * PANEL_BYTES_PER_PIXEL,
			.pic_w = PANEL_W,
			.pic_h = PANEL_H,
			.block_offset_x = (uint32_t)target->x1,
			.block_offset_y = (uint32_t)target->y1,
			.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
		},
		.rotation_angle = angle,
		.scale_x = 1.0f,
		.scale_y = 1.0f,
		.mirror_x = false,
		.mirror_y = false,
		.rgb_swap = false,
		.byte_swap = false,
		.mode = PPA_TRANS_MODE_NON_BLOCKING,
		.user_data = display,
	};
	return ESP_OK == ppa_do_scale_rotate_mirror(s_ppa, &operation);
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
	const uint32_t sourceStride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB565);
	lv_area_t target = *area;
	lv_display_rotate_area(display, &target);
	if ((NULL != s_ppa) && flush_ppa(display, area, &target, pixels, sourceStride))
	{
		return; /* a flush_ready a PPA megszakításából jön */
	}
	flush_software(display, area, &target, pixels, sourceStride);
	lv_display_flush_ready(display);
}

static void ppa_start(void)
{
	const ppa_client_config_t config = {
		.oper_type = PPA_OPERATION_SRM,
		.max_pending_trans_num = 1,
	};
	if (ESP_OK != ppa_register_client(&config, &s_ppa))
	{
		ESP_LOGW(TAG, "PPA nem érhető el, szoftveres forgatás");
		s_ppa = NULL;
		return;
	}
	const ppa_event_callbacks_t callbacks = {
		.on_trans_done = ppa_done,
	};
	if (ESP_OK != ppa_client_register_event_callbacks(s_ppa, &callbacks))
	{
		ppa_unregister_client(s_ppa);
		s_ppa = NULL;
		ESP_LOGW(TAG, "PPA visszahívás hiba, szoftveres forgatás");
	}
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
	(void)indev;
	uint16_t x = 0;
	uint16_t y = 0;
	const bool pressed = s_touchOk && gsl3680_read(&x, &y);
	if (s_touchFlags & 1u)
	{
		x = (uint16_t)(PANEL_W - 1 - x);
	}
	if (s_touchFlags & 2u)
	{
		y = (uint16_t)(PANEL_H - 1 - y);
	}
	data->point.x = x;
	data->point.y = y;
	data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void lvgl_task(void *arg)
{
	(void)arg;
	for (;;)
	{
		uint32_t waitMs = lv_timer_handler(); /* saját maga veszi fel az LVGL zárat */
		if (waitMs < 1)
		{
			waitMs = 1;
		}
		if (waitMs > 20)
		{
			waitMs = 20;
		}
		vTaskDelay(pdMS_TO_TICKS(waitMs));
	}
}

/* Fekvő: 90° (fejjel lefelé 270°); álló: 0° (fejjel lefelé 180°) */
static lv_display_rotation_t rotation(bool flipped)
{
	if (s_portrait)
	{
		return flipped ? LV_DISPLAY_ROTATION_180 : LV_DISPLAY_ROTATION_0;
	}
	return flipped ? LV_DISPLAY_ROTATION_270 : LV_DISPLAY_ROTATION_90;
}

bool vt_board_display_start(bool portrait)
{
	s_portrait = portrait;
	backlight_start();
	if (!panel_start())
	{
		return false;
	}
	i2c_start();

	lv_init();
	lv_tick_set_cb(tick_ms);
	s_display = lv_display_create(PANEL_W, PANEL_H);
	lv_display_set_color_format(s_display, LV_COLOR_FORMAT_RGB565);
	const uint32_t bufferSize = (uint32_t)PANEL_H * LVGL_BUFFER_LINES * PANEL_BYTES_PER_PIXEL;
	/* 128 bájtra igazítva: a PPA DMA és a gyorsítótár sor határán kell kezdődnie */
	void *buffer = heap_caps_aligned_alloc(128, bufferSize, MALLOC_CAP_SPIRAM);
	void *secondBuffer = heap_caps_aligned_alloc(128, bufferSize, MALLOC_CAP_SPIRAM);
	if ((NULL == buffer) || (NULL == secondBuffer))
	{
		ESP_LOGE(TAG, "Nincs memória az LVGL puffernek");
		return false;
	}
	ppa_start();
	lv_display_set_buffers(s_display, buffer, secondBuffer, bufferSize, LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(s_display, flush);
	s_flipped = (0 != nvs_get("flip", 0));
	lv_display_set_rotation(s_display, rotation(s_flipped));

	s_touchFlags = nvs_get("touch", 0);
	s_touchOk = (NULL != s_i2c) && gsl3680_init(s_i2c, PIN_TOUCH_RESET, PIN_TOUCH_INT, PANEL_W, PANEL_H);
	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, touch_read);
	lv_indev_set_display(indev, s_display);

	/* Az ISOBUS task az 1-es magon fut; a verem belső RAM-ban (NVS írás is történik innen) */
	if (pdPASS != xTaskCreatePinnedToCore(lvgl_task, "lvgl", LVGL_TASK_STACK, NULL, 5, NULL, 0))
	{
		ESP_LOGE(TAG, "Az LVGL task nem indult el");
		return false;
	}
	vt_board_set_brightness(100);
	ESP_LOGI(TAG, "Kijelző kész: %s, %s, forgatás: %s, érintés: %s", s_portrait ? "álló 800x1280" : "fekvő 1280x800", s_flipped ? "fejjel lefelé" : "normál",
	         (NULL != s_ppa) ? "PPA (hardveres)" : "szoftveres",
	         s_touchOk ? "rendben" : "HIBA");
	return true;
}

bool vt_board_lock(int timeout_ms)
{
	(void)timeout_ms;
	lv_lock(); /* rekurzív, az LVGL saját zárja (a timer kezelő is ezt használja) */
	return true;
}

void vt_board_unlock(void)
{
	lv_unlock();
}

const char *vt_board_name(void)
{
	return "Guition JC8012";
}

bool vt_board_rotation_supported(void)
{
	return true;
}

bool vt_board_display_flipped(void)
{
	return s_flipped;
}

void vt_board_set_display_flipped(bool flipped)
{
	s_flipped = flipped;
	nvs_put("flip", flipped ? 1 : 0);
	if (NULL != s_display)
	{
		lv_display_set_rotation(s_display, rotation(flipped));
		lv_obj_invalidate(lv_screen_active());
	}
}

int vt_board_panel_variant(void)
{
	return (1 == nvs_get("panel", 2)) ? 1 : 2;
}

void vt_board_set_panel_variant(int variant)
{
	nvs_put("panel", (1 == variant) ? 1 : 2);
}

int vt_board_touch_flags(void)
{
	return s_touchFlags;
}

void vt_board_set_touch_flags(int flags)
{
	s_touchFlags = (uint8_t)(flags & 3);
	nvs_put("touch", s_touchFlags);
}

/* ---- Hang ------------------------------------------------------------------------------------- */

esp_codec_dev_handle_t vt_board_speaker_init(void)
{
	if (!i2c_start())
	{
		return NULL;
	}
	i2s_chan_handle_t tx = NULL;
	i2s_chan_config_t channelConfig = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	channelConfig.auto_clear = true;
	if (ESP_OK != i2s_new_channel(&channelConfig, &tx, NULL))
	{
		ESP_LOGE(TAG, "Az I2S csatorna nem hozható létre");
		return NULL;
	}
	const i2s_std_config_t stdConfig = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
		.gpio_cfg = {
			.mclk = PIN_I2S_MCLK,
			.bclk = PIN_I2S_BCLK,
			.ws = PIN_I2S_WS,
			.dout = PIN_I2S_DOUT,
			.din = I2S_GPIO_UNUSED,
		},
	};
	if ((ESP_OK != i2s_channel_init_std_mode(tx, &stdConfig)) || (ESP_OK != i2s_channel_enable(tx)))
	{
		ESP_LOGE(TAG, "Az I2S nem indult el");
		return NULL;
	}

	const audio_codec_i2s_cfg_t i2sConfig = {
		.port = I2S_NUM_0,
		.tx_handle = tx,
		.rx_handle = NULL,
	};
	const audio_codec_data_if_t *dataIf = audio_codec_new_i2s_data(&i2sConfig);
	const audio_codec_i2c_cfg_t i2cConfig = {
		.port = I2C_NUM_0,
		.addr = ES8311_CODEC_DEFAULT_ADDR,
		.bus_handle = s_i2c,
	};
	const audio_codec_ctrl_if_t *ctrlIf = audio_codec_new_i2c_ctrl(&i2cConfig);
	const audio_codec_gpio_if_t *gpioIf = audio_codec_new_gpio();
	if ((NULL == dataIf) || (NULL == ctrlIf) || (NULL == gpioIf))
	{
		ESP_LOGE(TAG, "A hangkodek interfészei nem hozhatók létre");
		return NULL;
	}
	es8311_codec_cfg_t codecConfig = {
		.ctrl_if = ctrlIf,
		.gpio_if = gpioIf,
		.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
		.pa_pin = PIN_PA_ENABLE,
		.pa_reverted = false,
		.master_mode = false,
		.use_mclk = true,
		.digital_mic = false,
		.hw_gain = {
			.pa_voltage = 5.0f,
			.codec_dac_voltage = 3.3f,
			.pa_gain = 0.0f,
		},
	};
	const audio_codec_if_t *codecIf = es8311_codec_new(&codecConfig);
	if (NULL == codecIf)
	{
		ESP_LOGE(TAG, "Az ES8311 nem válaszol");
		return NULL;
	}
	const esp_codec_dev_cfg_t deviceConfig = {
		.dev_type = ESP_CODEC_DEV_TYPE_OUT,
		.codec_if = codecIf,
		.data_if = dataIf,
	};
	return esp_codec_dev_new(&deviceConfig);
}

/* ---- CAN -------------------------------------------------------------------------------------- */

int vt_board_can_tx_gpio(void)
{
	return PIN_CAN_TX;
}

int vt_board_can_rx_gpio(void)
{
	return PIN_CAN_RX;
}
