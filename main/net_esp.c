/* Wi-Fi + webszerver (OTA, pool letöltés) – lásd net.h */
#include "net.h"
#include "sdlog_esp.h"
#include "vt_board.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include <string.h>
#include <sys/stat.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "net";

/* Biztonságos szövegmásolás (mindig lezárja, nincs csonkolási figyelmeztetés) */
static void copy_text(char *destination, size_t size, const char *source)
{
	const size_t length = strnlen(source, size - 1);
	memcpy(destination, source, length);
	destination[length] = '\0';
}

static net_config_t s_config;
static net_status_t s_status = { .ota_progress_percent = -1 };
static httpd_handle_t s_server = NULL;
static esp_netif_t *s_netif = NULL;

/* ---- Weboldal ---------------------------------------------------------------- */

static const char PAGE_HEAD[] =
  "<!doctype html><html lang=hu><head><meta charset=utf-8>"
  "<meta name=viewport content='width=device-width,initial-scale=1'>"
  "<title>ISOBUS VT</title><style>"
  "body{font-family:sans-serif;margin:16px;background:#1b1f24;color:#e8e8e8;max-width:720px}"
  "h1{font-size:22px}h2{font-size:17px;margin-top:28px;border-bottom:1px solid #444}"
  "button,input[type=file]{font-size:16px;padding:10px;margin:6px 0}"
  "a{color:#7cc4ff}#bar{height:18px;background:#333;border-radius:4px;overflow:hidden}"
  "#fill{height:100%;width:0;background:#4caf50}td{padding:4px 8px}</style></head><body>";

static const char PAGE_OTA[] =
  "<h2>Firmware frissítés (OTA)</h2>"
  "<p>Válaszd ki az <b>app .bin</b> fájlt (nem a _full.bin-t). A feltöltés után a terminál újraindul.</p>"
  "<input type=file id=f accept=.bin><br><button onclick=up()>Feltöltés</button>"
  "<div id=bar><div id=fill></div></div><p id=msg></p>"
  "<script>function up(){var f=document.getElementById('f').files[0];if(!f){alert('Nincs fájl');return}"
  "var x=new XMLHttpRequest();x.open('POST','/update');"
  "x.upload.onprogress=function(e){if(e.lengthComputable)document.getElementById('fill').style.width=(100*e.loaded/e.total)+'%'};"
  "x.onload=function(){document.getElementById('msg').textContent=x.responseText};"
  "x.onerror=function(){document.getElementById('msg').textContent='Hiba a feltöltésnél'};x.send(f)}</script>";

// Fájllista (alkönyvtárakkal). A pufferek a kupacon vannak: a HTTP szerver verme 8 kB, és
// könyvtár szintenként ~2 kB-os verem pufferekkel a /vt/allo/<gép>/ mélység már túlcsordult
// (a terminál újraindult, amikor a telefon megnyitotta az oldalt).
#define FILE_LIST_MAX_DEPTH 4

typedef struct
{
	char line[1200];
	char path[600];
	char nested[300];
} file_list_buffers_t;

static void send_file_list_level(httpd_req_t *req, const char *directory, const char *prefix, const char *url, int depth)
{
	if (depth > FILE_LIST_MAX_DEPTH)
	{
		return;
	}
	DIR *dir = opendir(directory);
	if (dir == NULL)
	{
		return;
	}
	file_list_buffers_t *b = malloc(sizeof(file_list_buffers_t));
	if (b == NULL)
	{
		closedir(dir);
		return;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL)
	{
		if (entry->d_name[0] == '.')
		{
			continue;
		}
		snprintf(b->path, sizeof(b->path), "%s/%s", directory, entry->d_name);
		struct stat st;
		if (stat(b->path, &st) != 0)
		{
			continue;
		}
		if (S_ISDIR(st.st_mode))
		{
			snprintf(b->nested, sizeof(b->nested), "%s%s/", prefix, entry->d_name);
			send_file_list_level(req, b->path, b->nested, url, depth + 1);
			continue;
		}
		snprintf(b->line, sizeof(b->line), "<tr><td><a href='%s?f=%s%s'>%s%s</a></td><td>%ld bájt</td></tr>",
		         url, prefix, entry->d_name, prefix, entry->d_name, (long)st.st_size);
		httpd_resp_sendstr_chunk(req, b->line);
	}
	free(b);
	closedir(dir);
}

