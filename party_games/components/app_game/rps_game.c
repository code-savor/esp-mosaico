// SPDX-License-Identifier: Apache-2.0
#include <stdlib.h>
#include "include/rps_game.h"

#define DEFAULT_PRNG_SEED 0x5A3C91E7U

struct rps_game {
    uint16_t width;
    uint16_t height;
    uint32_t seed;
    app_rps_layout_t layout;
    rps_snapshot_t state;
    uint32_t rng_state;
    app_rps_choice_t pending_cpu_choice;
    uint8_t sfx_hold;
    bool was_pointer_down;
    bool home_requested;
};

static bool point_in_rect(int32_t x, int32_t y, app_rps_rect_t r)
{
    return x >= r.x && x < (r.x + r.width) && y >= r.y && y < (r.y + r.height);
}

static void emit_sfx(rps_game_handle_t game, app_rps_sfx_t sfx)
{
    if (!game || sfx == APP_RPS_SFX_NONE) {
        return;
    }
    game->state.sfx = sfx;
    game->sfx_hold = APP_RPS_SFX_HOLD_TICKS;
    ++game->state.sfx_serial;
}

static void emit_haptic_pulse(rps_game_handle_t game, uint8_t strength, uint16_t ms)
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

static void emit_haptic_double(rps_game_handle_t game, uint8_t s1, uint16_t ms1,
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

static void mix_entropy(rps_game_handle_t game, uint32_t value)
{
    uint32_t mixed = game->rng_state ^ (value * 2654435761U);
    game->rng_state = mixed ? mixed : DEFAULT_PRNG_SEED;
}

static app_rps_choice_t pick_cpu_choice(rps_game_handle_t game)
{
    uint32_t val = next_u32(&game->rng_state);
    return (app_rps_choice_t)(APP_RPS_ROCK + (val % 3U));
}

static app_rps_choice_t hit_choice_card(const app_rps_layout_t *layout, int32_t x, int32_t y)
{
    for (int i = 0; i < 3; ++i) {
        if (point_in_rect(x, y, layout->choice_cards[i])) {
            return (app_rps_choice_t)(APP_RPS_ROCK + i);
        }
    }
    return APP_RPS_NONE;
}

static void begin_round_choose(rps_game_handle_t game)
{
    game->state.phase = APP_RPS_PHASE_CHOOSE;
    game->state.phase_ticks = 0U;
    game->state.player_choice = APP_RPS_NONE;
    game->state.cpu_choice = APP_RPS_NONE;
    game->state.last_outcome = APP_RPS_OUTCOME_NONE;
    game->pending_cpu_choice = APP_RPS_NONE;
}

static void reveal_round(rps_game_handle_t game)
{
    game->state.phase = APP_RPS_PHASE_REVEAL;
    game->state.phase_ticks = 0U;
    game->state.cpu_choice = game->pending_cpu_choice;
    game->state.last_outcome = app_rps_evaluate(game->state.player_choice, game->state.cpu_choice);
    ++game->state.reveal_seq;

    if (game->state.last_outcome == APP_RPS_OUTCOME_PLAYER_WIN) {
        if (game->state.player_score < APP_RPS_TARGET_WINS) {
            ++game->state.player_score;
        }
        ++game->state.win_streak;
        if (game->state.win_streak > game->state.best_streak) {
            game->state.best_streak = game->state.win_streak;
        }
        emit_sfx(game, APP_RPS_SFX_WIN);
        emit_haptic_pulse(game, 64U, 28U);
    } else if (game->state.last_outcome == APP_RPS_OUTCOME_CPU_WIN) {
        if (game->state.cpu_score < APP_RPS_TARGET_WINS) {
            ++game->state.cpu_score;
        }
        game->state.win_streak = 0U;
        emit_sfx(game, APP_RPS_SFX_LOSE);
        emit_haptic_pulse(game, 46U, 36U);
    } else if (game->state.last_outcome == APP_RPS_OUTCOME_DRAW) {
        ++game->state.draw_count;
        emit_sfx(game, APP_RPS_SFX_DRAW);
        emit_haptic_pulse(game, 36U, 20U);
    }
}

static void finish_reveal(rps_game_handle_t game)
{
    if (game->state.player_score >= APP_RPS_TARGET_WINS) {
        game->state.phase = APP_RPS_PHASE_MATCH_OVER;
        game->state.phase_ticks = 0U;
        ++game->state.match_wins;
        emit_sfx(game, APP_RPS_SFX_MATCH_WIN);
        emit_haptic_double(game, 75U, 36U, 60U, 95U, 52U);
    } else if (game->state.cpu_score >= APP_RPS_TARGET_WINS) {
        game->state.phase = APP_RPS_PHASE_MATCH_OVER;
        game->state.phase_ticks = 0U;
        ++game->state.match_losses;
        emit_sfx(game, APP_RPS_SFX_MATCH_LOSE);
        emit_haptic_pulse(game, 62U, 56U);
    } else {
        ++game->state.round_number;
        begin_round_choose(game);
    }
}

app_rps_layout_t app_rps_compute_layout(uint16_t width, uint16_t height)
{
    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;
    int32_t margin_x = (w * 34) / 480;
    int32_t gap = (w * 14) / 480;
    int32_t card_w = (w - 2 * margin_x - 2 * gap) / 3;
    int32_t card_h = (h * 120) / 480;
    int32_t card_y = (h * 308) / 480;

    app_rps_layout_t layout = {0};
    for (int i = 0; i < 3; ++i) {
        layout.choice_cards[i] = (app_rps_rect_t) {
            .x = margin_x + i * (card_w + gap),
            .y = card_y,
            .width = card_w,
            .height = card_h,
        };
    }

    int32_t pill_y = (h * 438) / 480;
    int32_t pill_h = (h * 28) / 480;
    int32_t pill_w = (w * 112) / 480;
    int32_t pill_gap = (w * 16) / 480;
    int32_t pill_x0 = (w - (pill_w * 2 + pill_gap)) / 2;
    layout.home_button = (app_rps_rect_t) {
        .x = pill_x0,
        .y = pill_y,
        .width = pill_w,
        .height = pill_h,
    };
    layout.reset_button = (app_rps_rect_t) {
        .x = pill_x0 + pill_w + pill_gap,
        .y = pill_y,
        .width = pill_w,
        .height = pill_h,
    };
    layout.lang_button = (app_rps_rect_t) {0, 0, 0, 0};

    int32_t play_w = (w * 256) / 480;
    int32_t play_h = (h * 66) / 480;
    layout.play_again_button = (app_rps_rect_t) {
        .x = (w - play_w) / 2,
        .y = (h * 340) / 480,
        .width = play_w,
        .height = play_h,
    };
    return layout;
}

app_rps_outcome_t app_rps_evaluate(app_rps_choice_t player, app_rps_choice_t cpu)
{
    if (player < APP_RPS_ROCK || player > APP_RPS_SCISSORS ||
        cpu < APP_RPS_ROCK || cpu > APP_RPS_SCISSORS) {
        return APP_RPS_OUTCOME_NONE;
    }
    if (player == cpu) {
        return APP_RPS_OUTCOME_DRAW;
    }
    if ((player == APP_RPS_ROCK && cpu == APP_RPS_SCISSORS) ||
        (player == APP_RPS_PAPER && cpu == APP_RPS_ROCK) ||
        (player == APP_RPS_SCISSORS && cpu == APP_RPS_PAPER)) {
        return APP_RPS_OUTCOME_PLAYER_WIN;
    }
    return APP_RPS_OUTCOME_CPU_WIN;
}

const char *app_rps_sfx_name(app_rps_sfx_t sfx)
{
    switch (sfx) {
    case APP_RPS_SFX_SELECT:      return "select";
    case APP_RPS_SFX_COUNTDOWN_1: return "countdown_1";
    case APP_RPS_SFX_COUNTDOWN_2: return "countdown_2";
    case APP_RPS_SFX_COUNTDOWN_3: return "countdown_3";
    case APP_RPS_SFX_WIN:         return "win";
    case APP_RPS_SFX_LOSE:        return "lose";
    case APP_RPS_SFX_DRAW:        return "draw";
    case APP_RPS_SFX_MATCH_WIN:   return "match_win";
    case APP_RPS_SFX_MATCH_LOSE:  return "match_lose";
    case APP_RPS_SFX_RESET:       return "reset";
    default:                      return "";
    }
}

rps_game_handle_t rps_game_create(uint16_t width, uint16_t height, uint32_t seed)
{
    if (!width || !height) {
        return NULL;
    }
    rps_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return NULL;
    }
    game->width = width;
    game->height = height;
    game->seed = seed;
    game->layout = app_rps_compute_layout(width, height);
    game->state.lang = APP_RPS_LANG_KO;
    rps_game_reset(game);
    game->state.sfx = APP_RPS_SFX_NONE;
    game->sfx_hold = 0U;
    game->state.sfx_serial = 0U;
    game->state.haptic_serial = 0U;
    return game;
}

