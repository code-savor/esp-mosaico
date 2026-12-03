// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "include/app_game_runtime.h"
#include "../app_game/include/app_game.h"
#include "private/bottle_view.h"
#include "private/cam_rps_view.h"
#include "private/dice_view.h"
#include "private/game_config.h"
#include "private/home_view.h"
#include "private/rps_view.h"
#include "raylib_lite_raylib.h"
#ifdef RAYLIB_LITE_GAME_NATIVE
#include "native_feedback.h"
#include "private/cam_vision.h"
#include "raylib_lite_game_audio.h"
#endif

typedef struct {
    app_game_handle_t game;
    app_party_home_layout_t home_layout;
    app_cam_rps_layout_t cam_rps_layout;
    app_bottle_layout_t bottle_layout;
    app_rps_layout_t rps_layout;
    app_dice_layout_t dice_layout;
    cam_rps_view_state_t cam_rps_view;
    bottle_view_state_t bottle_view;
    rps_view_state_t rps_view;
    dice_view_state_t dice_view;
    int32_t active_track_id;
    bool has_active_track;
    bool prev_left;
    bool prev_right;
    bool prev_confirm;
    bool prev_lang;
    bool prev_pause;
    bool prev_reset;
    app_party_mode_t last_mode;
#ifndef RAYLIB_LITE_GAME_NATIVE
    /* Host simulator mock vision gesture cycle (Left/Right in CAM_RPS mode) */
    uint8_t sim_cam_gesture;
    uint32_t sim_cam_seq;
#else
    bool audio_initialized;
    uint32_t last_sfx_serial;
    uint32_t last_haptic_serial;
    Sound native_sounds[APP_PARTY_SFX_COUNT];
#endif
} host_state_t;

#ifdef RAYLIB_LITE_GAME_NATIVE
static const char *const s_native_sound_paths[APP_PARTY_SFX_COUNT] = {
    [APP_PARTY_SFX_NONE]        = NULL,
    [APP_PARTY_SFX_SELECT]      = "select.sound",
    [APP_PARTY_SFX_COUNTDOWN_1] = "countdown_1.sound",
    [APP_PARTY_SFX_COUNTDOWN_2] = "countdown_2.sound",
    [APP_PARTY_SFX_COUNTDOWN_3] = "countdown_3.sound",
    [APP_PARTY_SFX_WIN]         = "win.sound",
    [APP_PARTY_SFX_LOSE]        = "lose.sound",
    [APP_PARTY_SFX_DRAW]        = "draw.sound",
    [APP_PARTY_SFX_MATCH_WIN]   = "match_win.sound",
    [APP_PARTY_SFX_MATCH_LOSE]  = "match_lose.sound",
    [APP_PARTY_SFX_RESET]       = "reset.sound",
    [APP_PARTY_SFX_SHAKE_1]     = "shake_1.sound",
    [APP_PARTY_SFX_SHAKE_2]     = "shake_2.sound",
    [APP_PARTY_SFX_SHAKE_3]     = "shake_3.sound",
    [APP_PARTY_SFX_ROLL_1]      = "roll_1.sound",
    [APP_PARTY_SFX_ROLL_2]      = "roll_2.sound",
    [APP_PARTY_SFX_LAND]        = "land.sound",
    [APP_PARTY_SFX_FACE_1]      = "face_1.sound",
    [APP_PARTY_SFX_FACE_2]      = "face_2.sound",
    [APP_PARTY_SFX_FACE_3]      = "face_3.sound",
    [APP_PARTY_SFX_FACE_4]      = "face_4.sound",
    [APP_PARTY_SFX_FACE_5]      = "face_5.sound",
    [APP_PARTY_SFX_FACE_6]      = "face_6.sound",
    [APP_PARTY_SFX_WINNER]      = "winner.sound",
};