static esp_err_t send_file_list(httpd_req_t *req, const char *directory, const char *prefix, const char *url)
{
	send_file_list_level(req, directory, prefix, url, 0);
	return ESP_OK;
}

static esp_err_t handle_root(httpd_req_t *req)
{
	char buffer[256];
	httpd_resp_set_type(req, "text/html; charset=utf-8");
	httpd_resp_sendstr_chunk(req, PAGE_HEAD);
	snprintf(buffer, sizeof(buffer), "<h1>ISOBUS Virtual Terminal</h1><p>Firmware: %s</p>"
	                                 "<p><a href='/board'>Kijelző és érintés beállítás (panel, tükrözés)</a></p>", s_config.firmware_version);
	httpd_resp_sendstr_chunk(req, buffer);
	httpd_resp_sendstr_chunk(req, PAGE_OTA);
	httpd_resp_sendstr_chunk(req, "<h2>Mentett és feltöltött object poolok</h2>"
	                              "<p>dump/ = a gépek által legutóbb feltöltött pool (hibakereséshez, PC-s előnézethez)</p><table>");
	send_file_list(req, s_config.storage_root, "", "/pool");
	httpd_resp_sendstr_chunk(req, "</table>");
	sdlog_status_t sd;
	sdlog_get_status(&sd);
	if (sd.mounted)
	{
		snprintf(buffer, sizeof(buffer), "<h2>Naplók (SD-kártya)</h2><p>Szabad hely: %llu MB, aktuális napló: %s</p><table>",
		         (unsigned long long)(sd.freeBytes >> 20), sd.currentLog);
		httpd_resp_sendstr_chunk(req, buffer);
		send_file_list(req, sdlog_directory(), "", "/log");
		httpd_resp_sendstr_chunk(req, "</table>");
	}
	else
	{
		httpd_resp_sendstr_chunk(req, "<h2>Naplók</h2><p>Nincs SD-kártya.</p>");
	}
	httpd_resp_sendstr_chunk(req, "</body></html>");
	return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t send_file_from(httpd_req_t *req, const char *root);

static esp_err_t handle_pool_download(httpd_req_t *req)
{
	return send_file_from(req, s_config.storage_root);
}

static esp_err_t handle_log_download(httpd_req_t *req)
{
	return send_file_from(req, sdlog_directory());
}

static esp_err_t send_file_from(httpd_req_t *req, const char *root)
{
	char query[200] = { 0 };
	char name[160] = { 0 };
	if ((httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) ||
	    (httpd_query_key_value(query, "f", name, sizeof(name)) != ESP_OK) ||
	    (strstr(name, "..") != NULL))
	{
		return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Hibás kérés");
	}
	char path[220];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	FILE *file = fopen(path, "rb");
	if (file == NULL)
	{
		return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Nincs ilyen fájl");
	}
	const bool text = (strstr(name, ".TXT") != NULL) || (strstr(name, ".txt") != NULL);
	httpd_resp_set_type(req, text ? "text/plain; charset=utf-8" : "application/octet-stream");
	const char *base = strrchr(name, '/');
	char disposition[200];
	snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s\"", base ? base + 1 : name);
	httpd_resp_set_hdr(req, "Content-Disposition", disposition);

	char chunk[2048];
	size_t read;
	while ((read = fread(chunk, 1, sizeof(chunk), file)) > 0)
	{
		if (httpd_resp_send_chunk(req, chunk, (ssize_t)read) != ESP_OK)
		{
			fclose(file);
			return ESP_FAIL;
		}
	}
	fclose(file);
	return httpd_resp_send_chunk(req, NULL, 0);
}

static void restart_task(void *arg)
{
	(void)arg;
	vTaskDelay(pdMS_TO_TICKS(1500));
	esp_restart();
}

