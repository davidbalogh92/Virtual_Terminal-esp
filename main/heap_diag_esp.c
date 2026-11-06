// Belső RAM védelem és diagnosztika.
//
// 1) FreeRTOS mutexek a PSRAM-ba: a std::mutex / newlib zárak első használatkor egy FreeRTOS
//    mutexet hoznak létre (~90 B), ami mindig a kevés belső RAM-ba kerül. Nagy pool (1800+
//    objektum) feldolgozásakor ezek elfogyasztották a belső RAM-ot (148 KB -> 2 KB), és a
//    következő zár létrehozása abort()-tal leállt. A linker --wrap kapcsolóval a mutex
//    létrehozást átirányítjuk: indulás után (heap_diag_enable_psram_mutexes) a taskokból
//    kért mutexek a PSRAM-ba kerülnek (statikus FreeRTOS mutex, PSRAM pufferrel).
//    Megszakításból és az indulás alatt (meghajtók) marad a belső RAM.
//
// 2) Számlálók: hány mutex jött létre, és a belső RAM-ba kerülő foglalások méret szerint
//    (CONFIG_HEAP_USE_HOOKS) – a soros naplóban látszik, mi fogyasztja a belső RAM-ot.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "heap_diag_esp.h"

#define PSRAM_MUTEX_MAGIC 0x56544D58u // "VTMX"

typedef struct
{
	uint32_t magic;
	uint32_t reserved;
	StaticQueue_t queue;
} psram_mutex_t;

static volatile bool s_psramMutexes = false;
static volatile uint32_t s_mutexInternal = 0;
static volatile uint32_t s_mutexPsram = 0;
static volatile uint32_t s_mutexPsramDeleted = 0;

QueueHandle_t __real_xQueueCreateMutex(const uint8_t ucQueueType);
void __real_vQueueDelete(QueueHandle_t xQueue);

void heap_diag_enable_psram_mutexes(void)
{
	s_psramMutexes = true;
}

QueueHandle_t __wrap_xQueueCreateMutex(const uint8_t ucQueueType)
{
	if (s_psramMutexes && !xPortInIsrContext() && (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING))
	{
		psram_mutex_t *block = (psram_mutex_t *)heap_caps_calloc(1, sizeof(psram_mutex_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
		if (NULL != block)
		{
			QueueHandle_t handle = xQueueCreateMutexStatic(ucQueueType, &block->queue);
			if (NULL != handle)
			{
				block->magic = PSRAM_MUTEX_MAGIC;
				s_mutexPsram++;
				return handle;
			}
			heap_caps_free(block);
		}
	}
	s_mutexInternal++;
	return __real_xQueueCreateMutex(ucQueueType);
}

void __wrap_vQueueDelete(QueueHandle_t xQueue)
{
	psram_mutex_t *block = NULL;
	if ((NULL != xQueue) && esp_ptr_external_ram(xQueue))
	{
		psram_mutex_t *candidate = (psram_mutex_t *)((uint8_t *)xQueue - offsetof(psram_mutex_t, queue));
		if (esp_ptr_external_ram(candidate) && (PSRAM_MUTEX_MAGIC == candidate->magic) && ((void *)&candidate->queue == (void *)xQueue))
		{
			block = candidate;
		}
	}
	__real_vQueueDelete(xQueue);
	if (NULL != block)
	{
		block->magic = 0;
		heap_caps_free(block);
		s_mutexPsramDeleted++;
	}
}

// ---- Belső RAM foglalások méret szerint ---------------------------------------------
#define BUCKET_COUNT 6
static volatile uint32_t s_internalAllocs[BUCKET_COUNT];
static const char *const BUCKET_NAMES[BUCKET_COUNT] = { "<=32", "<=64", "<=128", "<=256", "<=1K", ">1K" };

#if CONFIG_HEAP_USE_HOOKS
void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
	(void)caps;
	if (!esp_ptr_internal(ptr))
	{
		return;
	}
	unsigned bucket = (size <= 32) ? 0 : (size <= 64) ? 1 : (size <= 128) ? 2 : (size <= 256) ? 3 : (size <= 1024) ? 4 : 5;
	s_internalAllocs[bucket]++;
}

void esp_heap_trace_free_hook(void *ptr)
{
	(void)ptr;
}
#endif

void heap_diag_format(char *buffer, size_t bufferSize)
{
	int written = snprintf(buffer, bufferSize, "mutex: belső %u, PSRAM %u (törölve %u); belső foglalások:",
	                       (unsigned)s_mutexInternal, (unsigned)s_mutexPsram, (unsigned)s_mutexPsramDeleted);
	for (unsigned i = 0; (i < BUCKET_COUNT) && (written > 0) && ((size_t)written < bufferSize); i++)
	{
		written += snprintf(buffer + written, bufferSize - (size_t)written, " %s:%u", BUCKET_NAMES[i], (unsigned)s_internalAllocs[i]);
	}
}
