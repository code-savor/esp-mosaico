// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "include/cam_rps_game.h"

#define DEFAULT_PRNG_SEED 0x9C4E73B1U
#define PI_F 3.14159265358979323846f

struct cam_rps_game {
    uint16_t width;
    uint16_t height;
    uint32_t seed;
    app_cam_rps_layout_t layout;
    cam_rps_snapshot_t state;
    uint32_t rng_state;

    app_rps_choice_t pending_cpu_choice;
    app_rps_choice_t stable_gesture;
    uint8_t stable_count;
    uint32_t last_vision_seq;
    uint32_t throw_start_vision_seq;

    uint8_t sfx_hold;
    bool was_pointer_down;
    bool home_requested;
};

static bool point_in_rect(int32_t x, int32_t y, app_cam_rps_rect_t r)
{
    return x >= r.x && x < (r.x + r.width) && y >= r.y && y < (r.y + r.height);
}

static void emit_sfx(cam_rps_game_handle_t game, app_rps_sfx_t sfx)
{
    if (!game || sfx == APP_RPS_SFX_NONE) {
        return;
    }
    game->state.sfx = sfx;
    game->sfx_hold = APP_CAM_RPS_SFX_HOLD_TICKS;
    ++game->state.sfx_serial;
}

static void emit_haptic_pulse(cam_rps_game_handle_t game, uint8_t strength, uint16_t ms)
{
    if (!game || strength == 0U || ms == 0U) {
        return;
    }
    game->state.haptic_strength = strength > 100U ? 100U : strength;
    game->state.haptic_ms = ms;
    game->state.haptic_2nd_strength = 0U;
    game->state.haptic_gap_ms = 0U;
    game->state.haptic_2nd_ms = 0U;
    ++game->state.haptic_serial;
}

static void emit_haptic_double(cam_rps_game_handle_t game, uint8_t s1, uint16_t ms1,
                               uint16_t gap_ms, uint8_t s2, uint16_t ms2)
{
    if (!game || s1 == 0U || ms1 == 0U) {
        return;
    }
    game->state.haptic_strength = s1 > 100U ? 100U : s1;
    game->state.haptic_ms = ms1;
    game->state.haptic_gap_ms = gap_ms;
    game->state.haptic_2nd_strength = s2 > 100U ? 100U : s2;
    game->state.haptic_2nd_ms = ms2;
    ++game->state.haptic_serial;
}

