// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AGENT_CAM_THUMB_W 88
#define AGENT_CAM_THUMB_H 88

/* Capture a single JPEG snapshot from the ESP-Mosaico Left-slot DVP Camera Module.
 * Allocates the returned JPEG buffer (caller must free via agent_cam_free_jpeg()).
 * If out_thumb_rgb565 is non-NULL (size AGENT_CAM_THUMB_W * AGENT_CAM_THUMB_H),
 * fills an upright 88x88 RGB565 thumbnail of the recognized scene and sets *out_has_thumb = true.
 * On failure, writes a human-readable diagnostic reason into out_err (if provided) and returns false. */
bool agent_cam_capture_jpeg(uint8_t **out_jpeg, size_t *out_len,
                            uint16_t *out_thumb_rgb565, bool *out_has_thumb,
                            char *out_err, size_t out_err_cap, bool is_en);
void agent_cam_free_jpeg(uint8_t *jpeg);

/* Lightweight non-intrusive I2C1 probe at boot to log whether a camera subboard is seated. */
bool agent_cam_probe_i2c(void);

#ifdef __cplusplus
}
#endif
