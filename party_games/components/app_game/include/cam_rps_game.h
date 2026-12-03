// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rps_game.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cam_rps_game *cam_rps_game_handle_t;

typedef enum {
    APP_CAM_RPS_PHASE_IDLE = 0,
    APP_CAM_RPS_PHASE_COUNTDOWN,
    APP_CAM_RPS_PHASE_THROW,
    APP_CAM_RPS_PHASE_REVEAL,
    APP_CAM_RPS_PHASE_MATCH_OVER,
} app_cam_rps_phase_t;

typedef enum {
    APP_CAM_RPS_OUTCOME_NONE = 0,
    APP_CAM_RPS_OUTCOME_PLAYER_WIN,
    APP_CAM_RPS_OUTCOME_CPU_WIN,
    APP_CAM_RPS_OUTCOME_DRAW,
    APP_CAM_RPS_OUTCOME_LATE_LOSE,
} app_cam_rps_outcome_t;

typedef enum {
    APP_CAM_STATUS_UNAVAILABLE = 0,
    APP_CAM_STATUS_INITIALIZING,
    APP_CAM_STATUS_READY,
    APP_CAM_STATUS_ERROR,
} app_cam_status_t;

enum {
    APP_CAM_RPS_TARGET_WINS = 3,
    APP_CAM_RPS_COUNTDOWN_TICKS = 90,   /* 3.0s at 30 Hz: 3 (30), 2 (30), 1 (30) */
    APP_CAM_RPS_THROW_WINDOW_TICKS = 42,/* 1.4s throw & AI catch window before LATE LOSE */
    APP_CAM_RPS_REVEAL_TICKS = 115,     /* ~3.8s result + captured photo inspection hold */
    APP_CAM_RPS_REVEAL_SKIP_TICKS = 15,
    APP_CAM_RPS_SFX_HOLD_TICKS = 4,
};

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} app_cam_rps_rect_t;

typedef struct {
    app_cam_rps_rect_t camera_box;
    app_cam_rps_rect_t cpu_box;
    app_cam_rps_rect_t start_button;
    app_cam_rps_rect_t home_button;
    app_cam_rps_rect_t reset_button;
    app_cam_rps_rect_t lang_button;
} app_cam_rps_layout_t;

/** Live hand-recognition telemetry fed from ESP-DL (or simulator mock). */
typedef struct {
    app_cam_status_t cam_status;
    bool hand_detected;
    app_rps_choice_t gesture;
    uint8_t confidence_pct; /* Gesture classifier confidence 0..100 */
    uint8_t det_score_pct;  /* Hand detector max score 0..100 (even when below threshold) */
    uint8_t luma_avg;       /* Average preview brightness 0..255 */
    char raw_label[16];     /* Raw ESP-DL top class name, e.g. "two", "five", "fist" */
    /* Normalized hand box in camera preview (0..1000) */
    uint16_t box_x1;
    uint16_t box_y1;
    uint16_t box_x2;
    uint16_t box_y2;
    uint32_t frame_seq;
} cam_vision_reading_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    app_rps_lang_t lang;
    app_cam_rps_phase_t phase;
    uint32_t phase_ticks;
    uint8_t countdown_num;          /* 3, 2, 1 during COUNTDOWN; 0 otherwise */

    app_rps_choice_t player_choice; /* Locked player throw (or NONE if late) */
    app_rps_choice_t cpu_choice;    /* CPU throw (revealed on THROW/REVEAL) */
    app_cam_rps_outcome_t last_outcome;
    bool player_late;

    /* Live vision state & frozen snapshot reading captured at judgement moment */
    cam_vision_reading_t vision;
    cam_vision_reading_t captured_vision;
    uint32_t capture_seq;           /* Increments each time a judgement photo is snapped */

    /* 3D pixel hand animation telemetry */
    float cpu_hand_pitch;
    float cpu_hand_yaw;
    float cpu_hand_thrust;
    float cpu_hand_morph;

    uint16_t round_number;
    uint8_t player_score;
    uint8_t cpu_score;
    uint16_t draw_count;
    uint16_t late_count;
    uint16_t match_wins;
    uint16_t match_losses;
    uint32_t reveal_seq;
    uint32_t throw_seq;

    bool start_pressed;
    bool home_pressed;
    bool reset_pressed;
    bool lang_pressed;

    app_rps_sfx_t sfx;
    uint32_t sfx_serial;

    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint8_t haptic_2nd_strength;
    uint16_t haptic_gap_ms;
    uint16_t haptic_2nd_ms;
    uint32_t haptic_serial;
} cam_rps_snapshot_t;

app_cam_rps_layout_t app_cam_rps_compute_layout(uint16_t width, uint16_t height);

cam_rps_game_handle_t cam_rps_game_create(uint16_t width, uint16_t height, uint32_t seed);
void cam_rps_game_destroy(cam_rps_game_handle_t *handle);
void cam_rps_game_reset(cam_rps_game_handle_t handle);
void cam_rps_game_new_match(cam_rps_game_handle_t handle);
void cam_rps_game_cancel_round(cam_rps_game_handle_t handle);
void cam_rps_game_start_round(cam_rps_game_handle_t handle);
void cam_rps_game_set_lang(cam_rps_game_handle_t handle, app_rps_lang_t lang, bool silent);
void cam_rps_game_toggle_lang(cam_rps_game_handle_t handle);
void cam_rps_game_set_paused(cam_rps_game_handle_t handle, bool paused);
void cam_rps_game_set_vision(cam_rps_game_handle_t handle, const cam_vision_reading_t *reading);
void cam_rps_game_confirm(cam_rps_game_handle_t handle);
void cam_rps_game_set_pointer(cam_rps_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void cam_rps_game_clear_pointer(cam_rps_game_handle_t handle);
bool cam_rps_game_consume_home_request(cam_rps_game_handle_t handle);
void cam_rps_game_update(cam_rps_game_handle_t handle);
cam_rps_snapshot_t cam_rps_game_read(cam_rps_game_handle_t handle);

#ifdef __cplusplus
}
#endif