static void native_audio_init(host_state_t *state)
{
    raylib_lite_native_feedback_init();
    state->last_haptic_serial = 0U;
    raylib_lite_game_audio_init();
    state->audio_initialized = true;
    state->last_sfx_serial = 0U;
    if (!raylib_lite_game_audio_ready()) {
        return;
    }
    for (int i = 1; i < APP_PARTY_SFX_COUNT; ++i) {
        if (s_native_sound_paths[i]) {
            state->native_sounds[i] = raylib_lite_game_audio_load_sound(s_native_sound_paths[i]);
        }
    }
}

static void native_audio_step(host_state_t *state, const app_game_snapshot_t *snap)
{
    if (snap->paused) {
        raylib_lite_native_feedback_stop();
    } else if (snap->haptic_serial != state->last_haptic_serial) {
        state->last_haptic_serial = snap->haptic_serial;
        if (snap->haptic_2nd_strength > 0U && snap->haptic_2nd_ms > 0U) {
            raylib_lite_native_feedback_pattern(
                snap->haptic_strength, snap->haptic_ms,
                snap->haptic_2nd_strength, snap->haptic_gap_ms, snap->haptic_2nd_ms);
        } else if (snap->haptic_strength > 0U && snap->haptic_ms > 0U) {
            raylib_lite_native_feedback_pulse(snap->haptic_strength, snap->haptic_ms);
        }
    }

    if (!state->audio_initialized || snap->sfx_serial == state->last_sfx_serial) {
        return;
    }
    state->last_sfx_serial = snap->sfx_serial;
    if (snap->sfx > APP_PARTY_SFX_NONE && snap->sfx < APP_PARTY_SFX_COUNT &&
        state->native_sounds[snap->sfx].frameCount) {
        raylib_lite_game_audio_play_sound(state->native_sounds[snap->sfx]);
    }
}

static void native_audio_shutdown(host_state_t *state)
{
    raylib_lite_native_feedback_stop();
    if (!state->audio_initialized) {
        return;
    }
    for (int i = 1; i < APP_PARTY_SFX_COUNT; ++i) {
        if (state->native_sounds[i].frameCount) {
            raylib_lite_game_audio_unload_sound(state->native_sounds[i]);
            state->native_sounds[i] = (Sound){0};
        }
    }
    raylib_lite_game_audio_close();
    state->audio_initialized = false;
}
#endif

static const char *mode_name(app_party_mode_t mode)
{
    switch (mode) {
    case APP_PARTY_MODE_HOME:    return "home";
    case APP_PARTY_MODE_CAM_RPS: return "cam_rps";
    case APP_PARTY_MODE_BOTTLE:  return "bottle";
    case APP_PARTY_MODE_RPS:     return "rps";
    case APP_PARTY_MODE_DICE:    return "dice";
    default:                     return "unknown";
    }
}

static const char *lang_name(app_party_lang_t lang)
{
    return (lang == APP_PARTY_LANG_EN) ? "en" : "ko";
}

static int initialize(void *value, const char *asset_root)
{
    (void)asset_root;
    host_state_t *state = value;
    state->game = NULL;
    state->active_track_id = 0;
    state->has_active_track = false;
    state->prev_left = false;
    state->prev_right = false;
    state->prev_confirm = false;
    state->prev_lang = false;
    state->prev_pause = false;
    state->prev_reset = false;
    state->last_mode = APP_PARTY_MODE_HOME;
#ifndef RAYLIB_LITE_GAME_NATIVE
    state->sim_cam_gesture = 0U;
    state->sim_cam_seq = 0U;
#endif
    bottle_view_reset(&state->bottle_view);
    rps_view_reset(&state->rps_view);
    dice_view_reset(&state->dice_view);

    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
        .seed = 0U,
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }
    state->home_layout = app_party_compute_home_layout(GAME_WIDTH, GAME_HEIGHT);
    state->cam_rps_layout = app_cam_rps_compute_layout(GAME_WIDTH, GAME_HEIGHT);
    state->bottle_layout = app_bottle_compute_layout(GAME_WIDTH, GAME_HEIGHT);
    state->rps_layout = app_rps_compute_layout(GAME_WIDTH, GAME_HEIGHT);
    state->dice_layout = app_dice_compute_layout(GAME_WIDTH, GAME_HEIGHT);

    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);
    cam_rps_view_init(&state->cam_rps_view);
