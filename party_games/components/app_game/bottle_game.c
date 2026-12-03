// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdlib.h>
#include "include/bottle_game.h"

#define DEFAULT_PRNG_SEED 0x6B4D29E3U
#define PI_F 3.14159265358979323846f
#define TWO_PI_F 6.28318530717958647692f
#define BOTTLE_SFX_HOLD_TICKS 4U

struct bottle_game {
    uint16_t width;
    uint16_t height;
    uint32_t seed;
    app_bottle_layout_t layout;
    bottle_snapshot_t state;
    uint32_t rng_state;

    float friction;
    int32_t last_notch;
    bool alt_tick;

    /* Pointer flick tracking around table center */
    bool drag_active;
    int32_t drag_prev_x;
    int32_t drag_prev_y;
    float drag_vel_accum;
    float drag_total_dist;
    uint8_t drag_idle_ticks;

    uint8_t sfx_hold;
    bool was_pointer_down;
    bool home_requested;
};

static bool point_in_rect(int32_t x, int32_t y, app_bottle_rect_t r)
{
    return x >= r.x && x < (r.x + r.width) && y >= r.y && y < (r.y + r.height);
}

static bool point_in_table(int32_t x, int32_t y, const app_bottle_layout_t *l)
{
    int32_t dx = x - l->table_cx;
    int32_t dy = y - l->table_cy;
    int32_t r = l->table_radius + 16;
    return (dx * dx + dy * dy) <= (r * r);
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

static float next_unit_float(uint32_t *state)
{
    return (float)(next_u32(state) & 0xFFFFU) / 65535.0f;
}

static void mix_entropy(bottle_game_handle_t game, uint32_t value)
{
    uint32_t mixed = game->rng_state ^ (value * 2654435761U);
    game->rng_state = mixed ? mixed : DEFAULT_PRNG_SEED;
}

static float normalize_angle(float a)
{
    float res = fmodf(a, TWO_PI_F);
    if (res < 0.0f) {
        res += TWO_PI_F;
    }
    return res;
}

static void update_angle_readout(bottle_game_handle_t game)
{
    float a = normalize_angle(game->state.angle_rad);
    game->state.angle_rad = a;
    int deg = (int)lroundf(a * (180.0f / PI_F)) % 360;
    if (deg < 0) deg += 360;
    game->state.angle_deg = (uint16_t)deg;

    /* 12 clock sectors (30 deg each, centered on 0, 30, 60, ..., 330) */
    int sector = ((deg + 15) % 360) / 30;
    game->state.clock_hour = (sector == 0) ? 12U : (uint8_t)sector;
}

static void emit_sfx(bottle_game_handle_t game, app_bottle_sfx_t sfx)
{
    if (!game || sfx == APP_BOTTLE_SFX_NONE) {
        return;
    }
    game->state.sfx = sfx;
    game->sfx_hold = BOTTLE_SFX_HOLD_TICKS;
    ++game->state.sfx_serial;
}

static void emit_haptic_pulse(bottle_game_handle_t game, uint8_t strength, uint16_t ms)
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

static void emit_haptic_double(bottle_game_handle_t game, uint8_t s1, uint16_t ms1,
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

app_bottle_layout_t app_bottle_compute_layout(uint16_t width, uint16_t height)
{
    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;

    int32_t btn_w = (w * 240) / 480;
    int32_t btn_h = (h * 46) / 480;
    int32_t pill_y = (h * 438) / 480;
    int32_t pill_h = (h * 28) / 480;
    int32_t pill_w = (w * 112) / 480;
    int32_t pill_gap = (w * 16) / 480;
    int32_t pill_x0 = (w - (pill_w * 2 + pill_gap)) / 2;

    app_bottle_layout_t layout = {
        .table_cx = w / 2,
        .table_cy = (h * 224) / 480,
        .table_radius = (w * 134) / 480,
        .spin_button = {
            .x = (w - btn_w) / 2,
            .y = (h * 378) / 480,
            .width = btn_w,
            .height = btn_h,
        },
        .home_button = {
            .x = pill_x0,
            .y = pill_y,
            .width = pill_w,
            .height = pill_h,
        },
        .reset_button = {
            .x = pill_x0 + pill_w + pill_gap,
            .y = pill_y,
            .width = pill_w,
            .height = pill_h,
        },
        .lang_button = {0, 0, 0, 0},
    };
    return layout;
}

bottle_game_handle_t bottle_game_create(uint16_t width, uint16_t height, uint32_t seed)
{
    if (!width || !height) {
        return NULL;
    }
    bottle_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return NULL;
    }
    game->width = width;
    game->height = height;
    game->seed = seed;
    game->layout = app_bottle_compute_layout(width, height);
    game->state.lang = APP_BOTTLE_LANG_KO;
    bottle_game_reset(game);
    game->state.sfx = APP_BOTTLE_SFX_NONE;
    game->sfx_hold = 0U;
    game->state.sfx_serial = 0U;
    game->state.haptic_serial = 0U;
    return game;
}

void bottle_game_destroy(bottle_game_handle_t *handle)
{
    if (handle) {
        free(*handle);
        *handle = NULL;
    }
}

void bottle_game_reset(bottle_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_bottle_lang_t lang = game->state.lang;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;
    game->state = (bottle_snapshot_t) {
        .lang = lang,
        .phase = APP_BOTTLE_PHASE_IDLE,
        .angle_rad = 0.0f,
        .clock_hour = 12U,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->rng_state = game->seed ? game->seed : DEFAULT_PRNG_SEED;
    game->friction = 0.974f;
    game->last_notch = 0;
    game->alt_tick = false;
    game->drag_active = false;
    game->drag_vel_accum = 0.0f;
    game->drag_total_dist = 0.0f;
    game->sfx_hold = 0U;
    game->was_pointer_down = false;
    game->home_requested = false;
    emit_sfx(game, APP_BOTTLE_SFX_RESET);
    emit_haptic_pulse(game, 30U, 15U);
}

void bottle_game_set_lang(bottle_game_handle_t game, app_bottle_lang_t lang, bool silent)
{
    if (!game) {
        return;
    }
    app_bottle_lang_t target = (lang == APP_BOTTLE_LANG_EN) ? APP_BOTTLE_LANG_EN : APP_BOTTLE_LANG_KO;
    if (game->state.lang != target) {
        game->state.lang = target;
        if (!silent) {
            emit_sfx(game, APP_BOTTLE_SFX_SELECT);
            emit_haptic_pulse(game, 25U, 12U);
        }
    }
}

void bottle_game_toggle_lang(bottle_game_handle_t game)
{
    if (!game) {
        return;
    }
    bottle_game_set_lang(game, game->state.lang == APP_BOTTLE_LANG_KO ? APP_BOTTLE_LANG_EN : APP_BOTTLE_LANG_KO, false);
}

void bottle_game_set_paused(bottle_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
    }
}

void bottle_game_spin(bottle_game_handle_t game, float dir_hint, float power_hint)
{
    if (!game || game->state.paused) {
        return;
    }
    mix_entropy(game, game->state.tick * 131U + game->state.spin_count * 977U +
                      (uint32_t)game->state.pointer_x * 37U + (uint32_t)game->state.pointer_y * 73U);

    float dir = isfinite(dir_hint) ? dir_hint : 0.0f;
    if (fabsf(dir) < 0.01f) {
        dir = (next_u32(&game->rng_state) & 1U) ? 1.0f : -1.0f;
    } else {
        dir = (dir > 0.0f) ? 1.0f : -1.0f;
    }

    float p = isfinite(power_hint) ? power_hint : 0.0f;
    if (p <= 0.0f) {
        p = 0.45f + 0.55f * next_unit_float(&game->rng_state);
    }
    if (p < 0.30f) p = 0.30f;
    if (p > 1.0f) p = 1.0f;

    /* Unpredictable speed + slight friction variance so landing angle is genuinely fair */
    float jitter = 0.85f + 0.32f * next_unit_float(&game->rng_state);
    float omega = dir * (0.44f + 0.40f * p) * jitter;
    if (fabsf(omega) > 0.96f) {
        omega = dir * 0.96f;
    }
    game->friction = 0.971f + 0.008f * next_unit_float(&game->rng_state);
    game->state.angular_vel = omega;
    game->state.speed_norm = fminf(1.0f, fabsf(omega) / 0.85f);
    game->state.phase = APP_BOTTLE_PHASE_SPINNING;
    game->state.phase_ticks = 0U;
    game->last_notch = (int32_t)floorf(game->state.angle_rad / (PI_F * 0.25f));

    emit_sfx(game, APP_BOTTLE_SFX_SPIN_START);
    emit_haptic_pulse(game, (uint8_t)(48U + (uint8_t)(p * 32.0f)), 24U);
}

void bottle_game_stop_spin(bottle_game_handle_t game)
{
    if (!game) {
        return;
    }
    if (game->state.phase == APP_BOTTLE_PHASE_SPINNING) {
        game->state.angular_vel = 0.0f;
        game->state.speed_norm = 0.0f;
        game->state.phase = APP_BOTTLE_PHASE_IDLE;
        game->state.phase_ticks = 0U;
    }
}

void bottle_game_confirm(bottle_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    bottle_game_spin(game, 0.0f, 0.0f);
}

void bottle_game_clear_pointer(bottle_game_handle_t game)
{
    if (!game) {
        return;
    }
    game->was_pointer_down = false;
    game->drag_active = false;
    game->state.dragging_bottle = false;
    game->state.pointer_down = false;
    game->state.spin_pressed = false;
    game->state.home_pressed = false;
    game->state.reset_pressed = false;
    game->state.lang_pressed = false;
}

bool bottle_game_consume_home_request(bottle_game_handle_t game)
{
    if (!game || !game->home_requested) {
        return false;
    }
    game->home_requested = false;
    return true;
}

static void apply_drag_sample(bottle_game_handle_t game, int32_t cx, int32_t cy)
{
    float dx = (float)(cx - game->drag_prev_x);
    float dy = (float)(cy - game->drag_prev_y);
    float step_dist = sqrtf(dx * dx + dy * dy);
    if (step_dist > 0.5f) {
        float rx = (float)(cx - game->layout.table_cx);
        float ry = (float)(cy - game->layout.table_cy);
        /* Cross product (r x v) in screen coords (Y down): >0 is CW, <0 is CCW */
        float cross = rx * dy - ry * dx;
        float r_len = sqrtf(rx * rx + ry * ry);
        float d_theta = (r_len > 14.0f) ? (cross / (r_len * r_len)) : ((dx - dy) * 0.012f);
        if (d_theta > 0.65f) d_theta = 0.65f;
        if (d_theta < -0.65f) d_theta = -0.65f;

        /* Gently rotate bottle under the finger if idle/result for direct tactile feel */
        if (game->state.phase != APP_BOTTLE_PHASE_SPINNING) {
            game->state.angle_rad += d_theta;
            game->state.roll_rad = normalize_angle(game->state.roll_rad + d_theta * 1.4f);
            update_angle_readout(game);
        }
        game->drag_vel_accum = game->drag_vel_accum * 0.55f + d_theta * 1.15f;
        game->drag_total_dist += step_dist;
        game->drag_prev_x = cx;
        game->drag_prev_y = cy;
        game->drag_idle_ticks = 0U;
    }
}

void bottle_game_set_pointer(bottle_game_handle_t game, int32_t x, int32_t y, bool pressed)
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
            bottle_game_clear_pointer(game);
        }
        return;
    }

    if (just_pressed) {
        mix_entropy(game, ((uint32_t)cx << 16) ^ (uint32_t)cy ^ game->state.tick);
        game->state.home_pressed = point_in_rect(cx, cy, game->layout.home_button);
        game->state.reset_pressed = point_in_rect(cx, cy, game->layout.reset_button);
        game->state.lang_pressed = false;
        game->state.spin_pressed = point_in_rect(cx, cy, game->layout.spin_button);

        if (!game->state.home_pressed && !game->state.reset_pressed &&
            !game->state.spin_pressed &&
            point_in_table(cx, cy, &game->layout)) {
            game->drag_active = true;
            game->state.dragging_bottle = true;
            game->drag_prev_x = cx;
            game->drag_prev_y = cy;
            game->drag_vel_accum = 0.0f;
            game->drag_total_dist = 0.0f;
            game->drag_idle_ticks = 0U;
        }
    } else if (pressed && game->drag_active) {
        apply_drag_sample(game, cx, cy);
    } else if (just_released) {
        bool prev_home = game->state.home_pressed;
        bool prev_reset = game->state.reset_pressed;
        bool prev_spin = game->state.spin_pressed;
        bool was_drag = game->drag_active;

        if (was_drag) {
            apply_drag_sample(game, cx, cy);
        }

        game->state.home_pressed = false;
        game->state.reset_pressed = false;
        game->state.lang_pressed = false;
        game->state.spin_pressed = false;
        game->drag_active = false;
        game->state.dragging_bottle = false;

        if (prev_home && point_in_rect(cx, cy, game->layout.home_button)) {
            game->home_requested = true;
            return;
        }
        if (prev_reset && point_in_rect(cx, cy, game->layout.reset_button)) {
            bottle_game_reset(game);
            return;
        }
        if (prev_spin && point_in_rect(cx, cy, game->layout.spin_button)) {
            bottle_game_spin(game, 0.0f, 0.0f);
            return;
        }
        if (was_drag) {
            if (game->drag_total_dist >= 12.0f && fabsf(game->drag_vel_accum) >= 0.03f) {
                /* Swipe/flick spin in the exact direction and power of the finger! */
                float dir = (game->drag_vel_accum >= 0.0f) ? 1.0f : -1.0f;
                float power = fminf(1.0f, 0.35f + fabsf(game->drag_vel_accum) * 1.6f);
                bottle_game_spin(game, dir, power);
            } else if (game->drag_total_dist < 12.0f) {
                /* Quick tap directly on the bottle launches a lively randomized spin! */
                bottle_game_spin(game, 0.0f, 0.0f);
            }
        }
    }
}

