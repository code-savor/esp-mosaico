// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "include/dice_game.h"

#define DEFAULT_PRNG_SEED 0x7D4A92C3U
#define PI_F 3.14159265358979323846f
#define TWO_PI_F 6.28318530717958647692f
#define HALF_PI_F 1.57079632679489661923f

/* High-pass linear acceleration thresholds in g units (BMI270 +-4g). */
#define IMU_SHAKE_START_G 0.35f
#define IMU_SHAKE_KEEP_G  0.20f

/* Full-screen expanded tabletop bounce half-extents (pixels from screen center). */
#define ARENA_FULL_BOUND_X 162.0f
#define ARENA_FULL_BOUND_Y 156.0f
#define MAX_LIN_SPEED 21.0f

/* Progressive slowdown tick schedule per face flip (sum = APP_DICE_ROLL_TICKS = 79). */
static const uint8_t s_roll_step_ticks[APP_DICE_ROLL_STEPS] = {5U, 7U, 10U, 14U, 19U, 24U};
static const float s_roll_step_hop[APP_DICE_ROLL_STEPS] = {0.66f, 0.52f, 0.38f, 0.25f, 0.15f, 0.08f};
static const uint8_t s_roll_step_haptic[APP_DICE_ROLL_STEPS] = {64U, 54U, 44U, 34U, 24U, 0U};

/* Four 90-degree orthogonal neighbors for each face (opposite faces sum to 7). */
static const uint8_t s_face_neighbors[7][4] = {
    [1] = {2U, 3U, 4U, 5U},
    [2] = {1U, 3U, 4U, 6U},
    [3] = {1U, 2U, 5U, 6U},
    [4] = {1U, 2U, 5U, 6U},
    [5] = {1U, 3U, 4U, 6U},
    [6] = {2U, 3U, 4U, 5U},
};

struct dice_game {
    uint16_t width;
    uint16_t height;
    uint32_t seed;
    app_dice_layout_t layout;
    dice_snapshot_t state;
    uint32_t rng_state;

    /* 2D bouncing velocity & 3D spin velocity */
    float lin_vx;
    float lin_vy;
    float bounce_vel;
    float vel_x;
    float vel_y;
    float vel_z;

    /* Multi-face decelerating roll sequence */
    uint8_t roll_faces[APP_DICE_ROLL_STEPS];
    uint8_t roll_step_idx;
    uint8_t roll_step_tick;
    float step_start_rx;
    float step_start_ry;
    float step_start_rz;
    float step_target_rx;
    float step_target_ry;
    float step_target_rz;
    float glide_start_px;
    float glide_start_py;

    /* High-pass gravity estimator for orientation-free shake detection */
    bool imu_initialized;
    float grav_x;
    float grav_y;
    float grav_z;
    float imu_peak_energy;
    float imu_dir_x;
    float imu_dir_y;
    float imu_dir_z;
    uint8_t imu_hot_samples;
    uint8_t still_ticks;
    bool sim_shake_held;
    uint8_t shake_sfx_cd;
    uint8_t shake_sfx_idx;

    uint8_t sfx_hold;
    bool was_pointer_down;
    bool home_requested;
};