#ifdef RAYLIB_LITE_GAME_NATIVE
    native_audio_init(state);
    cam_vision_init();
#endif
    return 0;
}

static void shutdown(void *value)
{
    host_state_t *state = value;
#ifdef RAYLIB_LITE_GAME_NATIVE
    cam_vision_shutdown();
    native_audio_shutdown(state);
#endif
    cam_rps_view_shutdown(&state->cam_rps_view);
    app_game_destroy(&state->game);
    state->has_active_track = false;
}

static void handle_pointer_input(host_state_t *state, const raylib_lite_game_input_v1_t *event)
{
    if (event->pressed) {
        if (!state->has_active_track) {
            state->has_active_track = true;
            state->active_track_id = event->track_id;
        }
        if (event->track_id == state->active_track_id) {
            app_game_set_pointer(state->game, event->x, event->y, true);
        }
    } else if (state->has_active_track && event->track_id == state->active_track_id) {
        state->has_active_track = false;
        app_game_set_pointer(state->game, event->x, event->y, false);
    }
}

static void input(void *value, const raylib_lite_game_input_v1_t *event)
{
    host_state_t *state = value;
    if (!event || !state->game) {
        return;
    }
    if (event->type == RAYLIB_LITE_GAME_INPUT_POINTER) {
        handle_pointer_input(state, event);
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_IMU) {
        app_game_set_imu(state->game, event->value_x, event->value_y, event->value_z);
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_CONTROL) {
        switch (event->code) {
        case RAYLIB_LITE_GAME_CONTROL_PAUSE:
            app_game_set_paused(state->game, true);
            break;
        case RAYLIB_LITE_GAME_CONTROL_RESUME:
            app_game_set_paused(state->game, false);
            break;
        case RAYLIB_LITE_GAME_CONTROL_RESET:
            app_game_reset(state->game);
            cam_rps_view_reset(&state->cam_rps_view);
            bottle_view_reset(&state->bottle_view);
            rps_view_reset(&state->rps_view);
            dice_view_reset(&state->dice_view);
            state->has_active_track = false;
            break;
        default:
            break;
        }
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_ACTION) {
        app_game_snapshot_t snap = app_game_read(state->game);
        switch (event->code) {
        case GAME_ACTION_LEFT:
            if (event->pressed && !state->prev_left) {
#ifndef RAYLIB_LITE_GAME_NATIVE
                if (snap.mode == APP_PARTY_MODE_CAM_RPS) {
                    state->sim_cam_gesture = (uint8_t)((state->sim_cam_gesture + 3U) % 4U);
                } else
#endif
                {
                    app_game_move_left_right(state->game, -1);
                }
            }
            state->prev_left = event->pressed;
            break;
        case GAME_ACTION_RIGHT:
            if (event->pressed && !state->prev_right) {
#ifndef RAYLIB_LITE_GAME_NATIVE
                if (snap.mode == APP_PARTY_MODE_CAM_RPS) {
                    state->sim_cam_gesture = (uint8_t)((state->sim_cam_gesture + 1U) % 4U);
                } else
#endif
                {
                    app_game_move_left_right(state->game, 1);
                }
            }
            state->prev_right = event->pressed;
            break;
        case GAME_ACTION_CONFIRM:
            if (snap.mode == APP_PARTY_MODE_DICE &&
                (snap.dice.phase == APP_DICE_PHASE_READY || snap.dice.phase == APP_DICE_PHASE_SHAKING)) {
                app_game_set_sim_shake(state->game, event->pressed);
            } else {
                app_game_set_sim_shake(state->game, false);
                if (event->pressed && !state->prev_confirm) {
                    app_game_confirm(state->game);
                }
            }
            state->prev_confirm = event->pressed;
            break;
        case GAME_ACTION_LANG:
            if (event->pressed && !state->prev_lang && snap.mode == APP_PARTY_MODE_HOME) {
                app_game_toggle_lang(state->game);
            }
            state->prev_lang = event->pressed;
            break;
        case GAME_ACTION_PAUSE:
            if (event->pressed && !state->prev_pause) {
                app_game_set_paused(state->game, !snap.paused);
            }
            state->prev_pause = event->pressed;
            break;
        case GAME_ACTION_RESET:
            if (event->pressed && !state->prev_reset) {
                app_game_enter_home(state->game);
                state->has_active_track = false;
            }
            state->prev_reset = event->pressed;
            break;
        default:
            break;
        }
    }
}

