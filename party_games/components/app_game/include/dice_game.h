// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dice_game *dice_game_handle_t;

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
    APP_DICE_ROLL_TICKS = 79,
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
    app_dice_rect_t next_button;
    app_dice_rect_t summary_replay_btn;
    app_dice_rect_t summary_setup_btn;
    app_dice_rect_t home_button;
    app_dice_rect_t setup_footer_btn;
    app_dice_rect_t lang_button;
} app_dice_layout_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    app_dice_lang_t lang;
    app_dice_phase_t phase;
    uint32_t phase_ticks;

    uint8_t player_count;
    uint8_t current_player;
    uint8_t player_rolls[APP_DICE_MAX_PLAYERS];
    uint8_t active_face;
    uint8_t highest_roll;
    uint8_t winner_mask;
    uint8_t winner_count;
    uint32_t result_seq;

    float arena_expand;

    float pos_x;
    float pos_y;
    uint32_t wall_hit_seq;
    float wall_hit_x;
    float wall_hit_y;
    uint8_t roll_step;
    uint32_t roll_flip_seq;

    float rot_x;
    float rot_y;
    float rot_z;
    float bounce_height;
    float shake_level;

    bool home_pressed;
    bool minus_pressed;
    bool plus_pressed;
    bool start_pressed;
    bool next_pressed;
    bool replay_pressed;
    bool setup_btn_pressed;
    bool lang_pressed;

    app_dice_sfx_t sfx;
    uint32_t sfx_serial;

    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint8_t haptic_2nd_strength;
    uint16_t haptic_gap_ms;
    uint16_t haptic_2nd_ms;
    uint32_t haptic_serial;
} dice_snapshot_t;

app_dice_layout_t app_dice_compute_layout(uint16_t width, uint16_t height);
const char *app_dice_sfx_name(app_dice_sfx_t sfx);
void app_dice_face_angles(uint8_t face, float *out_rx, float *out_ry, float *out_rz);

dice_game_handle_t dice_game_create(uint16_t width, uint16_t height, uint32_t seed);
void dice_game_destroy(dice_game_handle_t *handle);
void dice_game_reset(dice_game_handle_t handle);
void dice_game_adjust_players(dice_game_handle_t handle, int32_t delta);
void dice_game_start_match(dice_game_handle_t handle);
void dice_game_enter_setup(dice_game_handle_t handle);
void dice_game_set_lang(dice_game_handle_t handle, app_dice_lang_t lang, bool silent);
void dice_game_toggle_lang(dice_game_handle_t handle);
void dice_game_set_paused(dice_game_handle_t handle, bool paused);
void dice_game_set_imu(dice_game_handle_t handle, float ax, float ay, float az);
void dice_game_set_sim_shake(dice_game_handle_t handle, bool held);
void dice_game_confirm(dice_game_handle_t handle);
void dice_game_set_pointer(dice_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void dice_game_clear_pointer(dice_game_handle_t handle);
bool dice_game_consume_home_request(dice_game_handle_t handle);
void dice_game_update(dice_game_handle_t handle);
dice_snapshot_t dice_game_read(dice_game_handle_t handle);

#ifdef __cplusplus
}
#endif