static bool point_in_rect(int32_t x, int32_t y, app_dice_rect_t r)
{
    return x >= r.x && x < (r.x + r.width) && y >= r.y && y < (r.y + r.height);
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

static void mix_entropy(dice_game_handle_t game, uint32_t value)
{
    uint32_t mixed = game->rng_state ^ (value * 2654435761U);
    game->rng_state = mixed ? mixed : DEFAULT_PRNG_SEED;
}

static void emit_sfx(dice_game_handle_t game, app_dice_sfx_t sfx)
{
    if (!game || sfx == APP_DICE_SFX_NONE) {
        return;
    }
    game->state.sfx = sfx;
    game->sfx_hold = APP_DICE_SFX_HOLD_TICKS;
    ++game->state.sfx_serial;
}

static void emit_haptic_pulse(dice_game_handle_t game, uint8_t strength, uint16_t ms)
{
    if (!game || strength == 0U || ms == 0U) {
        return;
    }
    if (strength > 100U) {
        strength = 100U;
    }
    game->state.haptic_strength = strength;
    game->state.haptic_ms = ms;
    game->state.haptic_2nd_strength = 0U;
    game->state.haptic_gap_ms = 0U;
    game->state.haptic_2nd_ms = 0U;
    ++game->state.haptic_serial;
}

static void emit_haptic_pattern(dice_game_handle_t game, uint8_t s1, uint16_t ms1,
                                uint8_t s2, uint16_t gap_ms, uint16_t ms2)
{
    if (!game) {
        return;
    }
    game->state.haptic_strength = (s1 > 100U) ? 100U : s1;
    game->state.haptic_ms = ms1;
    game->state.haptic_2nd_strength = (s2 > 100U) ? 100U : s2;
    game->state.haptic_gap_ms = gap_ms;
    game->state.haptic_2nd_ms = ms2;
    ++game->state.haptic_serial;
}

static void emit_shake_rattle(dice_game_handle_t game, uint8_t haptic_str, uint16_t haptic_ms)
{
    if (game->shake_sfx_cd == 0U) {
        emit_sfx(game, (app_dice_sfx_t)(APP_DICE_SFX_SHAKE_1 + (game->shake_sfx_idx % 3U)));
        ++game->shake_sfx_idx;
        game->shake_sfx_cd = 4U;
    }
    if (haptic_str > 0U) {
        emit_haptic_pulse(game, haptic_str, haptic_ms);
    }
}

static float wrap_angle_near(float target, float current, float extra_turns)
{
    float diff = fmodf(target - current, TWO_PI_F);
    if (diff > PI_F) {
        diff -= TWO_PI_F;
    } else if (diff < -PI_F) {
        diff += TWO_PI_F;
    }
    return current + diff + extra_turns * TWO_PI_F;
}

static void recompute_winners(dice_game_handle_t game)
{
    uint8_t best = 0U;
    for (uint8_t i = 0U; i < game->state.player_count; ++i) {
        if (game->state.player_rolls[i] > best) {
            best = game->state.player_rolls[i];
        }
    }
    uint8_t mask = 0U;
    uint8_t count = 0U;
    if (best > 0U) {
        for (uint8_t i = 0U; i < game->state.player_count; ++i) {
            if (game->state.player_rolls[i] == best) {
                mask |= (uint8_t)(1U << i);
                ++count;
            }
        }
    }
    game->state.highest_roll = best;
    game->state.winner_mask = mask;
    game->state.winner_count = count;
}

void app_dice_face_angles(uint8_t face, float *out_rx, float *out_ry, float *out_rz)
{
    float rx = 0.0f;
    float ry = 0.0f;
    float rz = 0.0f;
    switch (face) {
    case 1: rx = 0.0f;       ry = 0.0f;       rz = 0.0f; break;
    case 2: rx = 0.0f;       ry = -HALF_PI_F; rz = 0.0f; break;
    case 3: rx = HALF_PI_F;  ry = 0.0f;       rz = 0.0f; break;
    case 4: rx = -HALF_PI_F; ry = 0.0f;       rz = 0.0f; break;
    case 5: rx = 0.0f;       ry = HALF_PI_F;  rz = 0.0f; break;
    case 6: rx = 0.0f;       ry = PI_F;       rz = 0.0f; break;
    default: break;
    }
    if (out_rx) {
        *out_rx = rx;
    }
    if (out_ry) {
        *out_ry = ry;
    }
    if (out_rz) {
        *out_rz = rz;
    }
}

static void prepare_roll_step(dice_game_handle_t game, uint8_t step_idx)
{
    game->roll_step_idx = step_idx;
    game->roll_step_tick = 0U;
    game->state.roll_step = step_idx;

    game->step_start_rx = game->state.rot_x;
    game->step_start_ry = game->state.rot_y;
    game->step_start_rz = game->state.rot_z;

    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    uint8_t face = game->roll_faces[step_idx];
    app_dice_face_angles(face, &tx, &ty, &tz);

    /* First step adds a brisk spin; later steps are clean 90-degree face-to-face tips! */
    float extra = (step_idx == 0U) ? 1.0f : 0.0f;
    game->step_target_rx = wrap_angle_near(tx, game->step_start_rx, extra);
    game->step_target_ry = wrap_angle_near(ty, game->step_start_ry, extra);
    game->step_target_rz = wrap_angle_near(tz, game->step_start_rz, 0.0f);

    if (step_idx == 3U) {
        /* Capture current position to glide smoothly to center during final 3 slow flips. */
        game->glide_start_px = game->state.pos_x;
        game->glide_start_py = game->state.pos_y;
    }
}

static void start_shaking(dice_game_handle_t game)
{
    game->state.phase = APP_DICE_PHASE_SHAKING;
    game->state.phase_ticks = 0U;
    game->still_ticks = 0U;
    game->shake_sfx_cd = 0U;

    uint32_t r = next_u32(&game->rng_state);
    float ang = (float)(r & 255U) * (TWO_PI_F / 256.0f);
    game->lin_vx = cosf(ang) * 12.5f;
    game->lin_vy = sinf(ang) * 11.0f;
    game->bounce_vel = 0.26f;
    game->vel_x = 0.36f;
    game->vel_y = 0.44f;
    game->vel_z = 0.26f;
    game->state.shake_level = 0.85f;
    emit_shake_rattle(game, 58U, 24U);
}

static void start_rolling(dice_game_handle_t game)
{
    uint32_t seed_mix = game->state.tick + (uint32_t)game->state.current_player * 17U +
                        (uint32_t)(int32_t)(game->state.rot_x * 1000.0f) +
                        (uint32_t)(int32_t)(game->state.pos_x * 100.0f);
    mix_entropy(game, seed_mix ^ (uint32_t)(int32_t)(game->state.rot_y * 1000.0f));

    /* Build a 6-step adjacent-face chain ending on the newly rolled winning face. */
    uint8_t cur = (uint8_t)(1U + (next_u32(&game->rng_state) % 6U));
    uint8_t prev = 0U;
    for (int i = 0; i < APP_DICE_ROLL_STEPS; ++i) {
        uint8_t pick = s_face_neighbors[cur][next_u32(&game->rng_state) & 3U];
        if (pick == prev) {
            pick = s_face_neighbors[cur][(next_u32(&game->rng_state) + 1U) & 3U];
        }
        prev = cur;
        cur = pick;
        game->roll_faces[i] = cur;
    }

    game->state.active_face = game->roll_faces[APP_DICE_ROLL_STEPS - 1];
    game->state.phase = APP_DICE_PHASE_ROLLING;
    game->state.phase_ticks = 0U;
    game->state.shake_level = 0.0f;
    game->glide_start_px = game->state.pos_x;
    game->glide_start_py = game->state.pos_y;

    prepare_roll_step(game, 0U);
    emit_sfx(game, APP_DICE_SFX_ROLL_1);
    emit_haptic_pulse(game, 65U, 24U);
}

static void finish_roll_land(dice_game_handle_t game)
{
    uint8_t face = game->state.active_face;
    if (face < 1U || face > 6U) {
        face = 1U;
        game->state.active_face = 1U;
    }
    app_dice_face_angles(face, &game->state.rot_x, &game->state.rot_y, &game->state.rot_z);
    game->state.pos_x = 0.0f;
    game->state.pos_y = 0.0f;
    game->state.bounce_height = 0.0f;
    game->state.phase = APP_DICE_PHASE_RESULT;
    game->state.phase_ticks = 0U;

    if (game->state.current_player < game->state.player_count) {
        game->state.player_rolls[game->state.current_player] = face;
    }
    recompute_winners(game);
    ++game->state.result_seq;
    emit_sfx(game, (app_dice_sfx_t)(APP_DICE_SFX_FACE_1 + (face - 1U)));

    if (face == 6U) {
        emit_haptic_pattern(game, 85U, 35U, 95U, 50U, 55U);
    } else if (face >= 4U) {
        emit_haptic_pulse(game, 72U, 34U);
    } else {
        emit_haptic_pulse(game, 55U, 28U);
    }
}

static void advance_after_result(dice_game_handle_t game)
{
    if (game->state.current_player + 1U < game->state.player_count) {
        ++game->state.current_player;
        game->state.phase = APP_DICE_PHASE_READY;
        game->state.phase_ticks = 0U;
        game->state.pos_x = 0.0f;
        game->state.pos_y = 0.0f;
        game->imu_hot_samples = 0U;
        game->still_ticks = 0U;
        emit_sfx(game, APP_DICE_SFX_SELECT);
        emit_haptic_pulse(game, 32U, 15U);
    } else {
        game->state.phase = APP_DICE_PHASE_SUMMARY;
        game->state.phase_ticks = 0U;
        emit_sfx(game, APP_DICE_SFX_WINNER);
        emit_haptic_pattern(game, 80U, 45U, 95U, 60U, 70U);
    }
}

static void step_bouncing_dice(dice_game_handle_t game, bool actively_shaking)
{
    if (actively_shaking) {
        if (game->sim_shake_held) {
            float t = (float)game->state.phase_ticks;
            game->lin_vx += cosf(t * 0.65f) * 4.4f;
            game->lin_vy += sinf(t * 0.85f) * 4.2f;
            game->vel_x = 0.34f + 0.14f * sinf(t * 0.7f);
            game->vel_y = 0.42f + 0.16f * cosf(t * 0.55f);
            game->vel_z = 0.24f * sinf(t * 0.9f);
        } else {
            /* Steer gently with IMU while preserving energetic cross-screen momentum! */
            game->lin_vx += game->imu_dir_x * 3.5f;
            game->lin_vy -= game->imu_dir_y * 3.5f;
            float cur_spd = sqrtf(game->lin_vx * game->lin_vx + game->lin_vy * game->lin_vy);
            if (cur_spd < 13.5f) {
                if (cur_spd > 0.5f) {
                    float boost = 14.0f / cur_spd;
                    game->lin_vx *= boost;
                    game->lin_vy *= boost;
                } else {
                    uint32_t r = next_u32(&game->rng_state);
                    float a = (float)(r & 255U) * (TWO_PI_F / 256.0f);
                    game->lin_vx = cosf(a) * 14.5f;
                    game->lin_vy = sinf(a) * 14.5f;
                }
            }
            game->vel_x = 0.28f + fminf(0.45f, fabsf(game->imu_dir_y) * 0.40f) *
                          (game->imu_dir_y >= 0.0f ? 1.0f : -1.0f);
            game->vel_y = 0.32f + fminf(0.48f, fabsf(game->imu_dir_x) * 0.40f) *
                          (game->imu_dir_x >= 0.0f ? 1.0f : -1.0f);
            game->vel_z = 0.20f + fminf(0.32f, fabsf(game->imu_dir_z) * 0.30f) *
                          (game->imu_dir_z >= 0.0f ? 1.0f : -1.0f);
        }
    } else {
        game->lin_vx *= 0.92f;
        game->lin_vy *= 0.92f;
    }

    float spd = sqrtf(game->lin_vx * game->lin_vx + game->lin_vy * game->lin_vy);
    if (spd > MAX_LIN_SPEED) {
        float s = MAX_LIN_SPEED / spd;
        game->lin_vx *= s;
        game->lin_vy *= s;
        spd = MAX_LIN_SPEED;
    }

    /* Bounce bounds grow dynamically as arena expands to full 480x480 screen! */
    float bx = 132.0f + (ARENA_FULL_BOUND_X - 132.0f) * game->state.arena_expand;
    float by = 80.0f + (ARENA_FULL_BOUND_Y - 80.0f) * game->state.arena_expand;

    game->state.pos_x += game->lin_vx;
    game->state.pos_y += game->lin_vy;
    bool hit_wall = false;

    if (game->state.pos_x > bx) {
        game->state.pos_x = bx;
        game->lin_vx = -fabsf(game->lin_vx) * 0.86f - 2.4f;
        game->vel_y = -game->vel_y * 1.05f;
        hit_wall = true;
    } else if (game->state.pos_x < -bx) {
        game->state.pos_x = -bx;
        game->lin_vx = fabsf(game->lin_vx) * 0.86f + 2.4f;
        game->vel_y = -game->vel_y * 1.05f;
        hit_wall = true;
    }

    if (game->state.pos_y > by) {
        game->state.pos_y = by;
        game->lin_vy = -fabsf(game->lin_vy) * 0.86f - 2.2f;
        game->vel_x = -game->vel_x * 1.05f;
        hit_wall = true;
    } else if (game->state.pos_y < -by) {
        game->state.pos_y = -by;
        game->lin_vy = fabsf(game->lin_vy) * 0.86f + 2.2f;
        game->vel_x = -game->vel_x * 1.05f;
        hit_wall = true;
    }

    game->bounce_vel -= 0.045f;
    game->state.bounce_height += game->bounce_vel;
    if (game->state.bounce_height <= 0.0f) {
        game->state.bounce_height = 0.0f;
        if (actively_shaking) {
            game->bounce_vel = 0.22f + 0.14f * game->state.shake_level;
            emit_shake_rattle(game, 45U, 16U);
        } else {
            game->bounce_vel = fabsf(game->bounce_vel) * 0.55f;
        }
    } else if (game->state.bounce_height > 1.0f) {
        game->state.bounce_height = 1.0f;
        game->bounce_vel = -0.10f;
    }

    if (hit_wall) {
        ++game->state.wall_hit_seq;
        game->state.wall_hit_x = game->state.pos_x;
        game->state.wall_hit_y = game->state.pos_y;
        uint8_t h_str = (uint8_t)(58U + (uint32_t)((spd / MAX_LIN_SPEED) * 32.0f));
        emit_shake_rattle(game, h_str, 24U);
    }

    game->state.rot_x += game->vel_x;
    game->state.rot_y += game->vel_y;
    game->state.rot_z += game->vel_z;
}

static void step_decelerating_roll(dice_game_handle_t game)
{
    uint8_t idx = game->roll_step_idx;
    if (idx >= APP_DICE_ROLL_STEPS) {
        finish_roll_land(game);
        return;
    }

    ++game->roll_step_tick;
    uint8_t dur = s_roll_step_ticks[idx];
    float u = (float)game->roll_step_tick / (float)dur;
    if (u > 1.0f) {
        u = 1.0f;
    }

    /* Smooth S-curve with gentle overshoot wobble on the very last slow settle! */
    float ease;
    if (idx == APP_DICE_ROLL_STEPS - 1U) {
        float inv = 1.0f - u;
        float base = 1.0f - inv * inv * inv;
        float wobble = 0.08f * sinf(u * 2.5f * PI_F) * inv * inv;
        ease = base + wobble;
    } else {
        ease = u * u * (3.0f - 2.0f * u);
    }

    game->state.rot_x = game->step_start_rx + (game->step_target_rx - game->step_start_rx) * ease;
    game->state.rot_y = game->step_start_ry + (game->step_target_ry - game->step_start_ry) * ease;
    game->state.rot_z = game->step_start_rz + (game->step_target_rz - game->step_start_rz) * ease;
    game->state.bounce_height = sinf(u * PI_F) * s_roll_step_hop[idx];

    /* Coast & bounce during first 3 steps, then smoothly glide to center on final 3 steps! */
    if (idx < 3U) {
        game->lin_vx *= 0.90f;
        game->lin_vy *= 0.90f;
        game->state.pos_x += game->lin_vx;
        game->state.pos_y += game->lin_vy;
        if (game->state.pos_x > ARENA_FULL_BOUND_X) {
            game->state.pos_x = ARENA_FULL_BOUND_X;
            game->lin_vx = -fabsf(game->lin_vx) * 0.75f;
        } else if (game->state.pos_x < -ARENA_FULL_BOUND_X) {
            game->state.pos_x = -ARENA_FULL_BOUND_X;
            game->lin_vx = fabsf(game->lin_vx) * 0.75f;
        }
        if (game->state.pos_y > ARENA_FULL_BOUND_Y) {
            game->state.pos_y = ARENA_FULL_BOUND_Y;
            game->lin_vy = -fabsf(game->lin_vy) * 0.75f;
        } else if (game->state.pos_y < -ARENA_FULL_BOUND_Y) {
            game->state.pos_y = -ARENA_FULL_BOUND_Y;
            game->lin_vy = fabsf(game->lin_vy) * 0.75f;
        }
    } else {
        /* Compute normalized progress across steps 3, 4, 5 (14 + 19 + 24 = 57 ticks) */
        uint32_t elapsed = game->roll_step_tick;
        for (uint8_t k = 3U; k < idx; ++k) {
            elapsed += s_roll_step_ticks[k];
        }
        float total = (float)(s_roll_step_ticks[3] + s_roll_step_ticks[4] + s_roll_step_ticks[5]);
        float g = fminf(1.0f, (float)elapsed / total);
        float inv_g = 1.0f - g;
        game->state.pos_x = game->glide_start_px * inv_g * inv_g;
        game->state.pos_y = game->glide_start_py * inv_g * inv_g;
    }

    if (game->roll_step_tick >= dur) {
        ++game->state.roll_flip_seq;
        if (idx + 1U < APP_DICE_ROLL_STEPS) {
            /* Lock exact face angles & kick next slower face tumble */
            game->state.rot_x = game->step_target_rx;
            game->state.rot_y = game->step_target_ry;
            game->state.rot_z = game->step_target_rz;
            uint8_t next_idx = (uint8_t)(idx + 1U);
            prepare_roll_step(game, next_idx);

            if (next_idx == APP_DICE_ROLL_STEPS - 1U) {
                emit_sfx(game, APP_DICE_SFX_LAND);
            } else {
                emit_sfx(game, (next_idx & 1U) ? APP_DICE_SFX_ROLL_2 : APP_DICE_SFX_ROLL_1);
            }
            emit_haptic_pulse(game, s_roll_step_haptic[idx], (uint16_t)(22U - idx * 2U));
        } else {
            finish_roll_land(game);
        }
    }
}

app_dice_layout_t app_dice_compute_layout(uint16_t width, uint16_t height)
{
    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;
    app_dice_layout_t layout = {0};

    int32_t pm_size = (w * 64) / 480;
    int32_t pm_y = (h * 274) / 480;
    layout.minus_button = (app_dice_rect_t) {
        .x = (w * 74) / 480, .y = pm_y, .width = pm_size, .height = pm_size,
    };
    layout.plus_button = (app_dice_rect_t) {
        .x = w - (w * 74) / 480 - pm_size, .y = pm_y, .width = pm_size, .height = pm_size,
    };

    int32_t start_w = (w * 256) / 480;
    int32_t start_h = (h * 58) / 480;
    layout.start_button = (app_dice_rect_t) {
        .x = (w - start_w) / 2, .y = (h * 362) / 480, .width = start_w, .height = start_h,
    };

    int32_t next_w = (w * 264) / 480;
    int32_t next_h = (h * 54) / 480;
    layout.next_button = (app_dice_rect_t) {
        .x = (w - next_w) / 2, .y = (h * 366) / 480, .width = next_w, .height = next_h,
    };

    int32_t sum_w = (w * 176) / 480;
    int32_t sum_h = (h * 56) / 480;
    int32_t sum_gap = (w * 16) / 480;
    int32_t sum_x0 = (w - (sum_w * 2 + sum_gap)) / 2;
    layout.summary_replay_btn = (app_dice_rect_t) {
        .x = sum_x0, .y = (h * 362) / 480, .width = sum_w, .height = sum_h,
    };
    layout.summary_setup_btn = (app_dice_rect_t) {
        .x = sum_x0 + sum_w + sum_gap, .y = (h * 362) / 480, .width = sum_w, .height = sum_h,
    };

    int32_t pill_y = (h * 438) / 480;
    int32_t pill_h = (h * 28) / 480;
    int32_t pill_w = (w * 112) / 480;
    int32_t pill_gap = (w * 16) / 480;
    int32_t pill_x0 = (w - (pill_w * 2 + pill_gap)) / 2;

    layout.home_button = (app_dice_rect_t) {
        .x = pill_x0, .y = pill_y, .width = pill_w, .height = pill_h,
    };
    layout.setup_footer_btn = (app_dice_rect_t) {
        .x = pill_x0 + pill_w + pill_gap, .y = pill_y, .width = pill_w, .height = pill_h,
    };
    layout.lang_button = (app_dice_rect_t) {0, 0, 0, 0};
    return layout;
}

const char *app_dice_sfx_name(app_dice_sfx_t sfx)
{
    switch (sfx) {
    case APP_DICE_SFX_SELECT:  return "select";
    case APP_DICE_SFX_SHAKE_1: return "shake_1";
    case APP_DICE_SFX_SHAKE_2: return "shake_2";
    case APP_DICE_SFX_SHAKE_3: return "shake_3";
    case APP_DICE_SFX_ROLL_1:  return "roll_1";
    case APP_DICE_SFX_ROLL_2:  return "roll_2";
    case APP_DICE_SFX_LAND:    return "land";
    case APP_DICE_SFX_FACE_1:  return "face_1";
    case APP_DICE_SFX_FACE_2:  return "face_2";
    case APP_DICE_SFX_FACE_3:  return "face_3";
    case APP_DICE_SFX_FACE_4:  return "face_4";
    case APP_DICE_SFX_FACE_5:  return "face_5";
    case APP_DICE_SFX_FACE_6:  return "face_6";
    case APP_DICE_SFX_WINNER:  return "winner";
    default:                   return "";
    }
}

dice_game_handle_t dice_game_create(uint16_t width, uint16_t height, uint32_t seed)
{
    if (!width || !height) {
        return NULL;
    }
    dice_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return NULL;
    }
    game->width = width;
    game->height = height;
    game->seed = seed;
    game->layout = app_dice_compute_layout(width, height);
    game->state.lang = APP_DICE_LANG_KO;
    dice_game_reset(game);
    game->state.sfx = APP_DICE_SFX_NONE;
    game->sfx_hold = 0U;
    game->state.sfx_serial = 0U;
    game->state.haptic_serial = 0U;
    return game;
}

