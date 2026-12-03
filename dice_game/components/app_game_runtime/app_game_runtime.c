// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "include/app_game_runtime.h"
#include "../app_game/include/app_game.h"
#include "private/dice_view.h"
#include "private/game_config.h"
#include "raylib_lite_raylib.h"
#ifdef RAYLIB_LITE_GAME_NATIVE
#include "native_feedback.h"
#include "raylib_lite_game_audio.h"
#endif

enum { DICE_SFX_COUNT = APP_DICE_SFX_WINNER + 1 };

typedef struct {
    app_game_handle_t game;
    app_dice_layout_t layout;
    dice_view_state_t view;
    int32_t active_track_id;
    bool has_active_track;
    bool prev_left;
    bool prev_right;
    bool prev_confirm;
    bool prev_lang;
#ifdef RAYLIB_LITE_GAME_NATIVE
    bool audio_initialized;
    uint32_t last_sfx_serial;
    uint32_t last_haptic_serial;
    Sound native_sounds[DICE_SFX_COUNT];
#endif
} host_state_t;

#ifdef RAYLIB_LITE_GAME_NATIVE
static const char *const s_native_sound_paths[DICE_SFX_COUNT] = {
    [APP_DICE_SFX_NONE]    = NULL,
    [APP_DICE_SFX_SELECT]  = "select.sound",
    [APP_DICE_SFX_SHAKE_1] = "shake_1.sound",
    [APP_DICE_SFX_SHAKE_2] = "shake_2.sound",
    [APP_DICE_SFX_SHAKE_3] = "shake_3.sound",
    [APP_DICE_SFX_ROLL_1]  = "roll_1.sound",
    [APP_DICE_SFX_ROLL_2]  = "roll_2.sound",
    [APP_DICE_SFX_LAND]    = "land.sound",
    [APP_DICE_SFX_FACE_1]  = "face_1.sound",
    [APP_DICE_SFX_FACE_2]  = "face_2.sound",
    [APP_DICE_SFX_FACE_3]  = "face_3.sound",
    [APP_DICE_SFX_FACE_4]  = "face_4.sound",
    [APP_DICE_SFX_FACE_5]  = "face_5.sound",
    [APP_DICE_SFX_FACE_6]  = "face_6.sound",
    [APP_DICE_SFX_WINNER]  = "winner.sound",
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
    for (int i = 1; i < DICE_SFX_COUNT; ++i) {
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
    if (snap->sfx > APP_DICE_SFX_NONE && (int)snap->sfx < DICE_SFX_COUNT &&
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
    for (int i = 1; i < DICE_SFX_COUNT; ++i) {
        if (state->native_sounds[i].frameCount) {
            raylib_lite_game_audio_unload_sound(state->native_sounds[i]);
            state->native_sounds[i] = (Sound){0};
        }
    }
    raylib_lite_game_audio_close();
    state->audio_initialized = false;
}
#endif

static const char *phase_name(app_dice_phase_t phase, bool paused)
{
    if (paused) {
        return "paused";
    }
    switch (phase) {
    case APP_DICE_PHASE_SETUP:   return "setup";
    case APP_DICE_PHASE_READY:   return "ready";
    case APP_DICE_PHASE_SHAKING: return "shaking";
    case APP_DICE_PHASE_ROLLING: return "rolling";
    case APP_DICE_PHASE_RESULT:  return "result";
    case APP_DICE_PHASE_SUMMARY: return "summary";
    default:                     return "unknown";
    }
}

static const char *lang_name(app_dice_lang_t lang)
{
    return (lang == APP_DICE_LANG_EN) ? "en" : "ko";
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
    dice_view_reset(&state->view);

    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
        .seed = 0U,
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }
    state->layout = app_dice_compute_layout(GAME_WIDTH, GAME_HEIGHT);
    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);
#ifdef RAYLIB_LITE_GAME_NATIVE
    native_audio_init(state);
#endif
    return 0;
}

