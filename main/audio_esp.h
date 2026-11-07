/* Hangjelzés a lap hangszóróján – csak ESP (lásd audio_esp.c) */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// A codec és a hang task indítása (indulás után egyszer)
bool audio_init(void);

/// Sípolás sorba tétele: activations db (0 = a futó leállítása); nem blokkol
void audio_signal(uint8_t activations, uint16_t frequency, uint16_t onMs, uint16_t offMs, uint8_t volumePercent);

/// A terminál hangereje (0..100)
void audio_set_master_volume(uint8_t percent);

#ifdef __cplusplus
}
#endif