void dice_game_destroy(dice_game_handle_t *handle)
{
    if (handle) {
        free(*handle);
        *handle = NULL;
    }
}

void dice_game_reset(dice_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_dice_lang_t lang = game->state.lang;
    uint32_t sfx_serial = game->state.sfx_serial;
    uint32_t haptic_serial = game->state.haptic_serial;
    game->state = (dice_snapshot_t) {
        .lang = lang,
        .phase = APP_DICE_PHASE_SETUP,
        .player_count = 2U,
        .active_face = 6U,
        .rot_x = 0.45f,
        .rot_y = 0.65f,
        .rot_z = 0.15f,
        .sfx_serial = sfx_serial,
        .haptic_serial = haptic_serial,
    };
    game->rng_state = game->seed ? game->seed : DEFAULT_PRNG_SEED;
    game->lin_vx = 0.0f;
    game->lin_vy = 0.0f;
    game->bounce_vel = 0.0f;
    game->vel_x = 0.0f;
    game->vel_y = 0.0f;
    game->vel_z = 0.0f;
    game->imu_peak_energy = 0.0f;
    game->imu_hot_samples = 0U;
    game->still_ticks = 0U;
    game->sim_shake_held = false;
    game->was_pointer_down = false;
    game->home_requested = false;
    game->sfx_hold = 0U;
    emit_sfx(game, APP_DICE_SFX_SELECT);
}

