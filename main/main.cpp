// ISOBUS Virtual Terminal – Waveshare ESP32-P4-WIFI6-Touch-LCD-7B
//
// Indulási sorrend: NVS + beállítások → pool tároló (FAT) → kijelző → ISOBUS (CAN + VT szerver)
// → felület → Wi-Fi/OTA. Ha minden elindult, a firmware "jónak" jelöli magát (OTA visszaállás védelem).
#include "app_settings.hpp"
#include "ui_text.hpp"
#include "board.hpp"
#include "vt_layout.hpp"
#include "isobus_task.hpp"
#include "net.h"
#include "ui_shell.hpp"
#include "vt_log.hpp"
#include "vt_renderer.hpp"
#include "vt_server.hpp"
#include "vt_storage.hpp"

#include "esp_heap_caps.h"
#include "audio_esp.h"
#include "sdlog_esp.h"
#include "heap_diag_esp.h"
#include "esp_ota_ops.h"
#include "lvgl.h"
#include "vt_fonts.hpp"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include <cstring>

extern "C" const std::uint8_t splash_start[] asm("_binary_splash_rgb565_start");
extern "C" const std::uint8_t splash_end[] asm("_binary_splash_rgb565_end");

namespace
{
	constexpr const char *TAG = "main";
	constexpr const char *STORAGE_MOUNT = "/vt";
	constexpr const char *STORAGE_PARTITION = "vtstore";

	bool mount_storage()
	{
		esp_vfs_fat_mount_config_t config;
		std::memset(&config, 0, sizeof(config));
		config.format_if_mount_failed = true;
		config.max_files = 8;
		config.allocation_unit_size = CONFIG_WL_SECTOR_SIZE;

		static wl_handle_t wearLevelling = WL_INVALID_HANDLE;
		const esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(STORAGE_MOUNT, STORAGE_PARTITION, &config, &wearLevelling);
		if (ESP_OK != err)
		{
			VT_LOGE(TAG, "A pool tároló nem csatolható: %s", esp_err_to_name(err));
			return false;
		}
		VT_LOGI(TAG, "Pool tároló: %s", STORAGE_MOUNT);
		return true;
	}

	void init_nvs()
	{
		esp_err_t err = nvs_flash_init();
		if ((ESP_ERR_NVS_NO_FREE_PAGES == err) || (ESP_ERR_NVS_NEW_VERSION_FOUND == err))
		{
			nvs_flash_erase();
			err = nvs_flash_init();
		}
		if (ESP_OK != err)
		{
			VT_LOGE(TAG, "NVS hiba: %s", esp_err_to_name(err));
		}
	}

	void start_network(const AppSettings &settings)
	{
		net_config_t config;
		std::memset(&config, 0, sizeof(config));
		config.mode = static_cast<net_mode_t>(settings.wifiMode);
		std::strncpy(config.ap_password, settings.apPassword.c_str(), sizeof(config.ap_password) - 1);
		std::strncpy(config.sta_ssid, settings.staSsid.c_str(), sizeof(config.sta_ssid) - 1);
		std::strncpy(config.sta_password, settings.staPassword.c_str(), sizeof(config.sta_password) - 1);
		std::strncpy(config.storage_root, STORAGE_MOUNT, sizeof(config.storage_root) - 1);
		std::strncpy(config.firmware_version, board::firmware_version().c_str(), sizeof(config.firmware_version) - 1);
		net_start(&config);
	}
	// ---- Indulóképernyő (HOME MADE VT) --------------------------------------------------
	// A kép 1024x600 RGB565, a tools/splash/make_splash.py készíti; a verziószámot ide írjuk rá.
	constexpr std::uint32_t SPLASH_MIN_MS = 2500;
	constexpr std::uint32_t SPLASH_WIDTH = 1024;
	constexpr std::uint32_t SPLASH_HEIGHT = 600;