static void update(void *value)
{
    host_state_t *state = value;
    if (!state->game) {
        return;
    }

    app_game_snapshot_t pre = app_game_read(state->game);
    if (pre.mode != state->last_mode) {
        state->last_mode = pre.mode;
#ifdef RAYLIB_LITE_GAME_NATIVE
        cam_vision_set_active(pre.mode == APP_PARTY_MODE_CAM_RPS);
#endif
    }

    if (pre.mode == APP_PARTY_MODE_CAM_RPS) {
#ifdef RAYLIB_LITE_GAME_NATIVE
        cam_vision_reading_t reading = {0};
        bool got_preview = cam_vision_poll(
            &reading, state->cam_rps_view.preview_rgb565,
            CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H);
        state->cam_rps_view.preview_valid = got_preview;
        app_game_set_cam_vision(state->game, &reading);
#else
        ++state->sim_cam_seq;
        const char *sim_raw = (state->sim_cam_gesture == 1U) ? "no_gesture"
                              : ((state->sim_cam_gesture == 2U) ? "five"
                                 : ((state->sim_cam_gesture == 3U) ? "two" : ""));
        cam_vision_reading_t sim = {
            .cam_status = APP_CAM_STATUS_READY,
            .hand_detected = (state->sim_cam_gesture >= 1U && state->sim_cam_gesture <= 3U),
            .gesture = (app_rps_choice_t)state->sim_cam_gesture,
            .confidence_pct = (state->sim_cam_gesture >= 1U) ? 91U : 0U,
            .det_score_pct = (state->sim_cam_gesture >= 1U) ? 84U : 8U,
            .luma_avg = 128U,
            .box_x1 = (state->sim_cam_gesture >= 1U) ? 180U : 0U,
            .box_y1 = (state->sim_cam_gesture >= 1U) ? 150U : 0U,
            .box_x2 = (state->sim_cam_gesture >= 1U) ? 820U : 0U,
            .box_y2 = (state->sim_cam_gesture >= 1U) ? 850U : 0U,
            .frame_seq = state->sim_cam_seq,
        };
        snprintf(sim.raw_label, sizeof(sim.raw_label), "%s", sim_raw);
        app_game_set_cam_vision(state->game, &sim);
#endif
    }

    app_game_update(state->game);
    app_game_snapshot_t snap = app_game_read(state->game);
#ifdef RAYLIB_LITE_GAME_NATIVE
    native_audio_step(state, &snap);
#endif
    if (!snap.paused) {
        if (snap.mode == APP_PARTY_MODE_CAM_RPS) {
            cam_rps_view_step(&state->cam_rps_view, &snap.cam_rps);
        } else if (snap.mode == APP_PARTY_MODE_BOTTLE) {
            bottle_view_step(&state->bottle_view, &snap.bottle, &state->bottle_layout);
        } else if (snap.mode == APP_PARTY_MODE_RPS) {
            rps_view_step(&state->rps_view, &snap.rps);
        } else if (snap.mode == APP_PARTY_MODE_DICE) {
            dice_view_step(&state->dice_view, &snap.dice);
        }
    }
}