void dice_game_enter_setup(dice_game_handle_t game)
{
    if (!game) {
        return;
    }
    uint8_t count = game->state.player_count;
    if (count < APP_DICE_MIN_PLAYERS || count > APP_DICE_MAX_PLAYERS) {
        count = 2U;
    }
    dice_game_reset(game);
    game->state.player_count = count;
}

void dice_game_adjust_players(dice_game_handle_t game, int32_t delta)
{
    if (!game || game->state.paused || game->state.phase != APP_DICE_PHASE_SETUP || delta == 0) {
        return;
    }
    int32_t next = (int32_t)game->state.player_count + delta;
    if (next < APP_DICE_MIN_PLAYERS) {
        next = APP_DICE_MIN_PLAYERS;
    } else if (next > APP_DICE_MAX_PLAYERS) {
        next = APP_DICE_MAX_PLAYERS;
    }
    if ((uint8_t)next != game->state.player_count) {
        game->state.player_count = (uint8_t)next;
        emit_sfx(game, APP_DICE_SFX_SELECT);
        emit_haptic_pulse(game, 28U, 14U);
    }
}

void dice_game_start_match(dice_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    memset(game->state.player_rolls, 0, sizeof(game->state.player_rolls));
    game->state.current_player = 0U;
    game->state.highest_roll = 0U;
    game->state.winner_mask = 0U;
    game->state.winner_count = 0U;
    game->state.active_face = 1U;
    app_dice_face_angles(1U, &game->state.rot_x, &game->state.rot_y, &game->state.rot_z);
    game->state.arena_expand = 0.0f;
    game->state.pos_x = 0.0f;
    game->state.pos_y = 0.0f;
    game->state.bounce_height = 0.0f;
    game->state.shake_level = 0.0f;
    game->state.phase = APP_DICE_PHASE_READY;
    game->state.phase_ticks = 0U;
    game->lin_vx = 0.0f;
    game->lin_vy = 0.0f;
    game->bounce_vel = 0.0f;
    game->imu_hot_samples = 0U;
    game->still_ticks = 0U;
    game->sim_shake_held = false;
    emit_sfx(game, APP_DICE_SFX_SELECT);
    emit_haptic_pulse(game, 40U, 18U);
}

