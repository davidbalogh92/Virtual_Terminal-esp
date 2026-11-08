/* Naplózás SD-kártyára (csak ESP).
 *
 *  - A rendszernapló (minden ESP_LOG sor, az AgIsoStack üzenetei is) a soros port mellett egy PSRAM-beli
 *    gyűrűpufferbe is kerül; egy alacsony prioritású task 2 mp-enként kiírja a kártyára:
 *    /sdcard/log/LOGnnnnn.TXT (minden indításkor új fájl, 2 MB-onként folytatás új sorszámmal).
 *  - Opcionálisan a CAN forgalom is (CANnnnnn.TXT, candump-szerű sorok), hibakereséshez.
 *  - Ha kevés a hely vagy túl sok a fájl, a legrégebbiek törlődnek.
 *  - A naplósor a hívó taskban csak a pufferbe másolódik (spinlock alatt, rövid); a lassú kártyaírás
 *    a saját taskban történik, így semmit nem lassít.
 *  - Valós idő nincs (a lapon nincs beállított óra), a sorokban az indulás óta eltelt idő látszik. */
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sdlog_esp.h"

static const char *TAG = "sdlog";

#ifndef BSP_SD_MOUNT_POINT
#define BSP_SD_MOUNT_POINT "/sdcard"
#endif

#define LOG_DIRECTORY BSP_SD_MOUNT_POINT "/log"
#define LOG_RING_SIZE (128u * 1024u)
#define CAN_RING_SIZE (256u * 1024u)
#define WRITE_CHUNK (16u * 1024u)
#define FLUSH_INTERVAL_MS 2000u
#define MAX_FILE_BYTES (2u * 1024u * 1024u)
#define MAX_FILES 60u
#define MIN_FREE_BYTES (64ull * 1024ull * 1024ull)
#define LINE_MAX_BYTES 320

typedef struct
{
	uint8_t *data;
	uint32_t size;
	uint32_t head; /* írás */
	uint32_t tail; /* olvasás */
	uint32_t dropped;
} ring_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static ring_t s_logRing;
static ring_t s_canRing;
static vprintf_like_t s_originalVprintf = NULL;
static volatile bool s_mounted = false;
static volatile bool s_logEnabled = false;
static volatile bool s_canEnabled = false;
static uint32_t s_fileIndex = 0;
static uint32_t s_logPart = 0;
static uint32_t s_canPart = 0;
static uint32_t s_logBytes = 0;
static uint32_t s_canBytes = 0;
static char s_logName[24];
static char s_canName[24];
static uint8_t *s_chunk = NULL;

/* ---- gyűrűpuffer ------------------------------------------------------------------ */

static uint32_t ring_used(const ring_t *ring)
{
	return (ring->head - ring->tail + ring->size) % ring->size;
}

static void ring_write(ring_t *ring, const char *data, uint32_t length)
{
	if ((NULL == ring->data) || (0 == length))
	{
		return;
	}
	portENTER_CRITICAL_SAFE(&s_lock);
	const uint32_t space = ring->size - 1u - ring_used(ring);
	if (length > space)
	{
		ring->dropped += length;
	}
	else
	{
		for (uint32_t i = 0; i < length; i++)
		{
			ring->data[ring->head] = (uint8_t)data[i];
			ring->head = (ring->head + 1u) % ring->size;
		}
	}
	portEXIT_CRITICAL_SAFE(&s_lock);
}

static uint32_t ring_read(ring_t *ring, uint8_t *out, uint32_t maximum)
{
	portENTER_CRITICAL_SAFE(&s_lock);
	uint32_t count = ring_used(ring);
	if (count > maximum)
	{
		count = maximum;
	}
	for (uint32_t i = 0; i < count; i++)
	{
		out[i] = ring->data[ring->tail];
		ring->tail = (ring->tail + 1u) % ring->size;
	}
	portEXIT_CRITICAL_SAFE(&s_lock);
	return count;
}

/* ---- ESP_LOG átirányítás ----------------------------------------------------------- */

static int log_vprintf(const char *format, va_list args)
{
	char line[LINE_MAX_BYTES];
	int length = vsnprintf(line, sizeof(line), format, args);
	if (length < 0)
	{
		return length;
	}
	if (length >= (int)sizeof(line))
	{
		length = (int)sizeof(line) - 1;
	}
	/* soros port: változatlanul */
	fwrite(line, 1, (size_t)length, stdout);

	if (s_logEnabled && s_mounted)
	{
		/* színkódok (ESC[..m) nélkül a fájlba */
		char clean[LINE_MAX_BYTES];
		int n = 0;
		for (int i = 0; i < length; i++)
		{
			if ('\033' == line[i])
			{
				while ((i < length) && ('m' != line[i]))
				{
					i++;
				}
				continue;
			}
			clean[n++] = line[i];
		}
		ring_write(&s_logRing, clean, (uint32_t)n);
	}
	return length;
}

