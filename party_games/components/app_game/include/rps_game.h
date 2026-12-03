// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rps_game *rps_game_handle_t;

typedef enum {
    APP_RPS_LANG_KO = 0,
    APP_RPS_LANG_EN = 1,
} app_rps_lang_t;

typedef enum {
    APP_RPS_NONE = 0,
    APP_RPS_ROCK = 1,
    APP_RPS_PAPER = 2,
    APP_RPS_SCISSORS = 3,
} app_rps_choice_t;

typedef enum {
    APP_RPS_PHASE_CHOOSE = 0,
    APP_RPS_PHASE_SHOOT,
    APP_RPS_PHASE_REVEAL,
    APP_RPS_PHASE_MATCH_OVER,
} app_rps_phase_t;

typedef enum {
    APP_RPS_OUTCOME_NONE = 0,
    APP_RPS_OUTCOME_PLAYER_WIN,
    APP_RPS_OUTCOME_CPU_WIN,
    APP_RPS_OUTCOME_DRAW,
} app_rps_outcome_t;

typedef enum {
    APP_RPS_SFX_NONE = 0,
    APP_RPS_SFX_SELECT,
    APP_RPS_SFX_COUNTDOWN_1,
    APP_RPS_SFX_COUNTDOWN_2,
    APP_RPS_SFX_COUNTDOWN_3,
    APP_RPS_SFX_WIN,
    APP_RPS_SFX_LOSE,
    APP_RPS_SFX_DRAW,
    APP_RPS_SFX_MATCH_WIN,
    APP_RPS_SFX_MATCH_LOSE,
    APP_RPS_SFX_RESET,
} app_rps_sfx_t;

enum {
    APP_RPS_TARGET_WINS = 3,
    APP_RPS_SHOOT_TICKS = 27,
    APP_RPS_REVEAL_TICKS = 54,
    APP_RPS_REVEAL_SKIP_TICKS = 12,
    APP_RPS_SFX_HOLD_TICKS = 4,
};

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} app_rps_rect_t;

typedef struct {
    app_rps_rect_t choice_cards[3]; /**< Indexed 0=Rock, 1=Paper, 2=Scissors. */
    app_rps_rect_t home_button;
    app_rps_rect_t reset_button;
    app_rps_rect_t lang_button;
    app_rps_rect_t play_again_button;
} app_rps_layout_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    app_rps_lang_t lang;
    app_rps_phase_t phase;
    uint32_t phase_ticks;
    app_rps_choice_t focused_choice;
    app_rps_choice_t pressed_choice;
    bool home_pressed;
    bool reset_pressed;
    bool lang_pressed;
    bool play_again_pressed;

    app_rps_choice_t player_choice;
    app_rps_choice_t cpu_choice;
    app_rps_outcome_t last_outcome;

    uint16_t round_number;
    uint8_t player_score;
    uint8_t cpu_score;
    uint16_t draw_count;
    uint16_t win_streak;
    uint16_t best_streak;
    uint16_t match_wins;
    uint16_t match_losses;
    uint32_t reveal_seq;

    app_rps_sfx_t sfx;
    uint32_t sfx_serial;

    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint8_t haptic_2nd_strength;
    uint16_t haptic_gap_ms;
    uint16_t haptic_2nd_ms;
    uint32_t haptic_serial;
} rps_snapshot_t;

app_rps_layout_t app_rps_compute_layout(uint16_t width, uint16_t height);
app_rps_outcome_t app_rps_evaluate(app_rps_choice_t player, app_rps_choice_t cpu);
const char *app_rps_sfx_name(app_rps_sfx_t sfx);

rps_game_handle_t rps_game_create(uint16_t width, uint16_t height, uint32_t seed);
void rps_game_destroy(rps_game_handle_t *handle);
void rps_game_reset(rps_game_handle_t handle);
void rps_game_new_match(rps_game_handle_t handle);
void rps_game_set_lang(rps_game_handle_t handle, app_rps_lang_t lang, bool silent);
void rps_game_toggle_lang(rps_game_handle_t handle);
void rps_game_set_paused(rps_game_handle_t handle, bool paused);
void rps_game_move_focus(rps_game_handle_t handle, int32_t delta);
void rps_game_confirm(rps_game_handle_t handle);
void rps_game_select_choice(rps_game_handle_t handle, app_rps_choice_t choice);
void rps_game_set_pointer(rps_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void rps_game_clear_pointer(rps_game_handle_t handle);
bool rps_game_consume_home_request(rps_game_handle_t handle);
void rps_game_update(rps_game_handle_t handle);
rps_snapshot_t rps_game_read(rps_game_handle_t handle);

#ifdef __cplusplus
}
#endif