void dice_game_set_lang(dice_game_handle_t game, app_dice_lang_t lang, bool silent)
{
    if (!game) {
        return;
    }
    app_dice_lang_t target = (lang == APP_DICE_LANG_EN) ? APP_DICE_LANG_EN : APP_DICE_LANG_KO;
    if (game->state.lang != target) {
        game->state.lang = target;
        if (!silent) {
            emit_sfx(game, APP_DICE_SFX_SELECT);
            emit_haptic_pulse(game, 25U, 12U);
        }
    }
}

void dice_game_toggle_lang(dice_game_handle_t game)
{
    if (!game) {
        return;
    }
    dice_game_set_lang(game, game->state.lang == APP_DICE_LANG_KO ? APP_DICE_LANG_EN : APP_DICE_LANG_KO, false);
}

void dice_game_set_paused(dice_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
    }
}

void dice_game_set_imu(dice_game_handle_t game, float ax, float ay, float az)
{
    if (!game || !isfinite(ax) || !isfinite(ay) || !isfinite(az)) {
        return;
    }
    if (!game->imu_initialized) {
        game->grav_x = ax;
        game->grav_y = ay;
        game->grav_z = az;
        game->imu_initialized = true;
        return;
    }

    game->grav_x = game->grav_x * 0.82f + ax * 0.18f;
    game->grav_y = game->grav_y * 0.82f + ay * 0.18f;
    game->grav_z = game->grav_z * 0.82f + az * 0.18f;

    float lx = ax - game->grav_x;
    float ly = ay - game->grav_y;
    float lz = az - game->grav_z;
    float linear_mag = sqrtf(lx * lx + ly * ly + lz * lz);

    float total_mag = sqrtf(ax * ax + ay * ay + az * az);
    float mag_dev = fabsf(total_mag - 1.0f);
    float energy = (linear_mag > mag_dev) ? linear_mag : mag_dev;

    if (energy > game->imu_peak_energy) {
        game->imu_peak_energy = energy;
        game->imu_dir_x = lx;
        game->imu_dir_y = ly;
        game->imu_dir_z = lz;
    }

    if (energy > 0.12f) {
        uint32_t bits = ((uint32_t)(int32_t)(lx * 1024.0f) << 16) ^
                        ((uint32_t)(int32_t)(ly * 1024.0f) << 8) ^
                        (uint32_t)(int32_t)(lz * 1024.0f);
        mix_entropy(game, bits ^ game->state.tick);
    }
}