static uint32_t next_u32(uint32_t *state)
{
    uint32_t x = *state;
    if (x == 0U) {
        x = DEFAULT_PRNG_SEED;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void mix_entropy(cam_rps_game_handle_t game, uint32_t value)
{
    uint32_t mixed = game->rng_state ^ (value * 2654435761U);
    game->rng_state = mixed ? mixed : DEFAULT_PRNG_SEED;
}

static app_rps_choice_t pick_cpu_choice(cam_rps_game_handle_t game)
{
    return (app_rps_choice_t)(APP_RPS_ROCK + (next_u32(&game->rng_state) % 3U));
}

static void enter_reveal(cam_rps_game_handle_t game, app_rps_choice_t player_choice,
                         const cam_vision_reading_t *captured, bool is_late)
{
    game->state.phase = APP_CAM_RPS_PHASE_REVEAL;
    game->state.phase_ticks = 0U;
    game->state.player_choice = player_choice;
    game->state.player_late = is_late;
    if (captured) {
        game->state.captured_vision = *captured;
    } else {
        game->state.captured_vision = game->state.vision;
    }
    ++game->state.capture_seq;
    ++game->state.reveal_seq;

    if (is_late || player_choice == APP_RPS_NONE) {
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_LATE_LOSE;
        if (game->state.cpu_score < APP_CAM_RPS_TARGET_WINS) {
            ++game->state.cpu_score;
        }
        ++game->state.late_count;
        emit_sfx(game, APP_RPS_SFX_LOSE);
        emit_haptic_double(game, 72U, 45U, 50U, 72U, 55U);
        return;
    }

    app_rps_outcome_t base = app_rps_evaluate(player_choice, game->state.cpu_choice);
    if (base == APP_RPS_OUTCOME_PLAYER_WIN) {
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_PLAYER_WIN;
        if (game->state.player_score < APP_CAM_RPS_TARGET_WINS) {
            ++game->state.player_score;
        }
        emit_sfx(game, APP_RPS_SFX_WIN);
        emit_haptic_pulse(game, 68U, 32U);
    } else if (base == APP_RPS_OUTCOME_CPU_WIN) {
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_CPU_WIN;
        if (game->state.cpu_score < APP_CAM_RPS_TARGET_WINS) {
            ++game->state.cpu_score;
        }
        emit_sfx(game, APP_RPS_SFX_LOSE);
        emit_haptic_pulse(game, 50U, 38U);
    } else {
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_DRAW;
        ++game->state.draw_count;
        emit_sfx(game, APP_RPS_SFX_DRAW);
        emit_haptic_pulse(game, 38U, 20U);
    }
}

static void finish_reveal(cam_rps_game_handle_t game)
{
    if (game->state.player_score >= APP_CAM_RPS_TARGET_WINS) {
        game->state.phase = APP_CAM_RPS_PHASE_MATCH_OVER;
        game->state.phase_ticks = 0U;
        ++game->state.match_wins;
        emit_sfx(game, APP_RPS_SFX_MATCH_WIN);
        emit_haptic_double(game, 78U, 38U, 60U, 96U, 55U);
    } else if (game->state.cpu_score >= APP_CAM_RPS_TARGET_WINS) {
        game->state.phase = APP_CAM_RPS_PHASE_MATCH_OVER;
        game->state.phase_ticks = 0U;
        ++game->state.match_losses;
        emit_sfx(game, APP_RPS_SFX_MATCH_LOSE);
        emit_haptic_pulse(game, 65U, 60U);
    } else {
        ++game->state.round_number;
        game->state.phase = APP_CAM_RPS_PHASE_IDLE;
        game->state.phase_ticks = 0U;
        game->state.player_choice = APP_RPS_NONE;
        game->state.cpu_choice = APP_RPS_NONE;
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_NONE;
        game->state.player_late = false;
        game->state.cpu_hand_morph = 0.0f;
        game->state.cpu_hand_thrust = 0.0f;
    }
}

app_cam_rps_layout_t app_cam_rps_compute_layout(uint16_t width, uint16_t height)
{
    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;
    app_cam_rps_layout_t layout = {0};

    /* Side-by-side Player Camera Preview (left) and CPU 3D Pixel Hand (right) */
    int32_t margin_x = (w * 20) / 480;
    int32_t gap = (w * 16) / 480;
    int32_t box_w = (w - 2 * margin_x - gap) / 2; /* 212px each */
    int32_t box_h = (h * 228) / 480;
    int32_t box_y = (h * 116) / 480;

    layout.camera_box = (app_cam_rps_rect_t) {
        .x = margin_x, .y = box_y, .width = box_w, .height = box_h,
    };
    layout.cpu_box = (app_cam_rps_rect_t) {
        .x = margin_x + box_w + gap, .y = box_y, .width = box_w, .height = box_h,
    };

    int32_t btn_w = (w * 268) / 480;
    int32_t btn_h = (h * 56) / 480;
    layout.start_button = (app_cam_rps_rect_t) {
        .x = (w - btn_w) / 2, .y = (h * 364) / 480, .width = btn_w, .height = btn_h,
    };

    /* Centered 2-pill footer: HOME | RESET (language toggle is Home-only) */
    int32_t pill_y = (h * 438) / 480;
    int32_t pill_h = (h * 28) / 480;
    int32_t pill_w = (w * 112) / 480;
    int32_t pill_gap = (w * 16) / 480;
    int32_t pill_x0 = (w - (pill_w * 2 + pill_gap)) / 2;
    layout.home_button = (app_cam_rps_rect_t) {
        .x = pill_x0, .y = pill_y, .width = pill_w, .height = pill_h,
    };
    layout.reset_button = (app_cam_rps_rect_t) {
        .x = pill_x0 + pill_w + pill_gap, .y = pill_y, .width = pill_w, .height = pill_h,
    };
    layout.lang_button = (app_cam_rps_rect_t) {0, 0, 0, 0};
    return layout;
}

cam_rps_game_handle_t cam_rps_game_create(uint16_t width, uint16_t height, uint32_t seed)
{
    if (!width || !height) {
        return NULL;
    }
    cam_rps_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return NULL;
    }
    game->width = width;
    game->height = height;
    game->seed = seed;
    game->layout = app_cam_rps_compute_layout(width, height);
    game->state.lang = APP_RPS_LANG_KO;
    cam_rps_game_reset(game);
    game->state.sfx = APP_RPS_SFX_NONE;
    game->sfx_hold = 0U;
    game->state.sfx_serial = 0U;
    game->state.haptic_serial = 0U;
    return game;
}

void cam_rps_game_destroy(cam_rps_game_handle_t *handle)
{
    if (handle) {
        free(*handle);
        *handle = NULL;
    }
}

void cam_rps_game_reset(cam_rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_rps_lang_t lang = game->state.lang;
    cam_vision_reading_t vis = game->state.vision;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;
    game->state = (cam_rps_snapshot_t) {
        .lang = lang,
        .phase = APP_CAM_RPS_PHASE_IDLE,
        .round_number = 1U,
        .vision = vis,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->rng_state = game->seed ? game->seed : DEFAULT_PRNG_SEED;
    game->pending_cpu_choice = APP_RPS_NONE;
    game->stable_gesture = APP_RPS_NONE;
    game->stable_count = 0U;
    game->sfx_hold = 0U;
    game->was_pointer_down = false;
    game->home_requested = false;
    emit_sfx(game, APP_RPS_SFX_RESET);
    emit_haptic_pulse(game, 30U, 16U);
}

void cam_rps_game_new_match(cam_rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_rps_lang_t lang = game->state.lang;
    cam_vision_reading_t vis = game->state.vision;
    uint16_t wins = game->state.match_wins;
    uint16_t losses = game->state.match_losses;
    uint32_t tick = game->state.tick;
    uint32_t reveal_seq = game->state.reveal_seq;
    uint32_t throw_seq = game->state.throw_seq;
    uint32_t capture_seq = game->state.capture_seq;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;

    game->state = (cam_rps_snapshot_t) {
        .tick = tick,
        .lang = lang,
        .phase = APP_CAM_RPS_PHASE_IDLE,
        .round_number = 1U,
        .vision = vis,
        .match_wins = wins,
        .match_losses = losses,
        .reveal_seq = reveal_seq,
        .throw_seq = throw_seq,
        .capture_seq = capture_seq,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->pending_cpu_choice = APP_RPS_NONE;
    game->stable_gesture = APP_RPS_NONE;
    game->stable_count = 0U;
    game->sfx_hold = 0U;
    game->was_pointer_down = false;
    emit_sfx(game, APP_RPS_SFX_RESET);
    emit_haptic_pulse(game, 34U, 18U);
}

void cam_rps_game_cancel_round(cam_rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    if (game->state.phase == APP_CAM_RPS_PHASE_COUNTDOWN ||
        game->state.phase == APP_CAM_RPS_PHASE_THROW) {
        game->state.phase = APP_CAM_RPS_PHASE_IDLE;
        game->state.phase_ticks = 0U;
        game->state.countdown_num = 0U;
        game->state.player_choice = APP_RPS_NONE;
        game->state.cpu_choice = APP_RPS_NONE;
        game->state.last_outcome = APP_CAM_RPS_OUTCOME_NONE;
        game->state.player_late = false;
        game->state.cpu_hand_morph = 0.0f;
        game->state.cpu_hand_thrust = 0.0f;
        game->pending_cpu_choice = APP_RPS_NONE;
        game->stable_gesture = APP_RPS_NONE;
        game->stable_count = 0U;
    }
}

void cam_rps_game_start_round(cam_rps_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    if (game->state.phase == APP_CAM_RPS_PHASE_MATCH_OVER) {
        cam_rps_game_new_match(game);
    }
    if (game->state.phase != APP_CAM_RPS_PHASE_IDLE) {
        return;
    }
    mix_entropy(game, game->state.tick + (uint32_t)game->state.round_number * 53U +
                      game->state.vision.frame_seq * 19U);
    game->pending_cpu_choice = pick_cpu_choice(game);
    game->state.phase = APP_CAM_RPS_PHASE_COUNTDOWN;
    game->state.phase_ticks = 0U;
    game->state.countdown_num = 3U;
    game->state.player_choice = APP_RPS_NONE;
    game->state.cpu_choice = APP_RPS_NONE;
    game->state.last_outcome = APP_CAM_RPS_OUTCOME_NONE;
    game->state.player_late = false;
    game->state.cpu_hand_morph = 0.0f;
    game->state.cpu_hand_thrust = 0.0f;
    game->stable_gesture = APP_RPS_NONE;
    game->stable_count = 0U;

    emit_sfx(game, APP_RPS_SFX_COUNTDOWN_1);
    emit_haptic_pulse(game, 38U, 18U);
}

void cam_rps_game_set_lang(cam_rps_game_handle_t game, app_rps_lang_t lang, bool silent)
{
    if (!game) {
        return;
    }
    app_rps_lang_t target = (lang == APP_RPS_LANG_EN) ? APP_RPS_LANG_EN : APP_RPS_LANG_KO;
    if (game->state.lang != target) {
        game->state.lang = target;
        if (!silent) {
            emit_sfx(game, APP_RPS_SFX_SELECT);
            emit_haptic_pulse(game, 25U, 12U);
        }
    }
}

void cam_rps_game_toggle_lang(cam_rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    cam_rps_game_set_lang(game, game->state.lang == APP_RPS_LANG_KO ? APP_RPS_LANG_EN : APP_RPS_LANG_KO, false);
}

void cam_rps_game_set_paused(cam_rps_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
    }
}

void cam_rps_game_set_vision(cam_rps_game_handle_t game, const cam_vision_reading_t *reading)
{
    if (!game || !reading) {
        return;
    }
    game->state.vision = *reading;
    if (reading->frame_seq != game->last_vision_seq) {
        game->last_vision_seq = reading->frame_seq;
        if (reading->hand_detected && reading->gesture != APP_RPS_NONE) {
            if (reading->gesture == game->stable_gesture) {
                if (game->stable_count < 10U) {
                    ++game->stable_count;
                }
            } else {
                game->stable_gesture = reading->gesture;
                game->stable_count = 1U;
            }
        } else {
            game->stable_gesture = APP_RPS_NONE;
            game->stable_count = 0U;
        }
    }
}

void cam_rps_game_confirm(cam_rps_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    if (game->state.phase == APP_CAM_RPS_PHASE_IDLE) {
        cam_rps_game_start_round(game);
    } else if (game->state.phase == APP_CAM_RPS_PHASE_REVEAL &&
               game->state.phase_ticks >= APP_CAM_RPS_REVEAL_SKIP_TICKS) {
        finish_reveal(game);
    } else if (game->state.phase == APP_CAM_RPS_PHASE_MATCH_OVER) {
        cam_rps_game_new_match(game);
        cam_rps_game_start_round(game);
    }
}

void cam_rps_game_clear_pointer(cam_rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    game->was_pointer_down = false;
    game->state.pointer_down = false;
    game->state.start_pressed = false;
    game->state.home_pressed = false;
    game->state.reset_pressed = false;
    game->state.lang_pressed = false;
}

bool cam_rps_game_consume_home_request(cam_rps_game_handle_t game)
{
    if (!game || !game->home_requested) {
        return false;
    }
    game->home_requested = false;
    return true;
}

void cam_rps_game_set_pointer(cam_rps_game_handle_t game, int32_t x, int32_t y, bool pressed)
{
    if (!game) {
        return;
    }
    int32_t cx = x < 0 ? 0 : (x >= game->width ? game->width - 1 : x);
    int32_t cy = y < 0 ? 0 : (y >= game->height ? game->height - 1 : y);
    game->state.pointer_x = cx;
    game->state.pointer_y = cy;
    game->state.pointer_down = pressed;

    bool just_pressed = pressed && !game->was_pointer_down;
    bool just_released = !pressed && game->was_pointer_down;
    game->was_pointer_down = pressed;

    if (game->state.paused) {
        if (!pressed) {
            cam_rps_game_clear_pointer(game);
        }
        return;
    }

    if (just_pressed) {
        mix_entropy(game, ((uint32_t)cx << 16) ^ (uint32_t)cy ^ game->state.tick);
        game->state.home_pressed = point_in_rect(cx, cy, game->layout.home_button);
        game->state.reset_pressed = point_in_rect(cx, cy, game->layout.reset_button);
        game->state.lang_pressed = point_in_rect(cx, cy, game->layout.lang_button);
        game->state.start_pressed =
            (game->state.phase == APP_CAM_RPS_PHASE_IDLE ||
             game->state.phase == APP_CAM_RPS_PHASE_MATCH_OVER ||
             (game->state.phase == APP_CAM_RPS_PHASE_REVEAL &&
              game->state.phase_ticks >= APP_CAM_RPS_REVEAL_SKIP_TICKS)) &&
            point_in_rect(cx, cy, game->layout.start_button);
    } else if (just_released) {
        bool prev_home = game->state.home_pressed;
        bool prev_reset = game->state.reset_pressed;
        bool prev_lang = game->state.lang_pressed;
        bool prev_start = game->state.start_pressed;

        game->state.home_pressed = false;
        game->state.reset_pressed = false;
        game->state.lang_pressed = false;
        game->state.start_pressed = false;

        if (prev_home && point_in_rect(cx, cy, game->layout.home_button)) {
            game->home_requested = true;
            return;
        }
        if (prev_reset && point_in_rect(cx, cy, game->layout.reset_button)) {
            cam_rps_game_reset(game);
            return;
        }
        if (prev_lang && point_in_rect(cx, cy, game->layout.lang_button)) {
            cam_rps_game_toggle_lang(game);
            return;
        }
        if (prev_start && point_in_rect(cx, cy, game->layout.start_button)) {
            cam_rps_game_confirm(game);
            return;
        }
        if (!prev_home && !prev_reset &&
            game->state.phase == APP_CAM_RPS_PHASE_REVEAL &&
            game->state.phase_ticks >= APP_CAM_RPS_REVEAL_SKIP_TICKS) {
            finish_reveal(game);
        }
    }
}

void cam_rps_game_update(cam_rps_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    ++game->state.tick;
    ++game->state.phase_ticks;

    if (game->sfx_hold > 0U) {
        --game->sfx_hold;
        if (game->sfx_hold == 0U) {
            game->state.sfx = APP_RPS_SFX_NONE;
        }
    }

    switch (game->state.phase) {
    case APP_CAM_RPS_PHASE_IDLE:
        game->state.countdown_num = 0U;
        game->state.cpu_hand_pitch = 0.14f * sinf((float)game->state.tick * 0.08f);
        game->state.cpu_hand_yaw = 0.28f * sinf((float)game->state.tick * 0.05f);
        game->state.cpu_hand_thrust = 0.0f;
        game->state.cpu_hand_morph = 0.0f;
        break;

    case APP_CAM_RPS_PHASE_COUNTDOWN: {
        uint32_t t = game->state.phase_ticks;
        if (t == 30U) {
            game->state.countdown_num = 2U;
            emit_sfx(game, APP_RPS_SFX_COUNTDOWN_2);
            emit_haptic_pulse(game, 48U, 20U);
        } else if (t == 60U) {
            game->state.countdown_num = 1U;
            emit_sfx(game, APP_RPS_SFX_COUNTDOWN_3);
            emit_haptic_pulse(game, 60U, 24U);
        } else if (t >= APP_CAM_RPS_COUNTDOWN_TICKS) {
            /* 3, 2, 1 -> SHOOT! CPU throws its chosen 3D hand!
             * Reset pre-shoot gesture stability so a waiting fist during countdown
             * never gets locked before the player's post-SHOOT hand frame arrives. */
            game->state.phase = APP_CAM_RPS_PHASE_THROW;
            game->state.phase_ticks = 0U;
            game->state.countdown_num = 0U;
            game->state.cpu_choice = game->pending_cpu_choice;
            game->stable_gesture = APP_RPS_NONE;
            game->stable_count = 0U;
            game->throw_start_vision_seq = game->state.vision.frame_seq;
            ++game->state.throw_seq;
            emit_sfx(game, APP_RPS_SFX_SELECT);
            emit_haptic_pulse(game, 75U, 28U);
            break;
        }
        /* Dramatic 3D fist pumping rhythm synchronized to each 1-second beat */
        float beat_u = (float)(t % 30U) / 30.0f;
        float pump = sinf(beat_u * PI_F);
        game->state.cpu_hand_pitch = -0.35f + 0.72f * pump;
        game->state.cpu_hand_yaw = 0.18f * sinf((float)t * 0.12f);
        game->state.cpu_hand_thrust = 0.25f * pump;
        game->state.cpu_hand_morph = 0.0f;
        break;
    }

    case APP_CAM_RPS_PHASE_THROW: {
        uint32_t t = game->state.phase_ticks;
        /* Snappy 3D lunge + finger snap-open with springy overshoot */
        float m = (float)t / 6.0f;
        if (m > 1.0f) {
            m = 1.0f;
        }
        game->state.cpu_hand_morph = m;
        float lunge = (t < 8U) ? sinf(((float)t / 8.0f) * PI_F * 0.65f) : (0.90f * expf(-(float)(t - 8U) * 0.10f));
        game->state.cpu_hand_thrust = lunge;
        game->state.cpu_hand_pitch = 0.42f * lunge - 0.08f;
        game->state.cpu_hand_yaw = 0.22f * sinf((float)t * 0.25f) * (1.0f - 0.5f * m);

        /* Wait for at least 1 fresh post-SHOOT AI frame, then lock player's hand!
         * For ROCK early in the throw window (t < 12), require 2 consecutive frames
         * so a fist-opening-to-paper/scissors transition frame never locks as ROCK. */
        bool has_fresh_frame = (game->state.vision.frame_seq != game->throw_start_vision_seq);
        if (t >= 4U && has_fresh_frame && game->state.vision.hand_detected &&
            game->state.vision.gesture != APP_RPS_NONE) {
            app_rps_choice_t cand = (game->stable_gesture != APP_RPS_NONE)
                                    ? game->stable_gesture : game->state.vision.gesture;
            bool strong = (game->state.vision.det_score_pct >= 24U) ||
                          (game->state.vision.confidence_pct >= 40U);
            bool allow_single = strong && (cand != APP_RPS_ROCK ? (t >= 6U) : (t >= 12U));
            if (game->stable_count >= 2U || allow_single) {
                enter_reveal(game, cand, &game->state.vision, false);
                break;
            }
        }

        /* Anti-late-throw deadline: snap empty photo & declare LATE LOSE! */
        if (t >= APP_CAM_RPS_THROW_WINDOW_TICKS) {
            enter_reveal(game, APP_RPS_NONE, &game->state.vision, true);
        }
        break;
    }

    case APP_CAM_RPS_PHASE_REVEAL: {
        uint32_t t = game->state.phase_ticks;
        game->state.cpu_hand_morph = 1.0f;
        game->state.cpu_hand_thrust *= 0.85f;
        game->state.cpu_hand_pitch = 0.10f * sinf((float)t * 0.10f);
        game->state.cpu_hand_yaw = 0.34f * sinf((float)t * 0.07f);
        if (t >= APP_CAM_RPS_REVEAL_TICKS) {
            finish_reveal(game);
        }
        break;
    }

    case APP_CAM_RPS_PHASE_MATCH_OVER:
        game->state.cpu_hand_morph = 1.0f;
        game->state.cpu_hand_thrust = 0.0f;
        game->state.cpu_hand_pitch = 0.12f * sinf((float)game->state.tick * 0.08f);
        game->state.cpu_hand_yaw = 0.40f * sinf((float)game->state.tick * 0.06f);
        break;
    }
}

cam_rps_snapshot_t cam_rps_game_read(cam_rps_game_handle_t game)
{
    return game ? game->state : (cam_rps_snapshot_t) {
        0
    };
}
