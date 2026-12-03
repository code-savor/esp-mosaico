// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque Rock-Paper-Scissors game model owned by one loop; no concurrent or ISR access.
 * Lifecycle and timing contracts: ../README.md. */
typedef struct app_game *app_game_handle_t;

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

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
    app_rps_rect_t reset_button;
    app_rps_rect_t lang_button;
    app_rps_rect_t play_again_button;
} app_rps_layout_t;

typedef struct {
    uint16_t width;    /**< Viewport width in pixels, 1..65535. */
    uint16_t height;   /**< Viewport height in pixels, 1..65535. */
    uint32_t seed;     /**< Initial PRNG seed; 0 uses a fixed non-zero default. */
} app_game_config_t;

typedef struct {
    uint32_t tick;                  /**< Update count, wraps modulo 2^32. */
    int32_t pointer_x;              /**< Pixels from left edge, 0..width-1. */
    int32_t pointer_y;              /**< Pixels from top edge, 0..height-1. */
    bool pointer_down;
    bool paused;

    app_rps_lang_t lang;            /**< Active UI language (KO or EN). */
    app_rps_phase_t phase;
    uint32_t phase_ticks;           /**< Ticks elapsed in current phase. */
    app_rps_choice_t focused_choice;/**< Currently highlighted choice (1..3). */
    app_rps_choice_t pressed_choice;/**< Choice button actively held by pointer (0..3). */
    bool reset_pressed;
    bool lang_pressed;
    bool play_again_pressed;

    app_rps_choice_t player_choice; /**< Current round player choice. */
    app_rps_choice_t cpu_choice;    /**< Current round CPU choice (hidden during SHOOT). */
    app_rps_outcome_t last_outcome; /**< Outcome of current/most recent round. */

    uint16_t round_number;          /**< 1-based round counter in the current match. */
    uint8_t player_score;           /**< Player wins in current match, 0..APP_RPS_TARGET_WINS. */
    uint8_t cpu_score;              /**< CPU wins in current match, 0..APP_RPS_TARGET_WINS. */
    uint16_t draw_count;            /**< Draws in current match. */
    uint16_t win_streak;            /**< Consecutive round wins across matches. */
    uint16_t best_streak;           /**< Highest win_streak achieved since reset. */
    uint16_t match_wins;            /**< Total matches won by player. */
    uint16_t match_losses;          /**< Total matches won by CPU. */
    uint32_t reveal_seq;            /**< Increments each time a round reveals (for view fx). */

    app_rps_sfx_t sfx;              /**< Active sound cue held for APP_RPS_SFX_HOLD_TICKS. */
    uint32_t sfx_serial;            /**< Monotonic counter incremented on every sound event. */
} app_game_snapshot_t;

/** Compute button hitboxes for the given viewport dimensions (designed for 480x480). */
app_rps_layout_t app_rps_compute_layout(uint16_t width, uint16_t height);

/** Pure rule evaluation: determine outcome for player vs cpu choice. */
app_rps_outcome_t app_rps_evaluate(app_rps_choice_t player, app_rps_choice_t cpu);

/** Return the asset stem name for a sound cue (empty string for APP_RPS_SFX_NONE). */
const char *app_rps_sfx_name(app_rps_sfx_t sfx);

/** Copy config and create a caller-owned model; arguments must be non-NULL.
 * Width/height must be positive; clears *out_handle on failure.
 * Returns APP_GAME_OK, APP_GAME_INVALID_ARGUMENT or APP_GAME_NO_MEMORY. */
app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);

/** Free the model and clear the handle; borrowed copies become invalid.
 * NULL pointer/handle is a no-op. */
void app_game_destroy(app_game_handle_t *handle);

/** Reset match scores, streaks, round state and input while keeping language. NULL is a no-op. */
void app_game_reset(app_game_handle_t handle);

/** Start a fresh match while preserving language, best_streak and match win/loss totals. */
void app_game_new_match(app_game_handle_t handle);

/** Set UI language (APP_RPS_LANG_KO or APP_RPS_LANG_EN). NULL is a no-op. */
void app_game_set_lang(app_game_handle_t handle, app_rps_lang_t lang);

/** Toggle UI language between Korean and English. NULL is a no-op. */
void app_game_toggle_lang(app_game_handle_t handle);

/** Change pause state. NULL is a no-op. Pausing stops ticks, not input recording. */
void app_game_set_paused(app_game_handle_t handle, bool paused);

/** Move keyboard/cursor focus left (-1) or right (+1) among the three choices. */
void app_game_move_focus(app_game_handle_t handle, int32_t delta);

/** Confirm current focused choice, or skip/advance during REVEAL/MATCH_OVER. */
void app_game_confirm(app_game_handle_t handle);

/** Directly select a hand choice (APP_RPS_ROCK..APP_RPS_SCISSORS) during CHOOSE. */
void app_game_select_choice(app_game_handle_t handle, app_rps_choice_t choice);

/** Update pointer coordinates (clamped to viewport) and pressed state.
 * Activates buttons on pointer release inside the originally pressed control. */
void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);

/** Advance one fixed tick unless paused; the caller supplies cadence (default 30 Hz).
 * NULL handle is a no-op; no rendering or hardware access. */
void app_game_update(app_game_handle_t handle);

/** Return a value snapshot on the owning loop; NULL returns all zeros. */
app_game_snapshot_t app_game_read(app_game_handle_t handle);

#ifdef __cplusplus
}
#endif
