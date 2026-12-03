// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "include/app_game_runtime.h"
/* Engine Host accepts source lists, not component include paths. Reference only
 * the model's public header so these translation units work on both targets. */
#include "../app_game/include/app_game.h"
#include "private/game_config.h"
#include "private/rps_view.h"
#include "raylib_lite_raylib.h"
#ifdef RAYLIB_LITE_GAME_NATIVE
#include "raylib_lite_game_audio.h"
#endif

enum { RPS_SFX_COUNT = APP_RPS_SFX_RESET + 1 };

typedef struct {
    app_game_handle_t game;
    app_rps_layout_t layout;
    rps_view_state_t view;
    int32_t active_track_id;
    bool has_active_track;
    bool prev_left;
    bool prev_right;
    bool prev_confirm;
    bool prev_lang;
#ifdef RAYLIB_LITE_GAME_NATIVE
    bool audio_initialized;
    uint32_t last_sfx_serial;
    Sound native_sounds[RPS_SFX_COUNT];
#endif
} host_state_t;

#ifdef RAYLIB_LITE_GAME_NATIVE
static const char *const s_native_sound_paths[RPS_SFX_COUNT] = {
    [APP_RPS_SFX_NONE]        = NULL,
    [APP_RPS_SFX_SELECT]      = "select.sound",
    [APP_RPS_SFX_COUNTDOWN_1] = "countdown_1.sound",
    [APP_RPS_SFX_COUNTDOWN_2] = "countdown_2.sound",
    [APP_RPS_SFX_COUNTDOWN_3] = "countdown_3.sound",
    [APP_RPS_SFX_WIN]         = "win.sound",
    [APP_RPS_SFX_LOSE]        = "lose.sound",
    [APP_RPS_SFX_DRAW]        = "draw.sound",
    [APP_RPS_SFX_MATCH_WIN]   = "match_win.sound",
    [APP_RPS_SFX_MATCH_LOSE]  = "match_lose.sound",
    [APP_RPS_SFX_RESET]       = "reset.sound",
};

static void native_audio_init(host_state_t *state)
{
    raylib_lite_game_audio_init();
    state->audio_initialized = true;
    state->last_sfx_serial = 0U;
    if (!raylib_lite_game_audio_ready()) {
        return;
    }
    for (int i = 1; i < RPS_SFX_COUNT; ++i) {
        if (s_native_sound_paths[i]) {
            state->native_sounds[i] = raylib_lite_game_audio_load_sound(s_native_sound_paths[i]);
        }
    }
}

static void native_audio_step(host_state_t *state, const app_game_snapshot_t *snap)
{
    if (!state->audio_initialized || snap->sfx_serial == state->last_sfx_serial) {
        return;
    }
    state->last_sfx_serial = snap->sfx_serial;
    if (snap->sfx > APP_RPS_SFX_NONE && (int)snap->sfx < RPS_SFX_COUNT &&
        state->native_sounds[snap->sfx].frameCount) {
        raylib_lite_game_audio_play_sound(state->native_sounds[snap->sfx]);
    }
}

static void native_audio_shutdown(host_state_t *state)
{
    if (!state->audio_initialized) {
        return;
    }
    for (int i = 1; i < RPS_SFX_COUNT; ++i) {
        if (state->native_sounds[i].frameCount) {
            raylib_lite_game_audio_unload_sound(state->native_sounds[i]);
            state->native_sounds[i] = (Sound){0};
        }
    }
    raylib_lite_game_audio_close();
    state->audio_initialized = false;
}
#endif

static const char *phase_name(app_rps_phase_t phase, bool paused)
{
    if (paused) {
        return "paused";
    }
    switch (phase) {
    case APP_RPS_PHASE_CHOOSE:     return "choose";
    case APP_RPS_PHASE_SHOOT:      return "shoot";
    case APP_RPS_PHASE_REVEAL:     return "reveal";
    case APP_RPS_PHASE_MATCH_OVER: return "match_over";
    default:                       return "unknown";
    }
}

static const char *choice_name(app_rps_choice_t choice)
{
    switch (choice) {
    case APP_RPS_ROCK:     return "rock";
    case APP_RPS_PAPER:    return "paper";
    case APP_RPS_SCISSORS: return "scissors";
    default:               return "none";
    }
}