static esp_err_t handle_update(httpd_req_t *req)
{
	const esp_partition_t *partition = esp_ota_get_next_update_partition(NULL);
	if (partition == NULL)
	{
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Nincs OTA partíció");
	}

	esp_ota_handle_t handle = 0;
	esp_err_t err = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &handle);
	if (err != ESP_OK)
	{
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA indítási hiba");
	}

	const int total = req->content_len;
	int received = 0;
	char *buffer = malloc(8192);
	if (buffer == NULL)
	{
		esp_ota_abort(handle);
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Nincs memória");
	}

	ESP_LOGI(TAG, "OTA indul, %d bájt -> %s", total, partition->label);
	while (received < total)
	{
		int chunk = httpd_req_recv(req, buffer, 8192);
		if (chunk == HTTPD_SOCK_ERR_TIMEOUT)
		{
			continue;
		}
		if (chunk <= 0)
		{
			free(buffer);
			esp_ota_abort(handle);
			s_status.ota_progress_percent = -1;
			return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Megszakadt feltöltés");
		}
		if (esp_ota_write(handle, buffer, chunk) != ESP_OK)
		{
			free(buffer);
			esp_ota_abort(handle);
			s_status.ota_progress_percent = -1;
			return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Írási hiba (nem megfelelő .bin?)");
		}
		received += chunk;
		s_status.ota_progress_percent = (total > 0) ? (int)((100LL * received) / total) : 0;
	}
	free(buffer);

	err = esp_ota_end(handle);
	if (err != ESP_OK)
	{
		s_status.ota_progress_percent = -1;
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
		                           (err == ESP_ERR_OTA_VALIDATE_FAILED) ? "Érvénytelen firmware (rossz chip / revízió?)" : "OTA lezárási hiba");
	}
	if (esp_ota_set_boot_partition(partition) != ESP_OK)
	{
		s_status.ota_progress_percent = -1;
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Boot partíció beállítási hiba");
	}
	httpd_resp_sendstr(req, "Sikeres frissítés, a terminál újraindul...");
	ESP_LOGI(TAG, "OTA kész, újraindítás");
	xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
	return ESP_OK;
}

static esp_err_t handle_status(httpd_req_t *req)
{
	char json[200];
	snprintf(json, sizeof(json), "{\"firmware\":\"%s\",\"ip\":\"%s\",\"ssid\":\"%s\"}", s_config.firmware_version, s_status.ip, s_status.ssid);
	httpd_resp_set_type(req, "application/json");
	return httpd_resp_sendstr(req, json);
}

/* Lapbeállítások hibakereséshez (pl. ha a kijelző sötét vagy az érintés tükrözött, a telefonról):
 *   /board                 állapot
 *   /board?panel=1|2       panel változat (újraindul)
 *   /board?touch=0..3      érintés tükrözés (1 = X, 2 = Y), azonnal */
static esp_err_t handle_board(httpd_req_t *req)
{
	char query[64] = { 0 };
	char value[8] = { 0 };
	bool restart = false;
	if (ESP_OK == httpd_req_get_url_query_str(req, query, sizeof(query)))
	{
		if ((ESP_OK == httpd_query_key_value(query, "panel", value, sizeof(value))) && (0 != vt_board_panel_variant()))
		{
			vt_board_set_panel_variant(atoi(value));
			restart = true;
		}
		if (ESP_OK == httpd_query_key_value(query, "touch", value, sizeof(value)))
		{
			vt_board_set_touch_flags(atoi(value));
		}
	}
	char page[1800];
	snprintf(page, sizeof(page),
	         "%s<h2>Lap: %s</h2><p>Panel változat: %d (1 = eredeti, 2 = 2026-os; 0 = nincs választás)</p>"
	         "<p>Érintés javítás: %d (1 = X tükrözés, 2 = Y tükrözés, 3 = mindkettő)</p>%s"
	         "<p><a href='/board?panel=1'>Panel 1</a> | <a href='/board?panel=2'>Panel 2</a> | "
	         "<a href='/board?touch=0'>Érintés 0</a> | <a href='/board?touch=1'>1</a> | <a href='/board?touch=2'>2</a> | "
	         "<a href='/board?touch=3'>3</a> | <a href='/'>Vissza</a></p></body></html>",
	         PAGE_HEAD, vt_board_name(), vt_board_panel_variant(), vt_board_touch_flags(),
	         restart ? "<p><b>Mentve, a terminál újraindul...</b></p>" : "");
	httpd_resp_set_type(req, "text/html");
	const esp_err_t result = httpd_resp_sendstr(req, page);
	if (restart)
	{
		xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
	}
	return result;
}