	lv_obj_t *show_splash()
	{
		static lv_image_dsc_t descriptor = {};
		const std::size_t size = static_cast<std::size_t>(splash_end - splash_start);
		if (size != (SPLASH_WIDTH * SPLASH_HEIGHT * 2u))
		{
			VT_LOGW(TAG, "Hibás indulóképernyő kép (%u bájt)", static_cast<unsigned>(size));
			return nullptr;
		}
		descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
		descriptor.header.cf = LV_COLOR_FORMAT_RGB565;
		descriptor.header.w = SPLASH_WIDTH;
		descriptor.header.h = SPLASH_HEIGHT;
		descriptor.header.stride = SPLASH_WIDTH * 2u;
		descriptor.data_size = static_cast<std::uint32_t>(size);
		descriptor.data = splash_start;

		lv_obj_t *screen = lv_screen_active();
		lv_obj_set_style_bg_color(screen, lv_color_hex(0x15181D), 0);
		lv_obj_t *root = lv_obj_create(screen);
		lv_obj_remove_style_all(root);
		lv_obj_set_size(root, lv_pct(100), lv_pct(100));
		lv_obj_t *image = lv_image_create(root);
		lv_image_set_src(image, &descriptor);
		if (vt_layout::SCREEN_W < static_cast<int>(SPLASH_WIDTH))
		{
			// Álló képernyőn kicsinyítve, hogy a teljes kép látsszon (256 = 1:1)
			lv_image_set_scale(image, static_cast<std::uint32_t>(256 * vt_layout::SCREEN_W / static_cast<int>(SPLASH_WIDTH)));
		}
		lv_obj_center(image);

		lv_obj_t *version = lv_label_create(root);
		lv_label_set_text_fmt(version, "ISOBUS Virtual Terminal · v%s", board::firmware_version().c_str());
		lv_obj_set_style_text_font(version, vt_fonts::ui(16), 0);
		lv_obj_set_style_text_color(version, lv_color_hex(0x7D8590), 0);
		lv_obj_align(version, LV_ALIGN_BOTTOM_MID, 0, -14);

		lv_obj_t *credits = lv_label_create(root);
		lv_label_set_text(credits, "Készítette: Balogh Dávid & Claude");
		lv_obj_set_style_text_font(credits, vt_fonts::ui(20), 0);
		lv_obj_set_style_text_color(credits, lv_color_hex(0xB8BEC6), 0);
		lv_obj_align(credits, LV_ALIGN_BOTTOM_MID, 0, -37);
		return root;
	}
} // namespace

extern "C" void app_main()
{
	VT_LOGI(TAG, "ISOBUS VT indul, firmware %s, %s", board::firmware_version().c_str(), board::chip_description().c_str());

	init_nvs();
	app_settings_load();
	const AppSettings &settings = app_settings();

	mount_storage();
	static VtStorage storage(STORAGE_MOUNT);

	// Elrendezés: álló (két gép) csak ott, ahol a lap támogatja; a VT szerver is ebből jelenti a méreteket
	ui_text::english = (1u == settings.uiLanguage);
	const bool portrait = board::display_rotation_supported() && settings.portraitLayout;
	vt_layout::configure(portrait);
	if (portrait)
	{
		storage.set_pool_subdirectory("allo"); // más maszkméret → külön mentett poolok
	}
	const bool displayOk = board::display_start(portrait);
	board::set_brightness(settings.brightnessPercent);

	// A Wi-Fi társprocesszor (SDIO) indítása az ISOBUS előtt: az SDIO meghajtó belső DMA memóriát
	// kér, és ha közben már egy mentett pool feldolgozása fut (az ECU rögtön kéri), elfogyhat,
	// amitől az esp_hosted összeomlik és a VT körbe újraindul.
	const std::uint32_t splashStart = lv_tick_get();
	lv_obj_t *splash = nullptr;
	if (displayOk && settings.showSplash && board::lvgl_lock(-1))
	{
		splash = show_splash();
		board::lvgl_unlock();
	}
	start_network(settings);
	net_wait_init_done(10000);
	// Hangjelzés (a codec DMA puffere is belső RAM, ezért az ISOBUS előtt)
	audio_init();
	board::audio_set_master_volume(settings.audioVolume);
	// SD-kártyás napló (a kártya ugyanazon az SDMMC vezérlőn van, mint a Wi-Fi, ezért az után)
	sdlog_init(settings.sdLog, settings.sdCanTrace);
	EspVtServer *server = isobus_task::start(storage, settings);

	static VtRenderer renderer(*server);
	static UiShell shell(*server, renderer);

	// Az indulóképernyő legalább SPLASH_MIN_MS-ig látszik (közben az ISOBUS már fut)
	while ((nullptr != splash) && ((lv_tick_get() - splashStart) < SPLASH_MIN_MS))
	{
		vTaskDelay(pdMS_TO_TICKS(50));
	}
	if ((nullptr != splash) && board::lvgl_lock(-1))
	{
		lv_obj_delete(splash);
		board::lvgl_unlock();
	}
	if (displayOk && board::lvgl_lock(-1))
	{
		shell.create();
		board::lvgl_unlock();
	}

	if (displayOk)
	{
		// Az új firmware működik: nem kell visszaállni az előzőre
		esp_ota_mark_app_valid_cancel_rollback();
	}
	// Innentől a taskokban létrejövő mutexek (std::mutex, newlib zárak) a PSRAM-ba kerülnek
	heap_diag_enable_psram_mutexes();
	VT_LOGI(TAG, "Memória: %s", board::memory_diag().c_str());
	VT_LOGI(TAG, "Indulás kész. Szabad belső RAM: %u B (legnagyobb blokk %u B), DMA: %u B, PSRAM: %u kB",
	        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
	        static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
	        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
	        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u));
}
