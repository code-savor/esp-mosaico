// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../../app_game/include/cam_rps_game.h"
#include "raylib_lite_renderer_draw.h"

enum {
    CAM_RPS_HAND_GRID = 60,
    CAM_RPS_PREVIEW_W = 160,
    CAM_RPS_PREVIEW_H = 160,
    CAM_RPS_MAX_SPARKS = 28,
};

typedef struct {
    float x;
    float y;
    float vx;
    float vy;
    uint8_t life;
    uint8_t max_life;
    uint8_t color_id;
} cam_rps_spark_t;

typedef struct {
    uint32_t last_reveal_seq;
    uint32_t last_throw_seq;
    uint32_t last_capture_seq;
    int32_t flash_ticks;
    int32_t shutter_flash_ticks;
    app_cam_rps_outcome_t flash_outcome;

    /* Scratch buffers for 60x60 3D voxel pixel-art hand rasterizer */
    uint8_t pixel_buf[CAM_RPS_HAND_GRID * CAM_RPS_HAND_GRID];
    int16_t z_buf[CAM_RPS_HAND_GRID * CAM_RPS_HAND_GRID];

    /* Live camera RGB565 preview texture + frozen judgement snapshot photo */
    uint16_t preview_rgb565[CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H];
    uint16_t captured_rgb565[CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H];
    raylib_lite_renderer_texture_t preview_tex;
    raylib_lite_renderer_texture_t captured_tex;
    bool preview_valid;
    bool captured_valid;

    cam_rps_spark_t sparks[CAM_RPS_MAX_SPARKS];
} cam_rps_view_state_t;

void cam_rps_view_init(cam_rps_view_state_t *view);
void cam_rps_view_shutdown(cam_rps_view_state_t *view);
void cam_rps_view_reset(cam_rps_view_state_t *view);
void cam_rps_view_step(cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap);

/** Render a standalone 3D pixel-art hand (used in Camera RPS & Home card preview). */
void cam_rps_view_draw_hand_3d(cam_rps_view_state_t *view, int cx, int cy,
                               app_rps_choice_t target_pose, float morph,
                               float pitch, float yaw, float thrust, int scale);

void cam_rps_view_render(cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap,
                         const app_cam_rps_layout_t *layout, int width, int height);
