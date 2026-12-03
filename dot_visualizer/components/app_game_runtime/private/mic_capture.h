// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../../app_game/include/app_game.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool ready;
    uint32_t frame_seq;
    float rms;
    float bands[VIZ_BAND_COUNT];
} mic_spectrum_reading_t;

bool mic_capture_init(void);
void mic_capture_shutdown(void);
void mic_capture_poll(mic_spectrum_reading_t *out_reading);

#ifdef __cplusplus
}
#endif
