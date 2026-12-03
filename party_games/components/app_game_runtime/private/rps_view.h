// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include "../../app_game/include/rps_game.h"

enum { RPS_VIEW_MAX_SPARKS = 24 };

typedef struct {
    float x;
    float y;
    float vx;
    float vy;
    uint8_t life;
    uint8_t max_life;
    uint8_t color_id;
} rps_spark_t;

typedef struct {
    uint32_t last_reveal_seq;
    int32_t shake_ticks;
    int32_t flash_ticks;
    app_rps_outcome_t flash_outcome;
    rps_spark_t sparks[RPS_VIEW_MAX_SPARKS];
} rps_view_state_t;

void rps_view_reset(rps_view_state_t *view);
void rps_view_step(rps_view_state_t *view, const rps_snapshot_t *snap);
void rps_view_render(const rps_view_state_t *view, const rps_snapshot_t *snap,
                     const app_rps_layout_t *layout, int width, int height);
void rps_view_draw_hand_icon(app_rps_choice_t choice, int cx, int cy, float scale);