void dice_game_set_sim_shake(dice_game_handle_t game, bool held)
{
    if (!game || (game->state.paused && held)) {
        return;
    }
    game->sim_shake_held = held;
    if (held && game->state.phase == APP_DICE_PHASE_READY) {
        start_shaking(game);
    }
}

void dice_game_confirm(dice_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    if (game->state.phase == APP_DICE_PHASE_SETUP) {
        dice_game_start_match(game);
    } else if (game->state.phase == APP_DICE_PHASE_RESULT) {
        advance_after_result(game);
    } else if (game->state.phase == APP_DICE_PHASE_SUMMARY) {
        dice_game_start_match(game);
    }
}

void dice_game_clear_pointer(dice_game_handle_t game)
{
    if (!game) {
        return;
    }
    game->was_pointer_down = false;
    game->state.pointer_down = false;
    game->state.home_pressed = false;
    game->state.minus_pressed = false;
    game->state.plus_pressed = false;
    game->state.start_pressed = false;
    game->state.next_pressed = false;
    game->state.replay_pressed = false;
    game->state.setup_btn_pressed = false;
    game->state.lang_pressed = false;
}

bool dice_game_consume_home_request(dice_game_handle_t game)
{
    if (!game || !game->home_requested) {
        return false;
    }
    game->home_requested = false;
    return true;
}