static int render(void *value)
{
    host_state_t *state = value;
    if (!state->game) {
        return -1;
    }
    BeginDrawing();
    if (!raylib_lite_raylib_frame_available()) {
        EndDrawing();
        return -1;
    }
    app_game_snapshot_t snap = app_game_read(state->game);
    if (snap.mode == APP_PARTY_MODE_CAM_RPS) {
        cam_rps_view_render(&state->cam_rps_view, &snap.cam_rps, &state->cam_rps_layout,
                            GAME_WIDTH, GAME_HEIGHT);
    } else if (snap.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_view_render(&state->bottle_view, &snap.bottle, &state->bottle_layout,
                           GAME_WIDTH, GAME_HEIGHT);
    } else if (snap.mode == APP_PARTY_MODE_RPS) {
        rps_view_render(&state->rps_view, &snap.rps, &state->rps_layout, GAME_WIDTH, GAME_HEIGHT);
    } else if (snap.mode == APP_PARTY_MODE_DICE) {
        dice_view_render(&state->dice_view, &snap.dice, &state->dice_layout, GAME_WIDTH, GAME_HEIGHT);
    } else {
        home_view_render(&state->cam_rps_view, &state->bottle_view, &state->dice_view, &snap,
                         &state->home_layout, GAME_WIDTH, GAME_HEIGHT);
    }
    EndDrawing();
    return 0;
}

static uint32_t state_hash(const void *value)
{
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    uint32_t hash = s.tick;
    hash = hash * 31U + (uint32_t)s.mode;
    hash = hash * 31U + (uint32_t)s.lang;
    hash = hash * 31U + (uint32_t)s.cam_rps.phase;
    hash = hash * 31U + (uint32_t)s.cam_rps.player_score;
    hash = hash * 31U + (uint32_t)s.cam_rps.cpu_score;
    hash = hash * 31U + (uint32_t)s.bottle.phase;
    hash = hash * 31U + (uint32_t)s.bottle.angle_deg;
    hash = hash * 31U + (uint32_t)s.rps.phase;
    hash = hash * 31U + (uint32_t)s.dice.phase;
    return hash * 31U + s.paused;
}

static int state_json(const void *value, char *output, size_t capacity)
{
    if (!output || !capacity) {
        return -1;
    }
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    int size = snprintf(
        output, capacity,
        "{\"mode\":\"%s\",\"lang\":\"%s\",\"tick\":%lu,\"sfx\":\"%s\","
        "\"cam_phase\":%u,\"cam_score\":[%u,%u],\"cam_late\":%s,"
        "\"bottle_phase\":%u,\"bottle_deg\":%u,\"bottle_hour\":%u,\"bottle_spins\":%u,"
        "\"rps_score\":[%u,%u],\"dice_players\":%u,\"dice_face\":%u,"
        "\"pointer_x\":%ld,\"pointer_y\":%ld,\"pointer_down\":%s,\"state_hash\":\"%08lx\"}",
        mode_name(s.mode), lang_name(s.lang), (unsigned long)s.tick,
        app_party_sfx_name(s.sfx), (unsigned)s.cam_rps.phase,
        (unsigned)s.cam_rps.player_score, (unsigned)s.cam_rps.cpu_score,
        s.cam_rps.player_late ? "true" : "false",
        (unsigned)s.bottle.phase, (unsigned)s.bottle.angle_deg,
        (unsigned)s.bottle.clock_hour, (unsigned)s.bottle.spin_count,
        (unsigned)s.rps.player_score, (unsigned)s.rps.cpu_score,
        (unsigned)s.dice.player_count, (unsigned)s.dice.active_face,
        (long)s.pointer_x, (long)s.pointer_y, s.pointer_down ? "true" : "false",
        (unsigned long)state_hash(value));
    return size < 0 || (size_t)size >= capacity ? -1 : size;
}

static const raylib_lite_game_module_v1_t s_module = {
    .descriptor = {
        RAYLIB_LITE_GAME_MODULE_ABI_V1, GAME_NAME, GAME_TITLE,
        GAME_WIDTH, GAME_HEIGHT, GAME_TICK_HZ, 1
    },
    .state_size = sizeof(host_state_t),
    .initialize = initialize,
    .shutdown = shutdown,
    .input = input,
    .update = update,
    .render = render,
    .state_hash = state_hash,
    .state_json = state_json,
};

const raylib_lite_game_module_v1_t *app_game_runtime_module(void)
{
    return &s_module;
}
