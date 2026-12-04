// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize shared I2C handle, release unused board-manager I2S0, and allocate PSRAM WAV buffer. */
bool agent_audio_init(void);
void agent_audio_shutdown(void);

/* Half-duplex 16 kHz mono WAV recording (ES8311 ADC on I2S0 RX). */
bool agent_audio_record_start(void);
/* Reads ~16 ms of mic audio, appends PCM16 to PSRAM WAV buffer, returns false if buffer full or error. */
bool agent_audio_record_step(float *out_level_01);
/* Closes RX channel, writes 44-byte WAV header, returns total WAV size in bytes (0 if too short). */
size_t agent_audio_record_stop(const uint8_t **out_wav_ptr);

/* Half-duplex 24 kHz mono PCM16 speaker playback (ES8311 DAC on I2S0 TX + PA GPIO45). */
void agent_audio_set_volume(uint8_t volume_0_100);
bool agent_audio_play_start(void);
bool agent_audio_play_pcm_mono(const int16_t *samples, size_t sample_count, float *out_level_01);
void agent_audio_play_stop(void);

#ifdef __cplusplus
}
#endif
