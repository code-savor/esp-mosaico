// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include "../../app_game/include/dice_game.h"

enum {
    DICE_VIEW_GRID = 56,
    DICE_VIEW_PIXEL_SCALE = 3,
    DICE_VIEW_MAX_SPARKS = 28,
};

typedef struct {
    float x;
    float y;
    float vx;
    float vy;
    uint8_t life;
    uint8_t max_life;
    uint8_t color_id;
} dice_spark_t;

typedef struct {
    uint32_t last_result_seq;
    uint32_t last_wall_hit_seq;
    uint32_t last_flip_seq;
    int32_t flash_ticks;
    uint8_t last_face;
    /* Scratch buffer for 56x56 chunky pixel-art 3D cube rasterizer (heap/state owned, not stack). */
    uint8_t pixel_buf[DICE_VIEW_GRID * DICE_VIEW_GRID];
    dice_spark_t sparks[DICE_VIEW_MAX_SPARKS];
} dice_view_state_t;

void dice_view_reset(dice_view_state_t *view);
void dice_view_step(dice_view_state_t *view, const dice_snapshot_t *snap);
void dice_view_render(dice_view_state_t *view, const dice_snapshot_t *snap,
                      const app_dice_layout_t *layout, int width, int height);
void dice_view_draw_preview_cube(dice_view_state_t *view, int cx, int cy,
                                 float rx, float ry, float rz, float bounce, int scale);
