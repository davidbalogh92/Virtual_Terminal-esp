/* Naplózás SD-kártyára – csak ESP (lásd sdlog_esp.c) */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	bool mounted;
	bool logEnabled;
	bool canEnabled;
	uint64_t totalBytes;
	uint64_t freeBytes;
	uint32_t dropped; ///< Eldobott bájtok (tele volt a puffer)
	char currentLog[24];
	bool formatting; ///< Formázás folyamatban
	char formatMessage[96]; ///< Az utolsó formázás eredménye
} sdlog_status_t;

/// A kártya csatolása és a naplózás indítása; false, ha nincs kártya
bool sdlog_init(bool logEnabled, bool canTraceEnabled);

void sdlog_set_enabled(bool logEnabled, bool canTraceEnabled);
void sdlog_get_status(sdlog_status_t *status);

/// Egy CAN keret naplózása (ha a CAN napló be van kapcsolva); bármely taskból hívható
void sdlog_can_frame(bool transmitted, uint32_t identifier, bool extended, const uint8_t *data, uint8_t length);

/// A naplófájlok könyvtára a kártyán ("/sdcard/log")
const char *sdlog_directory(void);

/// A kártya FAT32-re formázása a háttérben (minden adat törlődik); false, ha nem indítható
bool sdlog_format_start(void);

/// A régi naplófájlok törlése (az aktuális indításé marad); a törölt fájlok száma
int sdlog_delete_all(void);

#ifdef __cplusplus
}
#endif