static const char *outcome_name(app_rps_outcome_t outcome)
{
    switch (outcome) {
    case APP_RPS_OUTCOME_PLAYER_WIN: return "player_win";
    case APP_RPS_OUTCOME_CPU_WIN:    return "cpu_win";
    case APP_RPS_OUTCOME_DRAW:       return "draw";
    default:                         return "none";
    }
}

static const char *lang_name(app_rps_lang_t lang)
{
    return (lang == APP_RPS_LANG_EN) ? "en" : "ko";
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
    rps_view_reset(&state->view);

    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
        .seed = 0U,
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }
    state->layout = app_rps_compute_layout(GAME_WIDTH, GAME_HEIGHT);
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
            rps_view_reset(&state->view);
            state->has_active_track = false;
            break;
        default:
            break;
        }
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_ACTION) {
        switch (event->code) {
        case GAME_ACTION_LEFT:
            if (event->pressed && !state->prev_left) {
                app_game_move_focus(state->game, -1);
            }
            state->prev_left = event->pressed;
            break;
        case GAME_ACTION_RIGHT:
            if (event->pressed && !state->prev_right) {
                app_game_move_focus(state->game, 1);
            }
            state->prev_right = event->pressed;
            break;
        case GAME_ACTION_CONFIRM:
            if (event->pressed && !state->prev_confirm) {
                app_game_confirm(state->game);
            }
            state->prev_confirm = event->pressed;
            break;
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
                app_game_snapshot_t snap = app_game_read(state->game);
                if (snap.phase == APP_RPS_PHASE_MATCH_OVER) {
                    app_game_new_match(state->game);
                } else {
                    app_game_reset(state->game);
                }
                rps_view_reset(&state->view);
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
        rps_view_step(&state->view, &snap);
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
    rps_view_render(&state->view, &snap, &state->layout, GAME_WIDTH, GAME_HEIGHT);
    EndDrawing();
    return 0;
}

static uint32_t state_hash(const void *value)
{
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    uint32_t hash = s.tick;
    hash = hash * 31U + (uint32_t)s.lang;
    hash = hash * 31U + (uint32_t)s.phase;
    hash = hash * 31U + (uint32_t)s.focused_choice;
    hash = hash * 31U + (uint32_t)s.player_choice;
    hash = hash * 31U + (uint32_t)s.cpu_choice;
    hash = hash * 31U + (uint32_t)s.last_outcome;
    hash = hash * 31U + (uint32_t)s.round_number;
    hash = hash * 31U + (uint32_t)s.player_score;
    hash = hash * 31U + (uint32_t)s.cpu_score;
    hash = hash * 31U + (uint32_t)s.draw_count;
    hash = hash * 31U + (uint32_t)s.win_streak;
    hash = hash * 31U + (uint32_t)s.best_streak;
    hash = hash * 31U + (uint32_t)s.paused;
    return hash;
}

static int state_json(const void *value, char *output, size_t capacity)
{
    if (!output || !capacity) {
        return -1;
    }
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    int size = snprintf(
        output, capacity,
        "{\"phase\":\"%s\",\"lang\":\"%s\",\"tick\":%lu,\"round\":%u,"
        "\"player_score\":%u,\"cpu_score\":%u,\"draws\":%u,\"streak\":%u,"
        "\"best_streak\":%u,\"focused\":\"%s\",\"player\":\"%s\",\"cpu\":\"%s\","
        "\"outcome\":\"%s\",\"sfx\":\"%s\",\"pointer_x\":%ld,\"pointer_y\":%ld,"
        "\"pointer_down\":%s,\"state_hash\":\"%08lx\"}",
        phase_name(s.phase, s.paused), lang_name(s.lang), (unsigned long)s.tick,
        (unsigned)s.round_number, (unsigned)s.player_score, (unsigned)s.cpu_score,
        (unsigned)s.draw_count, (unsigned)s.win_streak, (unsigned)s.best_streak,
        choice_name(s.focused_choice), choice_name(s.player_choice), choice_name(s.cpu_choice),
        outcome_name(s.last_outcome), app_rps_sfx_name(s.sfx), (long)s.pointer_x,
        (long)s.pointer_y, s.pointer_down ? "true" : "false", (unsigned long)state_hash(value));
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
