// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include <stdlib.h>
#include "include/app_game_runtime.h"
#include "../app_game/include/app_game.h"
#include "private/agent_view.h"
#include "private/game_config.h"
#include "raylib_lite_raylib.h"
#ifdef RAYLIB_LITE_GAME_NATIVE
#include "driver/gpio.h"
#include "mbedtls/platform_util.h"
#include "native_feedback.h"
#include "private/agent_audio.h"
#include "private/agent_net.h"
#include "private/agent_pipeline.h"
#include "private/agent_portal.h"
#include "private/agent_store.h"
#define AGENT_AI_BUTTON_GPIO GPIO_NUM_7
#endif

typedef struct {
    app_game_handle_t game;
    app_game_snapshot_t snap_buf; /* Heap/engine-owned scratch avoids 3-6 KB stack copies */
    int32_t active_track_id;
    bool has_active_track;
    bool prev_confirm;
    bool prev_left;
    bool prev_right;
    bool prev_pause;
    bool prev_reset;
#ifdef RAYLIB_LITE_GAME_NATIVE
    uint32_t last_haptic_serial;
    uint32_t last_portal_open_serial;
    uint32_t last_portal_close_serial;
    uint32_t last_config_changed_serial;
    uint32_t last_wifi_select_serial;
    uint8_t last_volume;
    uint32_t last_start_record_serial;
    uint32_t last_stop_record_serial;
    uint32_t last_cancel_serial;
    uint32_t last_new_chat_serial;
    uint32_t net_poll_counter;
    int portal_stop_delay_ticks;
    bool portal_close_after_delay;
    volatile bool portal_saved_flag;
    bool prev_ai_gpio_down;
#endif
} host_state_t;

#ifdef RAYLIB_LITE_GAME_NATIVE
static void on_portal_saved(void *ctx)
{
    host_state_t *state = (host_state_t *)ctx;
    if (state) {
        state->portal_saved_flag = true;
    }
}

static void push_network_state(host_state_t *state)
{
    agent_net_status_t net;
    agent_net_get_status(&net);
    char pin[5];
    agent_portal_get_pin(pin);
    app_game_on_network_state(state->game, net.sta_connected, net.ssid,
                              net.ip_str, net.setup_url, pin);
}

static void init_ai_button_gpio(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << AGENT_AI_BUTTON_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&cfg);
}
#endif

static int initialize(void *value, const char *asset_root)
{
    (void)asset_root;
    host_state_t *state = value;
    state->game = NULL;
    state->active_track_id = 0;
    state->has_active_track = false;
    state->prev_confirm = false;
    state->prev_left = false;
    state->prev_right = false;
    state->prev_pause = false;
    state->prev_reset = false;

    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
#ifdef RAYLIB_LITE_GAME_NATIVE
        .sim_mode = false,
#else
        .sim_mode = true,
#endif
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }

    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);

#ifdef RAYLIB_LITE_GAME_NATIVE
    raylib_lite_native_feedback_init();
    init_ai_button_gpio();

    state->last_haptic_serial = 0U;
    state->last_portal_open_serial = 0U;
    state->last_portal_close_serial = 0U;
    state->last_config_changed_serial = 0U;
    state->last_wifi_select_serial = 0U;
    state->last_volume = 82U;
    state->last_start_record_serial = 0U;
    state->last_stop_record_serial = 0U;
    state->last_cancel_serial = 0U;
    state->last_new_chat_serial = 0U;
    state->net_poll_counter = 0U;
    state->portal_stop_delay_ticks = 0;
    state->portal_close_after_delay = false;
    state->portal_saved_flag = false;
    state->prev_ai_gpio_down = false;

    agent_store_init();
    agent_net_start();
    agent_pipeline_init();

    agent_persisted_cfg_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        agent_store_get(cfg);
        bool has_key = (cfg->api_key[0] != '\0');
        agent_audio_set_volume(cfg->volume);
        state->last_volume = cfg->volume;
        app_game_on_wifi_profiles(state->game, cfg->wifi_ssid, cfg->wifi2_ssid);
        app_game_on_config_loaded(state->game, has_key, cfg->model, cfg->reasoning,
                                  cfg->cam_enabled, cfg->tts_enabled, cfg->web_search_enabled,
                                  cfg->volume, cfg->language);
        mbedtls_platform_zeroize(cfg, sizeof(*cfg));
        free(cfg);
    }

    /* Sync initial config serial so we don't immediately re-write defaults to NVS */
    app_game_read_into(state->game, &state->snap_buf);
    state->last_config_changed_serial = state->snap_buf.cmd_config_changed_serial;
    state->last_wifi_select_serial = state->snap_buf.cmd_wifi_select_serial;
    push_network_state(state);
#endif
    return 0;
}