/* ---- CAN forgalom ------------------------------------------------------------------- */

void sdlog_can_frame(bool transmitted, uint32_t identifier, bool extended, const uint8_t *data, uint8_t length)
{
	if (!s_canEnabled || !s_mounted)
	{
		return;
	}
	char line[64];
	const int64_t us = esp_timer_get_time();
	int n = snprintf(line, sizeof(line), "%lu.%03lu %s %0*lX [%u]", (unsigned long)(us / 1000000), (unsigned long)((us / 1000) % 1000), transmitted ? "TX" : "RX",
	                 extended ? 8 : 3, (unsigned long)identifier, (unsigned)length);
	for (uint8_t i = 0; (i < length) && (i < 8) && (n < (int)sizeof(line) - 4); i++)
	{
		n += snprintf(line + n, sizeof(line) - (size_t)n, " %02X", data[i]);
	}
	line[n++] = '\n';
	ring_write(&s_canRing, line, (uint32_t)n);
}

/* ---- fájlok -------------------------------------------------------------------------- */

static bool parse_index(const char *name, const char *prefix, uint32_t *index)
{
	const size_t prefixLength = strlen(prefix);
	if ((0 != strncasecmp(name, prefix, prefixLength)) || (strlen(name) < (prefixLength + 9)))
	{
		return false;
	}
	char *end = NULL;
	const unsigned long value = strtoul(name + prefixLength, &end, 10);
	if ((NULL == end) || ('_' != *end && '.' != *end))
	{
		return false;
	}
	*index = (uint32_t)value;
	return true;
}

/* A legrégebbi fájlok törlése, ha túl sok van vagy kevés a hely */
static void cleanup_old_files(void)
{
	for (int round = 0; round < 20; round++)
	{
		uint64_t total = 0;
		uint64_t freeBytes = 0;
		esp_vfs_fat_info(BSP_SD_MOUNT_POINT, &total, &freeBytes);

		DIR *dir = opendir(LOG_DIRECTORY);
		if (NULL == dir)
		{
			return;
		}
		uint32_t count = 0;
		uint32_t oldest = UINT32_MAX;
		char oldestName[64] = { 0 };
		struct dirent *entry;
		while (NULL != (entry = readdir(dir)))
		{
			uint32_t index = 0;
			if (parse_index(entry->d_name, "LOG", &index) || parse_index(entry->d_name, "CAN", &index))
			{
				count++;
				if ((index < oldest) && (index != s_fileIndex))
				{
					oldest = index;
					strncpy(oldestName, entry->d_name, sizeof(oldestName) - 1);
				}
			}
		}
		closedir(dir);
		if (((count <= MAX_FILES) && (freeBytes >= MIN_FREE_BYTES)) || ('\0' == oldestName[0]))
		{
			return;
		}
		char path[96];
		snprintf(path, sizeof(path), LOG_DIRECTORY "/%s", oldestName);
		unlink(path);
	}
}

static uint32_t next_file_index(void)
{
	uint32_t highest = 0;
	DIR *dir = opendir(LOG_DIRECTORY);
	if (NULL != dir)
	{
		struct dirent *entry;
		while (NULL != (entry = readdir(dir)))
		{
			uint32_t index = 0;
			if ((parse_index(entry->d_name, "LOG", &index) || parse_index(entry->d_name, "CAN", &index)) && (index > highest))
			{
				highest = index;
			}
		}
		closedir(dir);
	}
	return highest + 1u;
}

static void make_name(char *out, size_t size, const char *prefix, uint32_t part)
{
	snprintf(out, size, "%s%05lu_%u.TXT", prefix, (unsigned long)(s_fileIndex % 100000u), (unsigned)part);
}

static bool flush_ring(ring_t *ring, char *name, size_t nameSize, const char *prefix, uint32_t *part, uint32_t *bytes)
{
	bool wrote = false;
	for (;;)
	{
		const uint32_t count = ring_read(ring, s_chunk, WRITE_CHUNK);
		if (0 == count)
		{
			break;
		}
		if (*bytes >= MAX_FILE_BYTES)
		{
			(*part)++;
			*bytes = 0;
			make_name(name, nameSize, prefix, *part);
		}
		char path[96];
		snprintf(path, sizeof(path), LOG_DIRECTORY "/%s", name);
		FILE *file = fopen(path, "ab");
		if (NULL == file)
		{
			ESP_LOGE(TAG, "A kártya nem írható (%s), a naplózás leáll", path);
			s_mounted = false;
			return false;
		}
		fwrite(s_chunk, 1, count, file);
		fclose(file);
		*bytes += count;
		wrote = true;
	}
	return wrote;
}

