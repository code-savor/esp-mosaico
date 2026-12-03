// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "bottle_game.h"
#include "cam_rps_game.h"
#include "dice_game.h"
#include "rps_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque Mosaico Party Games launcher model (Home + Cam RPS + Bottle Spin + Touch RPS + 3D Dice). */
typedef struct app_game *app_game_handle_t;

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    APP_PARTY_LANG_KO = 0,
    APP_PARTY_LANG_EN = 1,
} app_party_lang_t;

typedef enum {
    APP_PARTY_MODE_HOME = 0,
    APP_PARTY_MODE_CAM_RPS,
    APP_PARTY_MODE_BOTTLE,
    APP_PARTY_MODE_RPS,
    APP_PARTY_MODE_DICE,
} app_party_mode_t;

typedef enum {
    APP_PARTY_SFX_NONE = 0,
    APP_PARTY_SFX_SELECT,
    /* Rock-Paper-Scissors & Camera RPS */
    APP_PARTY_SFX_COUNTDOWN_1,
    APP_PARTY_SFX_COUNTDOWN_2,
    APP_PARTY_SFX_COUNTDOWN_3,
    APP_PARTY_SFX_WIN,
    APP_PARTY_SFX_LOSE,
    APP_PARTY_SFX_DRAW,
    APP_PARTY_SFX_MATCH_WIN,
    APP_PARTY_SFX_MATCH_LOSE,
    APP_PARTY_SFX_RESET,
    /* 3D Pixel Dice Battle */
    APP_PARTY_SFX_SHAKE_1,
    APP_PARTY_SFX_SHAKE_2,
    APP_PARTY_SFX_SHAKE_3,
    APP_PARTY_SFX_ROLL_1,
    APP_PARTY_SFX_ROLL_2,
    APP_PARTY_SFX_LAND,
    APP_PARTY_SFX_FACE_1,
    APP_PARTY_SFX_FACE_2,
    APP_PARTY_SFX_FACE_3,
    APP_PARTY_SFX_FACE_4,
    APP_PARTY_SFX_FACE_5,
    APP_PARTY_SFX_FACE_6,
    APP_PARTY_SFX_WINNER,
    APP_PARTY_SFX_COUNT,
} app_party_sfx_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} app_party_rect_t;

typedef struct {
    app_party_rect_t cam_rps_card;
    app_party_rect_t bottle_card;
    app_party_rect_t rps_card;
    app_party_rect_t dice_card;
    app_party_rect_t lang_button;
} app_party_home_layout_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    uint32_t seed;
} app_game_config_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    app_party_mode_t mode;
    app_party_lang_t lang;

    /* Home launcher UI state */
    uint8_t home_focus; /* 0 = CAM_RPS, 1 = BOTTLE, 2 = RPS, 3 = DICE */
    bool home_cam_rps_pressed;
    bool home_bottle_pressed;
    bool home_rps_pressed;
    bool home_dice_pressed;
    bool home_lang_pressed;
    float home_rot_x;
    float home_rot_y;
    float home_rot_z;
    float home_bounce;

    /* Child game snapshots */
    cam_rps_snapshot_t cam_rps;
    bottle_snapshot_t bottle;
    rps_snapshot_t rps;
    dice_snapshot_t dice;

    /* Unified audio cue */
    app_party_sfx_t sfx;
    uint32_t sfx_serial;

    /* Unified hardware haptic cue */
    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint8_t haptic_2nd_strength;
    uint16_t haptic_gap_ms;
    uint16_t haptic_2nd_ms;
    uint32_t haptic_serial;
} app_game_snapshot_t;

app_party_home_layout_t app_party_compute_home_layout(uint16_t width, uint16_t height);
const char *app_party_sfx_name(app_party_sfx_t sfx);

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);
void app_game_destroy(app_game_handle_t *handle);

void app_game_reset(app_game_handle_t handle);
void app_game_enter_home(app_game_handle_t handle);
void app_game_launch_mode(app_game_handle_t handle, app_party_mode_t mode);

void app_game_set_lang(app_game_handle_t handle, app_party_lang_t lang);
void app_game_toggle_lang(app_game_handle_t handle);
void app_game_set_paused(app_game_handle_t handle, bool paused);

void app_game_move_left_right(app_game_handle_t handle, int32_t delta);
void app_game_confirm(app_game_handle_t handle);
void app_game_set_imu(app_game_handle_t handle, float ax, float ay, float az);
void app_game_set_sim_shake(app_game_handle_t handle, bool held);
void app_game_set_cam_vision(app_game_handle_t handle, const cam_vision_reading_t *reading);

void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void app_game_update(app_game_handle_t handle);
app_game_snapshot_t app_game_read(app_game_handle_t handle);

#ifdef __cplusplus
}
#endif