void dice_game_set_pointer(dice_game_handle_t game, int32_t x, int32_t y, bool pressed)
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
            dice_game_clear_pointer(game);
        }
        return;
    }

    /* Ignore footer buttons while full-screen rolling arena is expanded */
    bool full_arena = (game->state.phase == APP_DICE_PHASE_SHAKING ||
                       game->state.phase == APP_DICE_PHASE_ROLLING);
    bool show_setup_btn = (!full_arena &&
                           game->state.phase != APP_DICE_PHASE_SETUP &&
                           game->state.phase != APP_DICE_PHASE_SUMMARY);
    app_dice_rect_t active_home_btn = game->layout.home_button;
    if (!show_setup_btn) {
        active_home_btn.x = ((int32_t)game->width - active_home_btn.width) / 2;
    }

    if (just_pressed) {
        mix_entropy(game, ((uint32_t)cx << 16) ^ (uint32_t)cy ^ game->state.tick);
        game->state.home_pressed = (!full_arena) && point_in_rect(cx, cy, active_home_btn);
        game->state.lang_pressed = false;
        game->state.minus_pressed = false;
        game->state.plus_pressed = false;
        game->state.start_pressed = false;
        game->state.next_pressed = false;
        game->state.replay_pressed = false;
        game->state.setup_btn_pressed = false;

        if (game->state.phase == APP_DICE_PHASE_SETUP) {
            game->state.minus_pressed = point_in_rect(cx, cy, game->layout.minus_button);
            game->state.plus_pressed = point_in_rect(cx, cy, game->layout.plus_button);
            game->state.start_pressed = point_in_rect(cx, cy, game->layout.start_button);
        } else if (game->state.phase == APP_DICE_PHASE_RESULT) {
            game->state.setup_btn_pressed = point_in_rect(cx, cy, game->layout.setup_footer_btn);
            game->state.next_pressed = point_in_rect(cx, cy, game->layout.next_button);
        } else if (game->state.phase == APP_DICE_PHASE_SUMMARY) {
            game->state.replay_pressed = point_in_rect(cx, cy, game->layout.summary_replay_btn);
            game->state.setup_btn_pressed = point_in_rect(cx, cy, game->layout.summary_setup_btn);
        } else if (!full_arena) {
            game->state.setup_btn_pressed = point_in_rect(cx, cy, game->layout.setup_footer_btn);
        }
    } else if (just_released) {
        bool prev_home = game->state.home_pressed;
        bool prev_minus = game->state.minus_pressed;
        bool prev_plus = game->state.plus_pressed;
        bool prev_start = game->state.start_pressed;
        bool prev_next = game->state.next_pressed;
        bool prev_replay = game->state.replay_pressed;
        bool prev_setup = game->state.setup_btn_pressed;

        game->state.home_pressed = false;
        game->state.lang_pressed = false;
        game->state.minus_pressed = false;
        game->state.plus_pressed = false;
        game->state.start_pressed = false;
        game->state.next_pressed = false;
        game->state.replay_pressed = false;
        game->state.setup_btn_pressed = false;

        if (prev_home && !full_arena && point_in_rect(cx, cy, active_home_btn)) {
            game->home_requested = true;
            return;
        }

        if (game->state.phase == APP_DICE_PHASE_SETUP) {
            if (prev_minus && point_in_rect(cx, cy, game->layout.minus_button)) {
                dice_game_adjust_players(game, -1);
            } else if (prev_plus && point_in_rect(cx, cy, game->layout.plus_button)) {
                dice_game_adjust_players(game, 1);
            } else if (prev_start && point_in_rect(cx, cy, game->layout.start_button)) {
                dice_game_start_match(game);
            }
        } else if (game->state.phase == APP_DICE_PHASE_RESULT) {
            if (prev_setup && point_in_rect(cx, cy, game->layout.setup_footer_btn)) {
                dice_game_enter_setup(game);
            } else if (prev_next && point_in_rect(cx, cy, game->layout.next_button)) {
                advance_after_result(game);
            }
        } else if (game->state.phase == APP_DICE_PHASE_SUMMARY) {
            if (prev_replay && point_in_rect(cx, cy, game->layout.summary_replay_btn)) {
                dice_game_start_match(game);
            } else if (prev_setup && point_in_rect(cx, cy, game->layout.summary_setup_btn)) {
                dice_game_enter_setup(game);
            }
        } else if (!full_arena && prev_setup && point_in_rect(cx, cy, game->layout.setup_footer_btn)) {
            dice_game_enter_setup(game);
        }
    }
}