void bottle_game_update(bottle_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    ++game->state.tick;
    ++game->state.phase_ticks;

    /* Decay stored drag velocity if the finger pauses on the tabletop */
    if (game->drag_active) {
        ++game->drag_idle_ticks;
        if (game->drag_idle_ticks >= 2U) {
            game->drag_vel_accum *= 0.65f;
            if (fabsf(game->drag_vel_accum) < 0.005f) {
                game->drag_vel_accum = 0.0f;
            }
        }
    }

    if (game->sfx_hold > 0U) {
        --game->sfx_hold;
        if (game->sfx_hold == 0U) {
            game->state.sfx = APP_BOTTLE_SFX_NONE;
        }
    }

    if (game->state.phase == APP_BOTTLE_PHASE_IDLE) {
        /* Gentle ambient glass-glint rock while waiting on the table */
        if (!game->drag_active) {
            game->state.roll_rad = 0.25f * sinf((float)game->state.tick * 0.06f);
        }
        game->state.speed_norm = 0.0f;
        return;
    }

    if (game->state.phase == APP_BOTTLE_PHASE_SPINNING) {
        game->state.angle_rad += game->state.angular_vel;
        game->state.roll_rad = normalize_angle(game->state.roll_rad + game->state.angular_vel * 1.85f);
        update_angle_readout(game);

        /* Audio + haptic tick every 45 degrees (8 notches per revolution) for suspense */
        int32_t notch = (int32_t)floorf(game->state.angle_rad / (PI_F * 0.25f));
        if (notch != game->last_notch) {
            game->last_notch = notch;
            game->alt_tick = !game->alt_tick;
            emit_sfx(game, game->alt_tick ? APP_BOTTLE_SFX_TICK_1 : APP_BOTTLE_SFX_TICK_2);
            uint8_t h_str = (uint8_t)(22U + (uint8_t)(game->state.speed_norm * 18.0f));
            emit_haptic_pulse(game, h_str, 11U);
        }

        /* Realistic viscous + dry-tabletop deceleration */
        float v = game->state.angular_vel * game->friction;
        float dry = (fabsf(v) < 0.08f) ? 0.0018f : 0.0007f;
        if (v > dry) {
            v -= dry;
        } else if (v < -dry) {
            v += dry;
        } else {
            v = 0.0f;
        }
        game->state.angular_vel = v;
        game->state.speed_norm = fminf(1.0f, fabsf(v) / 0.85f);

        if (fabsf(v) < 0.007f && game->state.phase_ticks >= 24U) {
            game->state.angular_vel = 0.0f;
            game->state.speed_norm = 0.0f;
            game->state.phase = APP_BOTTLE_PHASE_RESULT;
            game->state.phase_ticks = 0U;
            ++game->state.spin_count;
            ++game->state.result_seq;
            update_angle_readout(game);
            emit_sfx(game, APP_BOTTLE_SFX_STOP);
            emit_haptic_double(game, 72U, 34U, 55U, 95U, 52U);
        }
        return;
    }

    /* APP_BOTTLE_PHASE_RESULT: subtle forward settle gleam without reverse unwind */
    if (!game->drag_active && game->state.phase_ticks < 18U) {
        float settle = 0.025f * expf(-0.18f * (float)game->state.phase_ticks);
        game->state.roll_rad = normalize_angle(game->state.roll_rad + settle);
    }
}

bottle_snapshot_t bottle_game_read(bottle_game_handle_t game)
{
    return game ? game->state : (bottle_snapshot_t) {
        0
    };
}
