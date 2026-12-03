// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "include/app_game_runtime.h"
#include "../app_game/include/app_game.h"
#include "private/game_config.h"
#include "private/viz_view.h"
#include "raylib_lite_raylib.h"
#ifdef RAYLIB_LITE_GAME_NATIVE
#include "native_feedback.h"
#include "private/mic_capture.h"
#endif

typedef struct {
    app_game_handle_t game;
    int32_t active_track_id;
    bool has_active_track;
    bool prev_left;
    bool prev_right;
    bool prev_confirm;
    bool prev_pause;
    bool prev_reset;
#ifdef RAYLIB_LITE_GAME_NATIVE
    bool mic_started;
    uint32_t last_haptic_serial;
#endif
} host_state_t;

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
    state->prev_pause = false;
    state->prev_reset = false;

    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
#ifdef RAYLIB_LITE_GAME_NATIVE
        .default_demo_mode = false,
#else
        .default_demo_mode = true,
#endif
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }

    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);

#ifdef RAYLIB_LITE_GAME_NATIVE
    raylib_lite_native_feedback_init();
    state->last_haptic_serial = 0U;
    state->mic_started = mic_capture_init();
    if (!state->mic_started) {
        /* Graceful fallback to Demo Beat if microphone hardware is unavailable */
        app_game_toggle_source(state->game);
    }
#endif
    return 0;
}

static void shutdown(void *value)
{
    host_state_t *state = value;
#ifdef RAYLIB_LITE_GAME_NATIVE
    raylib_lite_native_feedback_stop();
    if (state->mic_started) {
        mic_capture_shutdown();
        state->mic_started = false;
    }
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
            state->has_active_track = false;
            break;
        default:
            break;
        }
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_ACTION) {
        switch (event->code) {
        case GAME_ACTION_LEFT:
            if (event->pressed && !state->prev_left) {
                app_game_switch_mode(state->game, -1);
            }
            state->prev_left = event->pressed;
            break;
        case GAME_ACTION_RIGHT:
            if (event->pressed && !state->prev_right) {
                app_game_switch_mode(state->game, 1);
            }
            state->prev_right = event->pressed;
            break;
        case GAME_ACTION_CONFIRM:
            if (event->pressed && !state->prev_confirm) {
                app_game_toggle_source(state->game);
            }
            state->prev_confirm = event->pressed;
            break;
        case GAME_ACTION_PAUSE:
            if (event->pressed && !state->prev_pause) {
                app_game_set_paused(state->game, !app_game_read(state->game).paused);
            }
            state->prev_pause = event->pressed;
            break;
        case GAME_ACTION_RESET:
            if (event->pressed && !state->prev_reset) {
                app_game_reset(state->game);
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

#ifdef RAYLIB_LITE_GAME_NATIVE
    if (state->mic_started) {
        mic_spectrum_reading_t reading = {0};
        mic_capture_poll(&reading);
        app_game_set_mic_spectrum(state->game, reading.bands, reading.rms,
                                  reading.ready, reading.frame_seq);
    }
#endif

    app_game_update(state->game);

#ifdef RAYLIB_LITE_GAME_NATIVE
    app_game_snapshot_t snap = app_game_read(state->game);
    if (snap.paused) {
        raylib_lite_native_feedback_stop();
    } else if (snap.haptic_serial != state->last_haptic_serial) {
        state->last_haptic_serial = snap.haptic_serial;
        if (snap.haptic_strength > 0U && snap.haptic_ms > 0U) {
            raylib_lite_native_feedback_pulse(snap.haptic_strength, snap.haptic_ms);
        }
    }
#endif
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
    viz_view_render(&snap, GAME_WIDTH, GAME_HEIGHT);
    EndDrawing();
    return 0;
}

static uint32_t state_hash(const void *value)
{
    const app_game_snapshot_t s = app_game_read(((const host_state_t *)value)->game);
    uint32_t hash = s.tick;
    hash = hash * 31U + (uint32_t)s.mode;
    hash = hash * 31U + (uint32_t)s.theme;
    hash = hash * 31U + (uint32_t)s.vu_lamp;
    hash = hash * 31U + (uint32_t)s.radial_palette;
    hash = hash * 31U + (uint32_t)s.source;
    hash = hash * 31U + (uint32_t)(s.gain * 100.0f);
    hash = hash * 31U + (uint32_t)(s.vu_needle * 1000.0f);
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
        "{\"mode\":\"%s\",\"theme\":\"%s\",\"vu_lamp\":\"%s\",\"source\":\"%s\","
        "\"gain\":%.2f,\"rms\":%.3f,\"vu_needle\":%.3f,"
        "\"mic_ready\":%s,\"mic_seq\":%lu,\"tick\":%lu,\"paused\":%s,\"state_hash\":\"%08lx\"}",
        viz_mode_name(s.mode),
        viz_theme_name(s.theme),
        viz_vu_lamp_name(s.vu_lamp),
        (s.source == VIZ_SOURCE_MIC) ? "mic" : "demo",
        (double)s.gain, (double)s.rms_level, (double)s.vu_needle,
        s.mic_ready ? "true" : "false", (unsigned long)s.mic_frame_seq,
        (unsigned long)s.tick, s.paused ? "true" : "false",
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