static void sdlog_task(void *arg)
{
	(void)arg;
	uint32_t lastCleanup = 0;
	for (;;)
	{
		vTaskDelay(pdMS_TO_TICKS(FLUSH_INTERVAL_MS));
		if (!s_mounted)
		{
			continue;
		}
		const bool wrote = flush_ring(&s_logRing, s_logName, sizeof(s_logName), "LOG", &s_logPart, &s_logBytes) |
		                   flush_ring(&s_canRing, s_canName, sizeof(s_canName), "CAN", &s_canPart, &s_canBytes);
		const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
		if (wrote && ((now - lastCleanup) > 60000u))
		{
			cleanup_old_files();
			lastCleanup = now;
		}
	}
}

/* ---- nyilvános függvények ----------------------------------------------------------- */

bool sdlog_init(bool logEnabled, bool canTraceEnabled)
{
	s_logEnabled = logEnabled;
	s_canEnabled = canTraceEnabled;

	if (ESP_OK != bsp_sdcard_mount())
	{
		ESP_LOGW(TAG, "Nincs SD-kártya (vagy nem olvasható), nincs kártyás naplózás");
		return false;
	}
	mkdir(LOG_DIRECTORY, 0775);

	s_logRing.data = heap_caps_malloc(LOG_RING_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_logRing.size = LOG_RING_SIZE;
	s_canRing.data = heap_caps_malloc(CAN_RING_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_canRing.size = CAN_RING_SIZE;
	s_chunk = heap_caps_malloc(WRITE_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if ((NULL == s_logRing.data) || (NULL == s_canRing.data) || (NULL == s_chunk))
	{
		ESP_LOGE(TAG, "Nincs memória a naplópufferhez");
		return false;
	}

	s_fileIndex = next_file_index();
	make_name(s_logName, sizeof(s_logName), "LOG", 0);
	make_name(s_canName, sizeof(s_canName), "CAN", 0);
	s_mounted = true;
	cleanup_old_files();

	if (pdPASS != xTaskCreatePinnedToCore(sdlog_task, "sdlog", 4096, NULL, 2, NULL, 0))
	{
		s_mounted = false;
		return false;
	}
	s_originalVprintf = esp_log_set_vprintf(log_vprintf);

	uint64_t total = 0;
	uint64_t freeBytes = 0;
	esp_vfs_fat_info(BSP_SD_MOUNT_POINT, &total, &freeBytes);
	ESP_LOGI(TAG, "SD-kártya: %llu MB, szabad %llu MB; napló: %s", (unsigned long long)(total >> 20), (unsigned long long)(freeBytes >> 20), s_logName);
	return true;
}

void sdlog_set_enabled(bool logEnabled, bool canTraceEnabled)
{
	s_logEnabled = logEnabled;
	s_canEnabled = canTraceEnabled;
}

void sdlog_get_status(sdlog_status_t *status)
{
	memset(status, 0, sizeof(*status));
	status->mounted = s_mounted;
	status->logEnabled = s_logEnabled;
	status->canEnabled = s_canEnabled;
	status->dropped = s_logRing.dropped + s_canRing.dropped;
	if (s_mounted)
	{
		esp_vfs_fat_info(BSP_SD_MOUNT_POINT, &status->totalBytes, &status->freeBytes);
		strncpy(status->currentLog, s_logName, sizeof(status->currentLog) - 1);
	}
}

const char *sdlog_directory(void)
{
	return LOG_DIRECTORY;
}

int sdlog_delete_all(void)
{
	if (!s_mounted)
	{
		return 0;
	}
	int deleted = 0;
	DIR *dir = opendir(LOG_DIRECTORY);
	if (NULL == dir)
	{
		return 0;
	}
	struct dirent *entry;
	while (NULL != (entry = readdir(dir)))
	{
		uint32_t index = 0;
		if ((parse_index(entry->d_name, "LOG", &index) || parse_index(entry->d_name, "CAN", &index)) && (index != s_fileIndex))
		{
			char path[96];
			snprintf(path, sizeof(path), LOG_DIRECTORY "/%s", entry->d_name);
			if (0 == unlink(path))
			{
				deleted++;
			}
		}
	}
	closedir(dir);
	return deleted;
}