static void start_http_server(void)
{
	if (s_server != NULL)
	{
		return;
	}
	httpd_config_t config = HTTPD_DEFAULT_CONFIG();
	config.stack_size = 8192;
	config.recv_wait_timeout = 30;
	config.lru_purge_enable = true;
	if (httpd_start(&s_server, &config) != ESP_OK)
	{
		ESP_LOGE(TAG, "A webszerver nem indult el");
		return;
	}
	const httpd_uri_t root = { .uri = "/", .method = HTTP_GET, .handler = handle_root };
	const httpd_uri_t pool = { .uri = "/pool", .method = HTTP_GET, .handler = handle_pool_download };
	const httpd_uri_t update = { .uri = "/update", .method = HTTP_POST, .handler = handle_update };
	const httpd_uri_t status = { .uri = "/api/status", .method = HTTP_GET, .handler = handle_status };
	const httpd_uri_t log = { .uri = "/log", .method = HTTP_GET, .handler = handle_log_download };
	const httpd_uri_t board = { .uri = "/board", .method = HTTP_GET, .handler = handle_board };
	httpd_register_uri_handler(s_server, &root);
	httpd_register_uri_handler(s_server, &pool);
	httpd_register_uri_handler(s_server, &update);
	httpd_register_uri_handler(s_server, &status);
	httpd_register_uri_handler(s_server, &log);
	httpd_register_uri_handler(s_server, &board);
	ESP_LOGI(TAG, "Webszerver fut");
}

/* ---- Wi-Fi --------------------------------------------------------------------------- */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	if ((base == WIFI_EVENT) && (id == WIFI_EVENT_STA_START))
	{
		esp_wifi_connect();
	}
	else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_STA_DISCONNECTED))
	{
		s_status.connected = false;
		strcpy(s_status.ip, "-");
		esp_wifi_connect(); /* újrapróbálás */
	}
	else if ((base == IP_EVENT) && (id == IP_EVENT_STA_GOT_IP))
	{
		const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)data;
		snprintf(s_status.ip, sizeof(s_status.ip), IPSTR, IP2STR(&event->ip_info.ip));
		s_status.connected = true;
		ESP_LOGI(TAG, "Kapott IP: %s", s_status.ip);
		start_http_server();
	}
	else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_START))
	{
		s_status.connected = true;
		start_http_server();
	}
	else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_STACONNECTED))
	{
		ESP_LOGI(TAG, "Eszköz kapcsolódott a hozzáférési ponthoz (szabad belső RAM: %u B)",
		         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
	}
	else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_STADISCONNECTED))
	{
		ESP_LOGI(TAG, "Eszköz levált a hozzáférési pontról");
	}
}

static volatile bool s_init_done = false;
static bool s_netif_started = false;

/* Egyes ESP32-C6 társprocesszor firmware-ek (pl. a Guition JC8012 gyárié) kétszer küldik az AP/STA
 * indulás eseményt. A második a hálózati interfészt újra hozzáadná (lwip assert: "netif already
 * added" → újraindulás). Ez a kezelő az alapértelmezett (esp_netif) kezelő ELŐTT fut: ismételt
 * indulásnál előbb leállítja az interfészt, így az újraindítás szabályos lesz. */
static void on_start_guard(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	if ((WIFI_EVENT_AP_START == id) || (WIFI_EVENT_STA_START == id))
	{
		if (s_netif_started && (NULL != s_netif))
		{
			ESP_LOGW(TAG, "Ismételt Wi-Fi indulás esemény (társprocesszor), az interfész újraindul");
			esp_netif_action_stop(s_netif, base, id, data);
		}
		s_netif_started = true;
	}
	else if ((WIFI_EVENT_AP_STOP == id) || (WIFI_EVENT_STA_STOP == id))
	{
		s_netif_started = false;
	}
}

