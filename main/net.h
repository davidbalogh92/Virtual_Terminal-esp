/* Wi-Fi (az ESP32-C6 társprocesszoron át) + webszerver: OTA frissítés, poolok letöltése.
 * C-ben írva, mert az ESP-IDF Wi-Fi/HTTP konfigurációs makrói C-hez készültek. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
	NET_MODE_OFF = 0,
	NET_MODE_AP = 1, /* saját hálózat: ISOBUS-VT-xxxx */
	NET_MODE_STA = 2 /* csatlakozás meglévő hálózathoz */
} net_mode_t;

typedef struct
{
	net_mode_t mode;
	char ap_password[65];
	char sta_ssid[33];
	char sta_password[65];
	char storage_root[32]; /* a mentett poolok könyvtára (letöltéshez) */
	char firmware_version[32];
} net_config_t;

typedef struct
{
	bool running;
	net_mode_t mode;
	bool connected; /* STA: kapott IP-t; AP: fut */
	char ssid[33];
	char ip[16];
	int ota_progress_percent; /* -1 ha nincs folyamatban */
} net_status_t;

/* Indítás (a háttérben fut, nem blokkol) */
void net_start(const net_config_t *config);

/* Megvárja, amíg a Wi-Fi társprocesszor (SDIO) inicializálása lezajlik, legfeljebb timeout_ms-ig.
 * Az SDIO meghajtó induláskor belső DMA memóriát kér; ha közben egy nagy pool feldolgozása fut,
 * az elfogyaszthatja, és az esp_hosted összeomlik. Ezért az ISOBUS csak ez után indul.
 * true, ha lezajlott (vagy a Wi-Fi ki van kapcsolva). */
bool net_wait_init_done(uint32_t timeout_ms);

void net_get_status(net_status_t *status);

#ifdef __cplusplus
}
#endif