static void shutdown(void *value)
{
    host_state_t *state = value;
#ifdef RAYLIB_LITE_GAME_NATIVE
    native_audio_shutdown(state);
#endif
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
            dice_view_reset(&state->view);
            state->has_active_track = false;
            break;
        default:
            break;
        }
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_ACTION) {
        switch (event->code) {
        case GAME_ACTION_LEFT:
            if (event->pressed && !state->prev_left) {
                app_game_adjust_players(state->game, -1);
            }
            state->prev_left = event->pressed;
            break;
        case GAME_ACTION_RIGHT:
            if (event->pressed && !state->prev_right) {
                app_game_adjust_players(state->game, 1);
            }
            state->prev_right = event->pressed;
            break;
        case GAME_ACTION_CONFIRM: {
            app_game_snapshot_t snap = app_game_read(state->game);
            if (snap.phase == APP_DICE_PHASE_READY || snap.phase == APP_DICE_PHASE_SHAKING) {
                app_game_set_sim_shake(state->game, event->pressed);
            } else {
                app_game_set_sim_shake(state->game, false);
                if (event->pressed && !state->prev_confirm) {
                    app_game_confirm(state->game);
                }
            }
            state->prev_confirm = event->pressed;
            break;
        }
        case GAME_ACTION_LANG:
            if (event->pressed && !state->prev_lang) {
                app_game_toggle_lang(state->game);
            }
            state->prev_lang = event->pressed;
            break;
        case GAME_ACTION_PAUSE:
            if (event->pressed) {
                app_game_set_paused(state->game, !app_game_read(state->game).paused);
            }
            break;
        case GAME_ACTION_RESET:
            if (event->pressed) {
                app_game_enter_setup(state->game);
                dice_view_reset(&state->view);
                state->has_active_track = false;
            }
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
    app_game_update(state->game);
    app_game_snapshot_t snap = app_game_read(state->game);
#ifdef RAYLIB_LITE_GAME_NATIVE
    native_audio_step(state, &snap);
#endif
    if (!snap.paused) {
        dice_view_step(&state->view, &snap);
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
    dice_view_render(&state->view, &snap, &state->layout, GAME_WIDTH, GAME_HEIGHT);
    EndDrawing();
    return 0;
}

static uint32_t state_hash(const void *value)
{
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    uint32_t hash = s.tick;
    hash = hash * 31U + (uint32_t)s.lang;
    hash = hash * 31U + (uint32_t)s.phase;
    hash = hash * 31U + (uint32_t)s.player_count;
    hash = hash * 31U + (uint32_t)s.current_player;
    hash = hash * 31U + (uint32_t)s.active_face;
    hash = hash * 31U + (uint32_t)s.highest_roll;
    hash = hash * 31U + (uint32_t)s.winner_mask;
    for (int i = 0; i < APP_DICE_MAX_PLAYERS; ++i) {
        hash = hash * 31U + (uint32_t)s.player_rolls[i];
    }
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
        "{\"phase\":\"%s\",\"lang\":\"%s\",\"tick\":%lu,\"players\":%u,"
        "\"current_player\":%u,\"face\":%u,\"highest\":%u,\"winner_mask\":%u,"
        "\"rolls\":[%u,%u,%u,%u,%u,%u,%u,%u],\"sfx\":\"%s\","
        "\"pointer_x\":%ld,\"pointer_y\":%ld,\"pointer_down\":%s,\"state_hash\":\"%08lx\"}",
        phase_name(s.phase, s.paused), lang_name(s.lang), (unsigned long)s.tick,
        (unsigned)s.player_count, (unsigned)(s.current_player + 1U),
        (unsigned)s.active_face, (unsigned)s.highest_roll, (unsigned)s.winner_mask,
        (unsigned)s.player_rolls[0], (unsigned)s.player_rolls[1],
        (unsigned)s.player_rolls[2], (unsigned)s.player_rolls[3],
        (unsigned)s.player_rolls[4], (unsigned)s.player_rolls[5],
        (unsigned)s.player_rolls[6], (unsigned)s.player_rolls[7],
        app_dice_sfx_name(s.sfx), (long)s.pointer_x, (long)s.pointer_y,
        s.pointer_down ? "true" : "false", (unsigned long)state_hash(value));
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