static void net_task(void *arg)
{
	(void)arg;
	esp_err_t err = esp_netif_init();
	if (err == ESP_OK)
	{
		err = esp_event_loop_create_default();
		if (err == ESP_ERR_INVALID_STATE)
		{
			err = ESP_OK; /* már létezik */
		}
	}
	if (err != ESP_OK)
	{
		ESP_LOGE(TAG, "Hálózati alap init hiba: %s", esp_err_to_name(err));
		s_init_done = true;
		vTaskDelete(NULL);
		return;
	}

	/* Az alapértelmezett kezelők előtt kell regisztrálni (a regisztráció sorrendjében futnak) */
	esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_start_guard, NULL);
	if (s_config.mode == NET_MODE_AP)
	{
		s_netif = esp_netif_create_default_wifi_ap();
	}
	else
	{
		s_netif = esp_netif_create_default_wifi_sta();
	}

	wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
	err = esp_wifi_init(&init);
	s_init_done = true;
	if (err != ESP_OK)
	{
		ESP_LOGE(TAG, "Wi-Fi init hiba (ESP32-C6 társprocesszor?): %s", esp_err_to_name(err));
		vTaskDelete(NULL);
		return;
	}
	esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
	esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);

	wifi_config_t wifi;
	memset(&wifi, 0, sizeof(wifi));

	if (s_config.mode == NET_MODE_AP)
	{
		uint8_t mac[6] = { 0 };
		esp_read_mac(mac, ESP_MAC_BASE);
		snprintf(s_status.ssid, sizeof(s_status.ssid), "ISOBUS-VT-%02X%02X", mac[4], mac[5]);
		copy_text((char *)wifi.ap.ssid, sizeof(wifi.ap.ssid), s_status.ssid);
		wifi.ap.ssid_len = (uint8_t)strlen(s_status.ssid);
		copy_text((char *)wifi.ap.password, sizeof(wifi.ap.password), s_config.ap_password);
		wifi.ap.channel = 6;
		wifi.ap.max_connection = 4;
		wifi.ap.authmode = (strlen(s_config.ap_password) >= 8) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
		strcpy(s_status.ip, "192.168.4.1");
		esp_wifi_set_mode(WIFI_MODE_AP);
		esp_wifi_set_config(WIFI_IF_AP, &wifi);
	}
	else
	{
		copy_text(s_status.ssid, sizeof(s_status.ssid), s_config.sta_ssid);
		copy_text((char *)wifi.sta.ssid, sizeof(wifi.sta.ssid), s_config.sta_ssid);
		copy_text((char *)wifi.sta.password, sizeof(wifi.sta.password), s_config.sta_password);
		strcpy(s_status.ip, "-");
		esp_wifi_set_mode(WIFI_MODE_STA);
		esp_wifi_set_config(WIFI_IF_STA, &wifi);
	}

	err = esp_wifi_start();
	if (err != ESP_OK)
	{
		ESP_LOGE(TAG, "Wi-Fi indítási hiba: %s", esp_err_to_name(err));
	}
	else
	{
		s_status.running = true;
		ESP_LOGI(TAG, "Wi-Fi fut: %s", s_status.ssid);
	}
	vTaskDelete(NULL);
}

void net_start(const net_config_t *config)
{
	s_config = *config;
	s_status.mode = config->mode;
	strcpy(s_status.ip, "-");
	if (config->mode == NET_MODE_OFF)
	{
		s_init_done = true;
		return;
	}
	if ((config->mode == NET_MODE_STA) && (config->sta_ssid[0] == '\0'))
	{
		ESP_LOGW(TAG, "Nincs megadva hálózat név, a Wi-Fi nem indul");
		s_init_done = true;
		return;
	}
	/* Külön taskban, hogy a C6 indulása ne késleltesse a kijelzőt és az ISOBUS-t */
	xTaskCreate(net_task, "net_start", 6144, NULL, 3, NULL);
}

bool net_wait_init_done(uint32_t timeout_ms)
{
	uint32_t waited = 0;
	while (!s_init_done && (waited < timeout_ms))
	{
		vTaskDelay(pdMS_TO_TICKS(20));
		waited += 20;
	}
	if (!s_init_done)
	{
		ESP_LOGW(TAG, "A Wi-Fi társprocesszor nem indult el %u ms alatt", (unsigned)timeout_ms);
	}
	return s_init_done;
}

void net_get_status(net_status_t *status)
{
	*status = s_status;
}
