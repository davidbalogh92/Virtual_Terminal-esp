// Belső RAM védelem (FreeRTOS mutexek a PSRAM-ba) és diagnosztikai számlálók – csak ESP.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Indulás végén hívandó: ettől kezdve a taskokból létrehozott mutexek a PSRAM-ba kerülnek
void heap_diag_enable_psram_mutexes(void);

/// Egysoros összefoglaló a mutex és belső RAM foglalás számlálókról
void heap_diag_format(char *buffer, size_t bufferSize);

#ifdef __cplusplus
}
#endif
