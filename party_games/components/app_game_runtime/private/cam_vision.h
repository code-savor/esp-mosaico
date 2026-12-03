// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../app_game/include/cam_rps_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the background camera + ESP-DL hand-gesture subsystem (idempotent). */
void cam_vision_init(void);

/** Stop camera streaming and release worker resources. */
void cam_vision_shutdown(void);

/** Enable or pause active DVP capture + AI inference (true only in Camera RPS mode). */
void cam_vision_set_active(bool active);

/** Non-blocking poll from the 30 Hz game loop: copies latest AI reading and optional RGB565 preview.
 * Returns true if a valid live RGB565 frame was copied into preview_dst (expected 160x160 uint16_t). */
bool cam_vision_poll(cam_vision_reading_t *out_reading,
                     uint16_t *preview_dst, size_t preview_pixels);

#ifdef __cplusplus
}
#endif