void dice_game_update(dice_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    ++game->state.tick;
    ++game->state.phase_ticks;

    if (game->sfx_hold > 0U) {
        --game->sfx_hold;
        if (game->sfx_hold == 0U) {
            game->state.sfx = APP_DICE_SFX_NONE;
        }
    }
    if (game->shake_sfx_cd > 0U) {
        --game->shake_sfx_cd;
    }

    /* Smoothly expand arena to full 480x480 during SHAKING/ROLLING, restore on RESULT! */
    float target_expand = (game->state.phase == APP_DICE_PHASE_SHAKING ||
                           game->state.phase == APP_DICE_PHASE_ROLLING) ? 1.0f : 0.0f;
    float diff = target_expand - game->state.arena_expand;
    if (fabsf(diff) < 0.01f) {
        game->state.arena_expand = target_expand;
    } else {
        game->state.arena_expand += diff * 0.26f;
    }

    float energy = game->imu_peak_energy;
    game->imu_peak_energy = 0.0f;
    bool sim_held = game->sim_shake_held;

    float target_level = sim_held ? 0.92f : fminf(1.0f, energy / 1.25f);
    game->state.shake_level = game->state.shake_level * 0.62f + target_level * 0.38f;

    switch (game->state.phase) {
    case APP_DICE_PHASE_SETUP:
        game->state.rot_x += 0.024f;
        game->state.rot_y += 0.036f;
        game->state.rot_z += 0.011f;
        game->state.bounce_height = 0.16f + 0.08f * sinf((float)game->state.tick * 0.09f);
        break;

    case APP_DICE_PHASE_READY:
        game->state.pos_x *= 0.85f;
        game->state.pos_y *= 0.85f;
        game->state.bounce_height = 0.08f + 0.05f * sinf((float)game->state.tick * 0.11f);
        if (sim_held) {
            start_shaking(game);
        } else if (energy >= 0.65f) {
            start_shaking(game);
        } else if (energy >= IMU_SHAKE_START_G) {
            ++game->imu_hot_samples;
            if (game->imu_hot_samples >= 2U) {
                start_shaking(game);
            }
        } else if (game->imu_hot_samples > 0U && (game->state.tick & 3U) == 0U) {
            --game->imu_hot_samples;
        }
        break;

    case APP_DICE_PHASE_SHAKING: {
        bool actively_shaking = sim_held || (energy >= IMU_SHAKE_KEEP_G);
        if (actively_shaking) {
            game->still_ticks = 0U;
        } else {
            ++game->still_ticks;
        }
        step_bouncing_dice(game, actively_shaking);

        if (game->state.phase_ticks >= APP_DICE_MIN_SHAKE_TICKS &&
            !sim_held &&
            game->still_ticks >= APP_DICE_STILL_STOP_TICKS) {
            start_rolling(game);
        }
        break;
    }

    case APP_DICE_PHASE_ROLLING:
        step_decelerating_roll(game);
        break;

    case APP_DICE_PHASE_RESULT:
        game->state.pos_x = 0.0f;
        game->state.pos_y = 0.0f;
        game->state.bounce_height = 0.0f;
        if (game->state.current_player + 1U < game->state.player_count &&
            game->state.phase_ticks >= APP_DICE_RESULT_RESHAKE_COOLDOWN) {
            if (energy >= 0.65f) {
                game->imu_hot_samples = 0U;
                ++game->state.current_player;
                start_shaking(game);
            } else if (energy >= IMU_SHAKE_START_G) {
                ++game->imu_hot_samples;
                if (game->imu_hot_samples >= 2U) {
                    game->imu_hot_samples = 0U;
                    ++game->state.current_player;
                    start_shaking(game);
                }
            } else if (game->imu_hot_samples > 0U && (game->state.tick & 3U) == 0U) {
                --game->imu_hot_samples;
            }
        }
        break;

    case APP_DICE_PHASE_SUMMARY:
        game->state.rot_x += 0.016f;
        game->state.rot_y += 0.028f;
        game->state.bounce_height = 0.12f + 0.06f * sinf((float)game->state.tick * 0.10f);
        break;
    }
}

dice_snapshot_t dice_game_read(dice_game_handle_t game)
{
    return game ? game->state : (dice_snapshot_t) {
        0
    };
}
