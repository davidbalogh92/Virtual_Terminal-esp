// ISOBUS Virtual Terminal – Waveshare ESP32-P4-WIFI6-Touch-LCD-7B
//
// Indulási sorrend: NVS + beállítások → pool tároló (FAT) → kijelző → ISOBUS (CAN + VT szerver)
// → felület → Wi-Fi/OTA. Ha minden elindult, a firmware "jónak" jelöli magát (OTA visszaállás védelem).
#include "app_settings.hpp"
#include "board.hpp"
#include "isobus_task.hpp"
#include "net.h"
#include "ui_shell.hpp"
#include "vt_log.hpp"
#include "vt_renderer.hpp"
#include "vt_server.hpp"
#include "vt_storage.hpp"

#include "esp_heap_caps.h"
#include "heap_diag_esp.h"
#include "esp_ota_ops.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"

#include <cstring>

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
} // namespace

extern "C" void app_main()
{
	VT_LOGI(TAG, "ISOBUS VT indul, firmware %s, %s", board::firmware_version().c_str(), board::chip_description().c_str());

	init_nvs();
	app_settings_load();
	const AppSettings &settings = app_settings();

	mount_storage();
	static VtStorage storage(STORAGE_MOUNT);

	const bool displayOk = board::display_start();
	board::set_brightness(settings.brightnessPercent);

	EspVtServer *server = isobus_task::start(storage, settings);

	static VtRenderer renderer(*server);
	static UiShell shell(*server, renderer);
	if (displayOk && board::lvgl_lock(-1))
	{
		shell.create();
		board::lvgl_unlock();
	}

	start_network(settings);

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