static void shutdown(void *value)
{
    host_state_t *state = value;
#ifdef RAYLIB_LITE_GAME_NATIVE
    agent_pipeline_shutdown();
    agent_portal_stop();
    agent_net_stop();
    raylib_lite_native_feedback_stop();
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
    if (!event || !state->game) return;

    if (event->type == RAYLIB_LITE_GAME_INPUT_POINTER) {
        handle_pointer_input(state, event);
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_IMU) {
        app_game_set_imu(state->game, event->value_x, event->value_y);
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
        case GAME_ACTION_CONFIRM:
            if (event->pressed != state->prev_confirm) {
                app_game_talk_button(state->game, event->pressed);
                state->prev_confirm = event->pressed;
            }
            break;
        case GAME_ACTION_LEFT:
            if (event->pressed && !state->prev_left) {
                app_game_open_quick(state->game);
            }
            state->prev_left = event->pressed;
            break;
        case GAME_ACTION_RIGHT:
            if (event->pressed && !state->prev_right) {
                app_game_open_menu(state->game);
            }
            state->prev_right = event->pressed;
            break;
        case GAME_ACTION_PAUSE:
            if (event->pressed && !state->prev_pause) {
                app_game_read_into(state->game, &state->snap_buf);
                app_game_set_paused(state->game, !state->snap_buf.paused);
            }
            state->prev_pause = event->pressed;
            break;
        case GAME_ACTION_RESET:
            if (event->pressed && !state->prev_reset) {
                app_game_new_chat(state->game);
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
    if (!state->game) return;

#ifdef RAYLIB_LITE_GAME_NATIVE
    /* Front AI physical button (GPIO7, active-low) */
    bool ai_down = (gpio_get_level(AGENT_AI_BUTTON_GPIO) == 0);
    if (ai_down != state->prev_ai_gpio_down) {
        state->prev_ai_gpio_down = ai_down;
        app_game_talk_button(state->game, ai_down);
    }

    /* Apply settings saved via the mobile web portal */
    if (state->portal_saved_flag) {
        state->portal_saved_flag = false;
        bool has_key = false;
        agent_persisted_cfg_t *cfg = calloc(1, sizeof(*cfg));
        if (cfg) {
            agent_store_get(cfg);
            has_key = (cfg->api_key[0] != '\0');
            agent_audio_set_volume(cfg->volume);
            state->last_volume = cfg->volume;
            app_game_on_wifi_profiles(state->game, cfg->wifi_ssid, cfg->wifi2_ssid);
            app_game_on_config_loaded(state->game, has_key, cfg->model,
                                      cfg->reasoning, cfg->cam_enabled, cfg->tts_enabled,
                                      cfg->web_search_enabled, cfg->volume, cfg->language);
            mbedtls_platform_zeroize(cfg, sizeof(*cfg));
            free(cfg);
        }

        /* Sync ALL portal serials so Wi-Fi-only save (has_key=false) never cancels delay timer */
        app_game_read_into(state->game, &state->snap_buf);
        state->last_portal_open_serial = state->snap_buf.cmd_portal_open_serial;
        state->last_portal_close_serial = state->snap_buf.cmd_portal_close_serial;
        state->last_config_changed_serial = state->snap_buf.cmd_config_changed_serial;
        state->portal_close_after_delay = has_key;
        state->portal_stop_delay_ticks = 30;
    }
#endif

    app_game_update(state->game);

#ifdef RAYLIB_LITE_GAME_NATIVE
    app_game_read_into(state->game, &state->snap_buf);
    const app_game_snapshot_t *snap = &state->snap_buf;
    if (snap->paused) {
        raylib_lite_native_feedback_stop();
    } else if (snap->haptic_serial != state->last_haptic_serial) {
        state->last_haptic_serial = snap->haptic_serial;
        if (snap->haptic_strength > 0U && snap->haptic_ms > 0U) {
            raylib_lite_native_feedback_pulse(snap->haptic_strength, snap->haptic_ms);
        }
    }

    /* Edge-triggered QR setup portal lifecycle */
    if (snap->cmd_portal_open_serial != state->last_portal_open_serial) {
        state->last_portal_open_serial = snap->cmd_portal_open_serial;
        state->portal_stop_delay_ticks = 0;
        agent_portal_start(on_portal_saved, state);
        push_network_state(state);
    }
    if (snap->cmd_portal_close_serial != state->last_portal_close_serial) {
        state->last_portal_close_serial = snap->cmd_portal_close_serial;
        state->portal_stop_delay_ticks = 0;
        agent_portal_stop();
        if (agent_portal_consume_wifi_reload()) {
            agent_net_reload_wifi();
        }
    }
    if (state->portal_stop_delay_ticks > 0) {
        --state->portal_stop_delay_ticks;
        if (state->portal_stop_delay_ticks == 0) {
            if (state->portal_close_after_delay) {
                agent_portal_stop();
            }
            if (agent_portal_consume_wifi_reload()) {
                agent_net_reload_wifi();
            }
        }
    }

    /* Apply live speaker volume immediately while dragging slider (zero NVS wear) */
    if (snap->volume != state->last_volume) {
        state->last_volume = snap->volume;
        agent_audio_set_volume(snap->volume);
    }

    /* Persist quick on-device changes (model, reasoning, cam, tts, web_search, volume, language) */
    if (snap->cmd_config_changed_serial != state->last_config_changed_serial) {
        state->last_config_changed_serial = snap->cmd_config_changed_serial;
        agent_store_save_quick_prefs(snap->model, snap->reasoning,
                                     snap->cam_enabled, snap->tts_enabled,
                                     snap->web_search_enabled, snap->volume, snap->language);
    }

    /* 1-tap manual Wi-Fi switch by exact SSID from Wi-Fi settings menu */
    if (snap->cmd_wifi_select_serial != state->last_wifi_select_serial) {
        state->last_wifi_select_serial = snap->cmd_wifi_select_serial;
        if (snap->wifi_select_ssid[0]) {
            agent_net_select_ssid(snap->wifi_select_ssid);
        } else {
            agent_net_select_profile((int)snap->wifi_select_idx);
        }
    }

    /* Edge-triggered voice pipeline commands */
    if (snap->cmd_new_chat_serial != state->last_new_chat_serial) {
        state->last_new_chat_serial = snap->cmd_new_chat_serial;
        agent_view_clear_photo_thumb();
        agent_pipeline_new_chat();
    }
    if (snap->cmd_cancel_serial != state->last_cancel_serial) {
        state->last_cancel_serial = snap->cmd_cancel_serial;
        agent_pipeline_cancel();
    }
    if (snap->cmd_start_record_serial != state->last_start_record_serial) {
        state->last_start_record_serial = snap->cmd_start_record_serial;
        agent_pipeline_start_record();
    }
    if (snap->cmd_stop_record_serial != state->last_stop_record_serial) {
        state->last_stop_record_serial = snap->cmd_stop_record_serial;
        agent_pipeline_stop_record();
    }
    agent_pipeline_poll(state->game);

    /* Periodically refresh Wi-Fi IP / QR URL / promoted Wi-Fi 1 / portal idle timeout (~3 Hz) */
    ++state->net_poll_counter;
    if ((state->net_poll_counter % 10U) == 0U) {
        if (agent_portal_tick()) {
            app_game_close_setup(state->game);
        }
        if (agent_net_consume_profiles_changed()) {
            agent_persisted_cfg_t *pcfg = calloc(1, sizeof(*pcfg));
            if (pcfg) {
                agent_store_get(pcfg);
                app_game_on_wifi_profiles(state->game, pcfg->wifi_ssid, pcfg->wifi2_ssid);
                mbedtls_platform_zeroize(pcfg, sizeof(*pcfg));
                free(pcfg);
            }
        }
        push_network_state(state);
    }
#endif
}

static int render(void *value)
{
    host_state_t *state = value;
    if (!state->game) return -1;
    BeginDrawing();
    if (!raylib_lite_raylib_frame_available()) {
        EndDrawing();
        return -1;
    }
    app_game_read_into(state->game, &state->snap_buf);
    int32_t max_scroll = 0;
    agent_view_render(&state->snap_buf, GAME_WIDTH, GAME_HEIGHT, &max_scroll);
    app_game_set_content_height(state->game, max_scroll);
    EndDrawing();
    return 0;
}

static uint32_t state_hash(const void *value)
{
    host_state_t *state = (host_state_t *)value;
    app_game_read_into(state->game, &state->snap_buf);
    const app_game_snapshot_t *s = &state->snap_buf;
    uint32_t hash = s->tick;
    hash = hash * 31U + (uint32_t)s->screen;
    hash = hash * 31U + (uint32_t)s->status;
    hash = hash * 31U + (uint32_t)s->reasoning;
    hash = hash * 31U + (uint32_t)s->cam_enabled;
    hash = hash * 31U + (uint32_t)s->tts_enabled;
    hash = hash * 31U + (uint32_t)s->turn_count;
    return hash * 31U + s->paused;
}

static int state_json(const void *value, char *output, size_t capacity)
{
    if (!output || !capacity) return -1;
    host_state_t *state = (host_state_t *)value;
    app_game_read_into(state->game, &state->snap_buf);
    const app_game_snapshot_t *s = &state->snap_buf;
    int size = snprintf(
        output, capacity,
        "{\"screen\":%d,\"status\":%d,\"model\":\"%s\",\"reasoning\":\"%s\","
        "\"cam\":%s,\"tts\":%s,\"has_key\":%s,\"turns\":%u,\"tick\":%lu,\"state_hash\":\"%08lx\"}",
        (int)s->screen, (int)s->status, s->model, agent_reasoning_name(s->reasoning),
        s->cam_enabled ? "true" : "false", s->tts_enabled ? "true" : "false",
        s->has_api_key ? "true" : "false", (unsigned)s->turn_count,
        (unsigned long)s->tick, (unsigned long)state_hash(value));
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