void rps_game_destroy(rps_game_handle_t *handle)
{
    if (handle) {
        free(*handle);
        *handle = NULL;
    }
}

void rps_game_reset(rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_rps_lang_t lang = game->state.lang;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;
    game->state = (rps_snapshot_t) {
        .lang = lang,
        .focused_choice = APP_RPS_ROCK,
        .phase = APP_RPS_PHASE_CHOOSE,
        .round_number = 1U,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->rng_state = game->seed ? game->seed : DEFAULT_PRNG_SEED;
    game->pending_cpu_choice = APP_RPS_NONE;
    game->sfx_hold = 0U;
    game->was_pointer_down = false;
    game->home_requested = false;
    emit_sfx(game, APP_RPS_SFX_RESET);
    emit_haptic_pulse(game, 30U, 16U);
}

void rps_game_new_match(rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_rps_lang_t lang = game->state.lang;
    uint16_t best = game->state.best_streak;
    uint16_t wins = game->state.match_wins;
    uint16_t losses = game->state.match_losses;
    uint16_t streak = game->state.win_streak;
    uint32_t tick = game->state.tick;
    uint32_t reveal_seq = game->state.reveal_seq;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;
    app_rps_choice_t focused = game->state.focused_choice;

    game->state = (rps_snapshot_t) {
        .tick = tick,
        .lang = lang,
        .focused_choice = (focused >= APP_RPS_ROCK && focused <= APP_RPS_SCISSORS) ? focused : APP_RPS_ROCK,
        .phase = APP_RPS_PHASE_CHOOSE,
        .round_number = 1U,
        .win_streak = streak,
        .best_streak = best,
        .match_wins = wins,
        .match_losses = losses,
        .reveal_seq = reveal_seq,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->pending_cpu_choice = APP_RPS_NONE;
    game->sfx_hold = 0U;
    game->was_pointer_down = false;
    emit_sfx(game, APP_RPS_SFX_RESET);
    emit_haptic_pulse(game, 34U, 18U);
}

void rps_game_set_lang(rps_game_handle_t game, app_rps_lang_t lang, bool silent)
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

void rps_game_toggle_lang(rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_rps_lang_t next = (game->state.lang == APP_RPS_LANG_KO) ? APP_RPS_LANG_EN : APP_RPS_LANG_KO;
    rps_game_set_lang(game, next, false);
}

void rps_game_set_paused(rps_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
    }
}

void rps_game_move_focus(rps_game_handle_t game, int32_t delta)
{
    if (!game || game->state.paused || delta == 0) {
        return;
    }
    int32_t idx = (int32_t)game->state.focused_choice - (int32_t)APP_RPS_ROCK;
    if (idx < 0 || idx > 2) {
        idx = 0;
    }
    idx = (idx + delta) % 3;
    if (idx < 0) {
        idx += 3;
    }
    game->state.focused_choice = (app_rps_choice_t)(APP_RPS_ROCK + idx);
    emit_sfx(game, APP_RPS_SFX_SELECT);
    emit_haptic_pulse(game, 24U, 12U);
}

void rps_game_select_choice(rps_game_handle_t game, app_rps_choice_t choice)
{
    if (!game || game->state.paused) {
        return;
    }
    if (choice < APP_RPS_ROCK || choice > APP_RPS_SCISSORS) {
        return;
    }
    if (game->state.phase != APP_RPS_PHASE_CHOOSE) {
        return;
    }
    game->state.focused_choice = choice;
    game->state.player_choice = choice;
    game->state.cpu_choice = APP_RPS_NONE;
    game->state.last_outcome = APP_RPS_OUTCOME_NONE;
    game->state.phase = APP_RPS_PHASE_SHOOT;
    game->state.phase_ticks = 0U;

    mix_entropy(game, game->state.tick + ((uint32_t)choice << 8) + (uint32_t)game->state.round_number);
    game->pending_cpu_choice = pick_cpu_choice(game);
    emit_sfx(game, APP_RPS_SFX_COUNTDOWN_1);
    emit_haptic_pulse(game, 32U, 15U);
}

void rps_game_confirm(rps_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    if (game->state.phase == APP_RPS_PHASE_CHOOSE) {
        app_rps_choice_t choice = game->state.focused_choice;
        if (choice < APP_RPS_ROCK || choice > APP_RPS_SCISSORS) {
            choice = APP_RPS_ROCK;
        }
        rps_game_select_choice(game, choice);
    } else if (game->state.phase == APP_RPS_PHASE_REVEAL &&
               game->state.phase_ticks >= APP_RPS_REVEAL_SKIP_TICKS) {
        finish_reveal(game);
    } else if (game->state.phase == APP_RPS_PHASE_MATCH_OVER) {
        rps_game_new_match(game);
    }
}

void rps_game_clear_pointer(rps_game_handle_t game)
{
    if (!game) {
        return;
    }
    game->was_pointer_down = false;
    game->state.pointer_down = false;
    game->state.pressed_choice = APP_RPS_NONE;
    game->state.home_pressed = false;
    game->state.reset_pressed = false;
    game->state.lang_pressed = false;
    game->state.play_again_pressed = false;
}

bool rps_game_consume_home_request(rps_game_handle_t game)
{
    if (!game || !game->home_requested) {
        return false;
    }
    game->home_requested = false;
    return true;
}

void rps_game_set_pointer(rps_game_handle_t game, int32_t x, int32_t y, bool pressed)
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
            rps_game_clear_pointer(game);
        }
        return;
    }

    if (just_pressed) {
        mix_entropy(game, ((uint32_t)cx << 16) ^ (uint32_t)cy ^ game->state.tick);
        game->state.home_pressed = point_in_rect(cx, cy, game->layout.home_button);
        game->state.reset_pressed = point_in_rect(cx, cy, game->layout.reset_button);
        game->state.lang_pressed = point_in_rect(cx, cy, game->layout.lang_button);
        game->state.play_again_pressed = false;
        game->state.pressed_choice = APP_RPS_NONE;

        if (game->state.phase == APP_RPS_PHASE_CHOOSE) {
            app_rps_choice_t hit = hit_choice_card(&game->layout, cx, cy);
            if (hit != APP_RPS_NONE) {
                game->state.pressed_choice = hit;
                game->state.focused_choice = hit;
            }
        } else if (game->state.phase == APP_RPS_PHASE_MATCH_OVER) {
            game->state.play_again_pressed = point_in_rect(cx, cy, game->layout.play_again_button);
        }
    } else if (just_released) {
        app_rps_choice_t prev_choice = game->state.pressed_choice;
        bool prev_home = game->state.home_pressed;
        bool prev_reset = game->state.reset_pressed;
        bool prev_lang = game->state.lang_pressed;
        bool prev_play_again = game->state.play_again_pressed;

        game->state.pressed_choice = APP_RPS_NONE;
        game->state.home_pressed = false;
        game->state.reset_pressed = false;
        game->state.lang_pressed = false;
        game->state.play_again_pressed = false;

        if (prev_home && point_in_rect(cx, cy, game->layout.home_button)) {
            game->home_requested = true;
            return;
        }
        if (prev_reset && point_in_rect(cx, cy, game->layout.reset_button)) {
            rps_game_reset(game);
            return;
        }
        if (prev_lang && point_in_rect(cx, cy, game->layout.lang_button)) {
            rps_game_toggle_lang(game);
            return;
        }

        if (game->state.phase == APP_RPS_PHASE_CHOOSE) {
            if (prev_choice != APP_RPS_NONE &&
                hit_choice_card(&game->layout, cx, cy) == prev_choice) {
                rps_game_select_choice(game, prev_choice);
            }
        } else if (game->state.phase == APP_RPS_PHASE_REVEAL) {
            if (!prev_home && !prev_reset &&
                game->state.phase_ticks >= APP_RPS_REVEAL_SKIP_TICKS) {
                finish_reveal(game);
            }
        } else if (game->state.phase == APP_RPS_PHASE_MATCH_OVER) {
            if (prev_play_again && point_in_rect(cx, cy, game->layout.play_again_button)) {
                rps_game_new_match(game);
            }
        }
    }
}

void rps_game_update(rps_game_handle_t game)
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

    if (game->state.phase == APP_RPS_PHASE_SHOOT) {
        if (game->state.phase_ticks == 9U) {
            emit_sfx(game, APP_RPS_SFX_COUNTDOWN_2);
            emit_haptic_pulse(game, 34U, 15U);
        } else if (game->state.phase_ticks == 18U) {
            emit_sfx(game, APP_RPS_SFX_COUNTDOWN_3);
            emit_haptic_pulse(game, 44U, 18U);
        } else if (game->state.phase_ticks >= APP_RPS_SHOOT_TICKS) {
            reveal_round(game);
        }
    } else if (game->state.phase == APP_RPS_PHASE_REVEAL) {
        if (game->state.phase_ticks >= APP_RPS_REVEAL_TICKS) {
            finish_reveal(game);
        }
    }
}

rps_snapshot_t rps_game_read(rps_game_handle_t game)
{
    return game ? game->state : (rps_snapshot_t) {
        0
    };
}
