// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque 1-8 player 3D Dice Battle model owned by one loop; no concurrent/ISR access. */
typedef struct app_game *app_game_handle_t;

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    APP_DICE_LANG_KO = 0,
    APP_DICE_LANG_EN = 1,
} app_dice_lang_t;

typedef enum {
    APP_DICE_PHASE_SETUP = 0,
    APP_DICE_PHASE_READY,
    APP_DICE_PHASE_SHAKING,
    APP_DICE_PHASE_ROLLING,
    APP_DICE_PHASE_RESULT,
    APP_DICE_PHASE_SUMMARY,
} app_dice_phase_t;

typedef enum {
    APP_DICE_SFX_NONE = 0,
    APP_DICE_SFX_SELECT,
    APP_DICE_SFX_SHAKE_1,
    APP_DICE_SFX_SHAKE_2,
    APP_DICE_SFX_SHAKE_3,
    APP_DICE_SFX_ROLL_1,
    APP_DICE_SFX_ROLL_2,
    APP_DICE_SFX_LAND,
    APP_DICE_SFX_FACE_1,
    APP_DICE_SFX_FACE_2,
    APP_DICE_SFX_FACE_3,
    APP_DICE_SFX_FACE_4,
    APP_DICE_SFX_FACE_5,
    APP_DICE_SFX_FACE_6,
    APP_DICE_SFX_WINNER,
} app_dice_sfx_t;

enum {
    APP_DICE_MIN_PLAYERS = 1,
    APP_DICE_MAX_PLAYERS = 8,
    APP_DICE_ROLL_STEPS = 6,
    APP_DICE_ROLL_TICKS = 79, /* 5 + 7 + 10 + 14 + 19 + 24 ticks (~2.63s slowdown) */
    APP_DICE_MIN_SHAKE_TICKS = 8,
    APP_DICE_STILL_STOP_TICKS = 10,
    APP_DICE_RESULT_RESHAKE_COOLDOWN = 26,
    APP_DICE_SFX_HOLD_TICKS = 4,
};

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} app_dice_rect_t;

typedef struct {
    app_dice_rect_t minus_button;
    app_dice_rect_t plus_button;
    app_dice_rect_t start_button;
    app_dice_rect_t next_button;        /**< Shown on RESULT: Next player / See winner. */
    app_dice_rect_t summary_replay_btn; /**< Play again (same player count). */
    app_dice_rect_t summary_setup_btn;  /**< Change player count. */
    app_dice_rect_t setup_footer_btn;   /**< Back to setup pill during gameplay. */
    app_dice_rect_t lang_button;        /**< KO | EN segmented pill. */
} app_dice_layout_t;

typedef struct {
    uint16_t width;    /**< Viewport width in pixels, 1..65535. */
    uint16_t height;   /**< Viewport height in pixels, 1..65535. */
    uint32_t seed;     /**< Initial PRNG seed; 0 uses a fixed non-zero default. */
} app_game_config_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    app_dice_lang_t lang;
    app_dice_phase_t phase;
    uint32_t phase_ticks;

    uint8_t player_count;                           /**< 1..APP_DICE_MAX_PLAYERS. */
    uint8_t current_player;                         /**< 0-based active player index. */
    uint8_t player_rolls[APP_DICE_MAX_PLAYERS];     /**< 0 = pending, 1..6 = rolled face. */
    uint8_t active_face;                            /**< 1..6 current/final face. */
    uint8_t highest_roll;                           /**< 0..6 max roll so far. */
    uint8_t winner_mask;                            /**< Bit i set if player i has highest_roll. */
    uint8_t winner_count;                           /**< Popcount of winner_mask. */
    uint32_t result_seq;                            /**< Increments each time a roll lands. */

    /* Arena expansion (0.0 = normal framed view, 1.0 = full 480x480 screen). */
    float arena_expand;

    /* 2D arena position offset from arena center (pixels) & bounce/flip telemetry. */
    float pos_x;
    float pos_y;
    uint32_t wall_hit_seq;
    float wall_hit_x;
    float wall_hit_y;
    uint8_t roll_step;                              /**< 0..APP_DICE_ROLL_STEPS-1 during ROLLING. */
    uint32_t roll_flip_seq;                         /**< Increments on each slowing face flip. */

    /* 3D cube orientation (radians) & vertical bounce offset (0..1). */
    float rot_x;
    float rot_y;
    float rot_z;
    float bounce_height;
    float shake_level;                              /**< Smoothed IMU shake intensity 0..1. */

    /* UI pressed feedback flags */
    bool minus_pressed;
    bool plus_pressed;
    bool start_pressed;
    bool next_pressed;
    bool replay_pressed;
    bool setup_btn_pressed;
    bool lang_pressed;

    /* Audio cue */
    app_dice_sfx_t sfx;
    uint32_t sfx_serial;

    /* Hardware haptic pulse / pattern cue (consumed once per haptic_serial). */
    uint8_t haptic_strength;                        /**< 0..100 */
    uint16_t haptic_ms;                             /**< Pulse duration in ms */
    uint8_t haptic_2nd_strength;                    /**< Optional 2nd pulse strength (0 = single) */
    uint16_t haptic_gap_ms;                         /**< Gap between pulses in ms */
    uint16_t haptic_2nd_ms;                         /**< 2nd pulse duration in ms */
    uint32_t haptic_serial;
} app_game_snapshot_t;

app_dice_layout_t app_dice_compute_layout(uint16_t width, uint16_t height);
const char *app_dice_sfx_name(app_dice_sfx_t sfx);
void app_dice_face_angles(uint8_t face, float *out_rx, float *out_ry, float *out_rz);

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);
void app_game_destroy(app_game_handle_t *handle);

void app_game_reset(app_game_handle_t handle);
void app_game_adjust_players(app_game_handle_t handle, int32_t delta);
void app_game_start_match(app_game_handle_t handle);
void app_game_enter_setup(app_game_handle_t handle);

void app_game_set_lang(app_game_handle_t handle, app_dice_lang_t lang);
void app_game_toggle_lang(app_game_handle_t handle);
void app_game_set_paused(app_game_handle_t handle, bool paused);

/** Feed IMU acceleration sample in g units (BMI270 at 50 Hz). */
void app_game_set_imu(app_game_handle_t handle, float ax, float ay, float az);

/** Host simulator keyboard shake test hook (Space key); hardware uses real IMU. */
void app_game_set_sim_shake(app_game_handle_t handle, bool held);

/** Confirm / advance action (Start in SETUP, Next/Summary in RESULT, Replay in SUMMARY). */
void app_game_confirm(app_game_handle_t handle);

void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void app_game_update(app_game_handle_t handle);
app_game_snapshot_t app_game_read(app_game_handle_t handle);

#ifdef __cplusplus
}
#endif
