// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include "../../app_game/include/bottle_game.h"

#define BOTTLE_GRID_SIZE 76
#define BOTTLE_MAX_SPARKS 28

typedef struct {
    float x, y, vx, vy;
    float life, max_life;
    uint8_t color_kind; /* 0=gold, 1=red, 2=cyan, 3=cream */
    uint8_t size;
} bottle_spark_t;

typedef struct {
    uint8_t pixel_buf[BOTTLE_GRID_SIZE * BOTTLE_GRID_SIZE];
    int16_t z_buf[BOTTLE_GRID_SIZE * BOTTLE_GRID_SIZE];
    bottle_spark_t sparks[BOTTLE_MAX_SPARKS];
    uint32_t last_result_seq;
    uint32_t rng;
    float flash_alpha;
} bottle_view_state_t;

void bottle_view_reset(bottle_view_state_t *view);
void bottle_view_step(bottle_view_state_t *view, const bottle_snapshot_t *snap,
                      const app_bottle_layout_t *layout);

/** Draw the 3D pixel-art glass Cola bottle centered at (cx, cy).
 *  angle_rad: 0 = pointing UP (12 o'clock), +PI/2 = RIGHT (3 o'clock).
 *  pixel_scale: 3 for tabletop arena (228x228), 1 for Home launcher card (76x76). */
void bottle_view_draw_cola_3d(bottle_view_state_t *view, int cx, int cy,
                              float angle_rad, float roll_rad, int pixel_scale);

void bottle_view_render(bottle_view_state_t *view, const bottle_snapshot_t *snap,
                        const app_bottle_layout_t *layout, int width, int height);
