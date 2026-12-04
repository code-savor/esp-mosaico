// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../../app_game/include/app_game.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AGENT_VIEW_THUMB_W 88
#define AGENT_VIEW_THUMB_H 88

/**
 * Store or clear the latest captured RGB565 camera scene thumbnail (88x88) for on-screen display.
 */
void agent_view_set_photo_thumb(const uint16_t *rgb565, int w, int h);
void agent_view_clear_photo_thumb(void);

/**
 * Render the active Mo Agent screen (Main / Setup / Quick Settings).
 * Writes computed max_scroll_y for the transcript pane if out_max_scroll is non-NULL.
 */
void agent_view_render(const app_game_snapshot_t *snap, int width, int height,
                       int32_t *out_max_scroll);

#ifdef __cplusplus
}
#endif
