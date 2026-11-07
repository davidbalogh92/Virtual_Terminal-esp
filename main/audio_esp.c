/* Hangjelzés a lap hangszóróján (ES8311 codec, a Waveshare BSP-n keresztül).
 *
 * A VT Control Audio Signal parancs: N db sípolás adott frekvenciával, be- és kikapcsolt idővel.
 * Saját task szólaltatja meg 10 ms-os blokkokban, így egy új parancs (vagy a leállítás) azonnal
 * félbeszakítja a futót. A CAN oldal csak sorba tesz egy parancsot, sosem vár. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "audio_esp.h"
#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define SAMPLE_RATE 16000
#define CHANNELS 2
#define BLOCK_MS 10
#define BLOCK_FRAMES (SAMPLE_RATE * BLOCK_MS / 1000)
#define MIN_FREQUENCY_HZ 50
#define MAX_FREQUENCY_HZ 7000 /* a mintavételi frekvencia fele alatt */
#define MAX_ACTIVATIONS 50

typedef struct
{
	uint8_t activations;
	uint16_t frequency;
	uint16_t onMs;
	uint16_t offMs;
	uint8_t volume;
} audio_command_t;

static esp_codec_dev_handle_t s_speaker = NULL;
static QueueHandle_t s_queue = NULL;
static volatile uint8_t s_master = 80;
static int16_t *s_block = NULL;

static bool next_command(audio_command_t *command, TickType_t wait)
{
	return pdTRUE == xQueueReceive(s_queue, command, wait);
}

/* Egy szakasz (hang vagy csend) lejátszása. true, ha új parancs érkezett közben (*command felülírva). */
static bool play_segment(audio_command_t *command, uint32_t durationMs, float frequency, float amplitude, float *phase)
{
	const float step = 2.0f * (float)M_PI * frequency / (float)SAMPLE_RATE;
	uint32_t remaining = durationMs;
	while (remaining > 0)
	{
		const uint32_t chunkMs = (remaining < BLOCK_MS) ? remaining : BLOCK_MS;
		const uint32_t frames = (SAMPLE_RATE * chunkMs) / 1000u;
		for (uint32_t i = 0; i < frames; i++)
		{
			int16_t sample = 0;
			if (amplitude > 0.0f)
			{
				/* Szinusz, enyhén "négyszögesítve": hangosabb, jobban hallható a fülkében */
				float value = sinf(*phase) * 1.6f;
				value = (value > 1.0f) ? 1.0f : ((value < -1.0f) ? -1.0f : value);
				sample = (int16_t)(value * amplitude);
				*phase += step;
				if (*phase > (2.0f * (float)M_PI))
				{
					*phase -= 2.0f * (float)M_PI;
				}
			}
			s_block[2 * i] = sample;
			s_block[(2 * i) + 1] = sample;
		}
		esp_codec_dev_write(s_speaker, s_block, (int)(frames * CHANNELS * sizeof(int16_t)));
		remaining -= chunkMs;
		if (next_command(command, 0))
		{
			return true;
		}
	}
	return false;
}

static void audio_task(void *arg)
{
	(void)arg;
	audio_command_t command;
	bool have = false;
	for (;;)
	{
		if (!have)
		{
			next_command(&command, portMAX_DELAY);
		}
		have = false;
		if (0 == command.activations)
		{
			continue;
		}
		esp_codec_dev_set_out_vol(s_speaker, s_master);
		const uint8_t activations = (command.activations > MAX_ACTIVATIONS) ? MAX_ACTIVATIONS : command.activations;
		float frequency = (float)command.frequency;
		frequency = (frequency < MIN_FREQUENCY_HZ) ? MIN_FREQUENCY_HZ : ((frequency > MAX_FREQUENCY_HZ) ? MAX_FREQUENCY_HZ : frequency);
		const float amplitude = 30000.0f * (float)((command.volume > 100) ? 100 : command.volume) / 100.0f;
		const uint16_t onMs = (0 == command.onMs) ? 100 : command.onMs;
		const uint16_t offMs = command.offMs;
		float phase = 0.0f;
		for (uint8_t i = 0; (i < activations) && !have; i++)
		{
			have = play_segment(&command, onMs, frequency, amplitude, &phase);
			if (!have && ((i + 1) < activations) && (offMs > 0))
			{
				have = play_segment(&command, offMs, frequency, 0.0f, &phase);
			}
		}
		if (!have)
		{
			/* rövid csend a végén, hogy a DMA puffer kiürüljön és ne kattanjon */
			have = play_segment(&command, 30, frequency, 0.0f, &phase);
		}
	}
}

bool audio_init(void)
{
	if (NULL != s_speaker)
	{
		return true;
	}
	s_speaker = bsp_audio_codec_speaker_init();
	if (NULL == s_speaker)
	{
		ESP_LOGE(TAG, "A hangszóró codec nem indult el");
		return false;
	}
	esp_codec_dev_sample_info_t info = {
		.sample_rate = SAMPLE_RATE,
		.channel = CHANNELS,
		.bits_per_sample = 16,
	};
	if (ESP_CODEC_DEV_OK != esp_codec_dev_open(s_speaker, &info))
	{
		ESP_LOGE(TAG, "A hangszóró codec megnyitása sikertelen");
		s_speaker = NULL;
		return false;
	}
	esp_codec_dev_set_out_vol(s_speaker, s_master);
	s_block = heap_caps_malloc(BLOCK_FRAMES * CHANNELS * sizeof(int16_t), MALLOC_CAP_DEFAULT);
	s_queue = xQueueCreate(4, sizeof(audio_command_t));
	if ((NULL == s_block) || (NULL == s_queue) ||
	    (pdPASS != xTaskCreatePinnedToCore(audio_task, "audio", 4096, NULL, 4, NULL, 0)))
	{
		ESP_LOGE(TAG, "A hang task nem indult el");
		return false;
	}
	ESP_LOGI(TAG, "Hangjelzés kész");
	return true;
}

void audio_signal(uint8_t activations, uint16_t frequency, uint16_t onMs, uint16_t offMs, uint8_t volumePercent)
{
	if (NULL == s_queue)
	{
		return;
	}
	audio_command_t command = {
		.activations = activations,
		.frequency = frequency,
		.onMs = onMs,
		.offMs = offMs,
		.volume = volumePercent,
	};
	if (pdTRUE != xQueueSend(s_queue, &command, 0))
	{
		/* tele a sor: a legrégebbit eldobjuk, az új parancs a fontosabb */
		audio_command_t dropped;
		xQueueReceive(s_queue, &dropped, 0);
		xQueueSend(s_queue, &command, 0);
	}
}

void audio_set_master_volume(uint8_t percent)
{
	s_master = (percent > 100) ? 100 : percent;
}
