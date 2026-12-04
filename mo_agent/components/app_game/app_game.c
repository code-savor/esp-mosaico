// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "include/app_game.h"

#define AGENT_HOLD_TICKS        12U  /* >= 0.40s = Hold-to-Talk; < 0.40s = Tap-to-Talk */
#define AGENT_MAX_RECORD_TICKS 450U  /* 15.0s max voice clip at 30 Hz */
#define AGENT_SCROLL_DRAG_PX    12
#define AGENT_WHISTLE_TICKS    360U  /* 12.0s idle -> bored whistling */
#define AGENT_SLEEPY_TICKS     780U  /* 26.0s idle -> dozing off */

/* Extensible Settings Menu layout geometry (shared with agent_view.c) */
#define MENU_LIST_X             36
#define MENU_LIST_Y             66
#define MENU_LIST_W            408
#define MENU_LIST_H            322
#define MENU_ROW_GAP             8
#define MENU_SLIDER_X0          62
#define MENU_SLIDER_X1         418

/* Data-driven Settings Menu Registry: append new items here to extend the menu! */
static const agent_menu_item_t s_menu_items[AGENT_MENU_ITEM_COUNT] = {
    { AGENT_MENU_ID_VOLUME,     AGENT_MENU_ITEM_SLIDER, "볼륨 설정", 90 },
    { AGENT_MENU_ID_LANG,       AGENT_MENU_ITEM_TOGGLE, "언어 설정", 68 },
    { AGENT_MENU_ID_WEB_SEARCH, AGENT_MENU_ITEM_TOGGLE, "웹 검색",   68 },
    { AGENT_MENU_ID_WIFI,       AGENT_MENU_ITEM_ACTION, "Wi-Fi 설정", 68 },
    { AGENT_MENU_ID_LLM,        AGENT_MENU_ITEM_ACTION, "LLM 설정",   68 },
};

static const char *s_model_presets[AGENT_MODEL_PRESET_COUNT] = {
    "gpt-6-luna",
    "gpt-5-mini",
    "gpt-5.2",
    "gpt-5-nano",
    "gpt-4.1-mini",
};

struct app_game {
    app_game_config_t config;
    app_game_snapshot_t state;

    /* Pointer tracking */
    bool was_pointer_down;
    int32_t press_x;
    int32_t press_y;
    int32_t prev_y;
    bool scroll_dragging;
    bool talk_btn_pressed_by_touch;
    int active_slider_id;       /* >= 0 while dragging an inline menu slider */
    bool slider_dirty;

    /* Sub-screen back navigation */
    agent_screen_t quick_return_screen;
    agent_screen_t setup_return_screen;

    /* Talk button hold duration */
    bool talk_held;
    uint16_t talk_hold_ticks;

    /* Smiley eyes: IMU tilt gaze, shake-to-wake & natural blinking */
    float imu_raw_x;
    float imu_raw_y;
    float imu_prev_x;
    float imu_prev_y;
    float imu_base_y;
    bool imu_seen;
    uint16_t blink_cooldown;
    uint8_t blink_frame;
    uint32_t blink_rng;

    /* Host simulator mock pipeline timer */
    uint16_t sim_phase_ticks;
};

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0U) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1U;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void emit_haptic(app_game_handle_t g, uint8_t strength, uint16_t ms)
{
    if (!g || strength == 0U || ms == 0U) return;
    g->state.haptic_strength = strength > 100U ? 100U : strength;
    g->state.haptic_ms = ms;
    ++g->state.haptic_serial;
}

static bool hit_rect(int32_t x, int32_t y, int32_t rx, int32_t ry, int32_t rw, int32_t rh)
{
    return x >= rx && x < (rx + rw) && y >= ry && y < (ry + rh);
}

static bool hit_circle(int32_t x, int32_t y, int32_t cx, int32_t cy, int32_t r)
{
    int32_t dx = x - cx;
    int32_t dy = y - cy;
    return (dx * dx + dy * dy) <= (r * r);
}

static void wake_from_idle(app_game_handle_t g)
{
    if (!g) return;
    g->state.idle_ticks = 0U;
    if (g->state.mood == AGENT_MOOD_WHISTLING || g->state.mood == AGENT_MOOD_SLEEPY) {
        g->state.mood = AGENT_MOOD_NORMAL;
    }
}

static bool ascii_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i]) {
            unsigned char a = (unsigned char)p[i];
            unsigned char b = (unsigned char)needle[i];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
            if (a != b) break;
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

static bool reply_looks_confused(const char *txt)
{
    if (!txt || !txt[0]) return true;
    static const char *const kr_cues[] = {
        "이해하지", "이해가 안", "이해하기 어", "이해 못", "이해할 수",
        "무슨 말", "무슨 뜻", "무슨 의미", "모르겠", "알 수 없",
        "불명확", "잘 안 들", "잘 들리지", "다시 말씀", "다시 한 번",
        "보이지 않", "확인할 수 없", "파악하기 어", "판단하기 어",
        "애매", "죄송", "인식하지 못", "실패", "오류",
    };
    for (size_t i = 0; i < sizeof(kr_cues) / sizeof(kr_cues[0]); ++i) {
        if (strstr(txt, kr_cues[i]) != NULL) return true;
    }
    static const char *const en_cues[] = {
        "don't understand", "didn't understand", "couldn't understand",
        "not sure", "unclear", "sorry", "can't tell", "cannot tell",
        "repeat that", "don't know what",
    };
    for (size_t i = 0; i < sizeof(en_cues) / sizeof(en_cues[0]); ++i) {
        if (ascii_contains_ci(txt, en_cues[i])) return true;
    }
    return false;
}

static bool user_text_looks_unclear(const char *txt)
{
    if (!txt) return true;
    int meaningful = 0;
    for (const unsigned char *p = (const unsigned char *)txt; *p; ++p) {
        if (*p >= 0x80U) {
            meaningful += 2; /* Non-ASCII UTF-8 (Korean etc.) */
            break;
        }
        if ((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
            ++meaningful;
            if (meaningful >= 2) break;
        }
    }
    return meaningful < 2;
}

const char *agent_model_preset(int index)
{
    if (index < 0 || index >= AGENT_MODEL_PRESET_COUNT) {
        return s_model_presets[0];
    }
    return s_model_presets[index];
}

const char *agent_reasoning_name(agent_reasoning_t r)
{
    switch (r) {
    case AGENT_REASON_NONE:   return "none";
    case AGENT_REASON_LOW:    return "low";
    case AGENT_REASON_MEDIUM: return "medium";
    case AGENT_REASON_HIGH:   return "high";
    default:                  return "low";
    }
}

const char *agent_status_label_kr(agent_status_t st)
{
    switch (st) {
    case AGENT_STATUS_NEEDS_TOKEN:  return "토큰을 먼저 연결해 주세요";
    case AGENT_STATUS_IDLE:         return "AI 버튼 또는 하단 버튼으로 말하세요";
    case AGENT_STATUS_LISTENING:    return "듣는 중...";
    case AGENT_STATUS_TRANSCRIBING: return "음성 인식 중...";
    case AGENT_STATUS_THINKING:     return "생각하는 중...";
    case AGENT_STATUS_SPEAKING:     return "답변 중 (탭하여 중단)";
    case AGENT_STATUS_ERROR:        return "오류가 발생했습니다";
    default:                        return "";
    }
}

const char *agent_status_label(agent_status_t st, agent_lang_t lang)
{
    if (lang == AGENT_LANG_EN) {
        switch (st) {
        case AGENT_STATUS_NEEDS_TOKEN:  return "Please connect API token first";
        case AGENT_STATUS_IDLE:         return "Press AI or mic button to talk";
        case AGENT_STATUS_LISTENING:    return "Listening...";
        case AGENT_STATUS_TRANSCRIBING: return "Transcribing...";
        case AGENT_STATUS_THINKING:     return "Thinking...";
        case AGENT_STATUS_SPEAKING:     return "Speaking (tap to stop)";
        case AGENT_STATUS_ERROR:        return "Something went wrong";
        default:                        return "";
        }
    }
    return agent_status_label_kr(st);
}

const agent_menu_item_t *agent_menu_items(int *out_count)
{
    if (out_count) *out_count = AGENT_MENU_ITEM_COUNT;
    return s_menu_items;
}

static int32_t compute_menu_max_scroll(void)
{
    int32_t total = 0;
    for (int i = 0; i < AGENT_MENU_ITEM_COUNT; ++i) {
        total += s_menu_items[i].row_h;
        if (i + 1 < AGENT_MENU_ITEM_COUNT) total += MENU_ROW_GAP;
    }
    int32_t max_s = total - MENU_LIST_H;
    return (max_s > 0) ? max_s : 0;
}

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle)
{
    if (!out_handle) return APP_GAME_INVALID_ARGUMENT;
    *out_handle = NULL;
    if (!config || !config->width || !config->height) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    app_game_handle_t g = calloc(1, sizeof(*g));
    if (!g) return APP_GAME_NO_MEMORY;
    g->config = *config;
    app_game_reset(g);
    *out_handle = g;
    return APP_GAME_OK;
}

void app_game_destroy(app_game_handle_t *handle)
{
    if (!handle || !*handle) return;
    free(*handle);
    *handle = NULL;
}

void app_game_reset(app_game_handle_t handle)
{
    if (!handle) return;
    uint32_t haptic_serial = handle->state.haptic_serial;
    memset(&handle->state, 0, sizeof(handle->state));
    handle->state.haptic_serial = haptic_serial;

    copy_str(handle->state.model, sizeof(handle->state.model), s_model_presets[0]); /* gpt-6-luna */
    handle->state.reasoning = AGENT_REASON_LOW;
    handle->state.cam_enabled = false;
    handle->state.tts_enabled = true;
    handle->state.web_search_enabled = true;
    handle->state.volume = 82U;
    handle->state.language = AGENT_LANG_KO;
    handle->state.screen = AGENT_SCREEN_MAIN;
    handle->state.status = AGENT_STATUS_NEEDS_TOKEN;
    handle->state.menu_scroll_y = 0;
    handle->state.menu_max_scroll_y = compute_menu_max_scroll();

    copy_str(handle->state.setup_url, sizeof(handle->state.setup_url), "http://192.168.0.2/setup");
    copy_str(handle->state.setup_pin, sizeof(handle->state.setup_pin), "4829");
    copy_str(handle->state.wifi_ssid, sizeof(handle->state.wifi_ssid), "Wi-Fi");
    copy_str(handle->state.wifi_ip, sizeof(handle->state.wifi_ip), "");

    if (handle->config.sim_mode) {
        /* Host simulator starts ready with sample connected status for interactive preview */
        handle->state.has_api_key = true;
        handle->state.wifi_connected = true;
        handle->state.status = AGENT_STATUS_IDLE;
        copy_str(handle->state.wifi_ssid, sizeof(handle->state.wifi_ssid), "Home-WiFi");
        copy_str(handle->state.wifi_ip, sizeof(handle->state.wifi_ip), "192.168.0.2");
        copy_str(handle->state.wifi1_ssid, sizeof(handle->state.wifi1_ssid), "Home-WiFi");
        copy_str(handle->state.wifi2_ssid, sizeof(handle->state.wifi2_ssid), "My-Hotspot");
        copy_str(handle->state.user_text, sizeof(handle->state.user_text),
                 "오늘 서울 날씨랑 짧은 응원 한마디 해줘");
        copy_str(handle->state.reply_text, sizeof(handle->state.reply_text),
                 "안녕하세요! Mo Agent입니다.\n"
                 "현재 gpt-6-luna (추론: low) 모델로 준비되어 있습니다.\n\n"
                 "하단 TALK 버튼이나 전면 AI 버튼을 눌러 음성으로 질문해 보세요. "
                 "CAM을 켜면 지금 보이는 장면도 함께 분석해 드립니다!");
        handle->state.turn_count = 1U;
    }

    handle->was_pointer_down = false;
    handle->scroll_dragging = false;
    handle->talk_btn_pressed_by_touch = false;
    handle->active_slider_id = -1;
    handle->slider_dirty = false;
    handle->quick_return_screen = AGENT_SCREEN_MAIN;
    handle->setup_return_screen = AGENT_SCREEN_MAIN;
    handle->talk_held = false;
    handle->talk_hold_ticks = 0U;
    handle->sim_phase_ticks = 0U;
}

void app_game_set_paused(app_game_handle_t handle, bool paused)
{
    if (handle) handle->state.paused = paused;
}

void app_game_open_menu(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->state.screen = AGENT_SCREEN_MENU;
    handle->state.menu_scroll_y = 0;
    handle->state.menu_max_scroll_y = compute_menu_max_scroll();
    handle->active_slider_id = -1;
    handle->slider_dirty = false;
    emit_haptic(handle, 26U, 12U);
}

void app_game_close_menu(app_game_handle_t handle)
{
    if (!handle) return;
    handle->state.screen = AGENT_SCREEN_MAIN;
    handle->active_slider_id = -1;
    emit_haptic(handle, 22U, 10U);
}

void app_game_open_wifi(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->state.screen = AGENT_SCREEN_WIFI;
    emit_haptic(handle, 26U, 12U);
}

void app_game_close_wifi(app_game_handle_t handle)
{
    if (!handle) return;
    handle->state.screen = AGENT_SCREEN_MENU;
    emit_haptic(handle, 22U, 10U);
}

void app_game_open_setup(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    if (handle->state.screen != AGENT_SCREEN_SETUP) {
        handle->setup_return_screen = handle->state.screen;
    }
    handle->state.screen = AGENT_SCREEN_SETUP;
    handle->state.portal_active = true;
    ++handle->state.cmd_portal_open_serial;
    emit_haptic(handle, 30U, 15U);
}

void app_game_close_setup(app_game_handle_t handle)
{
    if (!handle) return;
    agent_screen_t target = handle->setup_return_screen;
    if (target == AGENT_SCREEN_SETUP) target = AGENT_SCREEN_MAIN;
    handle->state.screen = target;
    if (handle->state.portal_active) {
        handle->state.portal_active = false;
        ++handle->state.cmd_portal_close_serial;
    }
    emit_haptic(handle, 25U, 12U);
}

void app_game_open_quick(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->quick_return_screen =
        (handle->state.screen == AGENT_SCREEN_MENU) ? AGENT_SCREEN_MENU : AGENT_SCREEN_MAIN;
    handle->state.screen = AGENT_SCREEN_QUICK;
    emit_haptic(handle, 28U, 14U);
}

void app_game_close_quick(app_game_handle_t handle)
{
    if (!handle) return;
    handle->state.screen = handle->quick_return_screen;
    emit_haptic(handle, 22U, 10U);
}

void app_game_set_volume(app_game_handle_t handle, uint8_t volume_0_100)
{
    if (!handle) return;
    if (volume_0_100 > 100U) volume_0_100 = 100U;
    handle->state.volume = volume_0_100;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 20U, 8U);
}

void app_game_set_language(app_game_handle_t handle, agent_lang_t lang)
{
    if (!handle || lang >= AGENT_LANG_COUNT) return;
    if (handle->state.language == lang) return;
    handle->state.language = lang;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 26U, 12U);
}

void app_game_toggle_web_search(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->state.web_search_enabled = !handle->state.web_search_enabled;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 26U, 12U);
}

void app_game_select_wifi_profile(app_game_handle_t handle, int index)
{
    if (!handle || index < 0 || index > 2) return;
    handle->state.wifi_select_idx = (int8_t)index;
    handle->state.wifi_select_ssid[0] = '\0';
    ++handle->state.cmd_wifi_select_serial;
    emit_haptic(handle, 30U, 16U);
}

void app_game_select_wifi_ssid(app_game_handle_t handle, const char *ssid)
{
    if (!handle || !ssid || !ssid[0]) return;
    copy_str(handle->state.wifi_select_ssid, sizeof(handle->state.wifi_select_ssid), ssid);
    ++handle->state.cmd_wifi_select_serial;
    emit_haptic(handle, 30U, 16U);
}

void app_game_set_model(app_game_handle_t handle, const char *model_name)
{
    if (!handle || !model_name || !model_name[0]) return;
    copy_str(handle->state.model, sizeof(handle->state.model), model_name);
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 28U, 14U);
}

void app_game_set_reasoning(app_game_handle_t handle, agent_reasoning_t reasoning)
{
    if (!handle || reasoning >= AGENT_REASON_COUNT) return;
    handle->state.reasoning = reasoning;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 26U, 12U);
}

void app_game_toggle_cam(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->state.cam_enabled = !handle->state.cam_enabled;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 32U, 16U);
}

void app_game_toggle_tts(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    wake_from_idle(handle);
    handle->state.tts_enabled = !handle->state.tts_enabled;
    ++handle->state.cmd_config_changed_serial;
    emit_haptic(handle, 28U, 14U);
}

void app_game_new_chat(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    if (handle->state.status == AGENT_STATUS_LISTENING ||
        handle->state.status == AGENT_STATUS_SPEAKING) {
        ++handle->state.cmd_cancel_serial;
    }
    handle->state.user_text[0] = '\0';
    handle->state.reply_text[0] = '\0';
    handle->state.error_text[0] = '\0';
    handle->state.scroll_y = 0;
    handle->state.max_scroll_y = 0;
    handle->state.turn_count = 0U;
    handle->state.attached_photo = false;
    handle->state.used_web_search = false;
    handle->state.tap_to_talk_active = false;
    handle->state.mood = AGENT_MOOD_NORMAL;
    handle->state.idle_ticks = 0U;
    handle->state.status = handle->state.has_api_key ? AGENT_STATUS_IDLE : AGENT_STATUS_NEEDS_TOKEN;
    ++handle->state.cmd_new_chat_serial;
    emit_haptic(handle, 35U, 18U);
}

static void finish_recording(app_game_handle_t handle)
{
    handle->state.tap_to_talk_active = false;
    handle->talk_held = false;
    handle->talk_hold_ticks = 0U;
    handle->state.status = AGENT_STATUS_TRANSCRIBING;
    handle->state.attached_photo = handle->state.cam_enabled;
    handle->state.mic_level = 0.0f;
    handle->sim_phase_ticks = 0U;
    ++handle->state.cmd_stop_record_serial;
    emit_haptic(handle, 40U, 20U);
}

void app_game_talk_button(app_game_handle_t handle, bool pressed)
{
    if (!handle || handle->state.paused) return;
    if (handle->state.screen != AGENT_SCREEN_MAIN) {
        if (pressed) {
            if (handle->state.screen == AGENT_SCREEN_SETUP) {
                app_game_close_setup(handle);
            } else {
                handle->state.screen = AGENT_SCREEN_MAIN;
                emit_haptic(handle, 22U, 10U);
            }
        }
        return;
    }

    if (pressed) {
        if (!handle->state.has_api_key) {
            app_game_open_setup(handle);
            return;
        }
        if (handle->state.status == AGENT_STATUS_SPEAKING) {
            /* Barge-in: stop speaking immediately */
            ++handle->state.cmd_cancel_serial;
            handle->state.status = AGENT_STATUS_IDLE;
            handle->state.mic_level = 0.0f;
            emit_haptic(handle, 35U, 18U);
            return;
        }
        if (handle->state.status == AGENT_STATUS_TRANSCRIBING ||
            handle->state.status == AGENT_STATUS_THINKING) {
            return;
        }
        if (handle->state.status == AGENT_STATUS_LISTENING && handle->state.tap_to_talk_active) {
            /* Second tap ends Tap-to-Talk recording */
            finish_recording(handle);
            return;
        }
        if (handle->state.status == AGENT_STATUS_IDLE || handle->state.status == AGENT_STATUS_ERROR) {
            handle->state.status = AGENT_STATUS_LISTENING;
            handle->state.mood = AGENT_MOOD_NORMAL;
            handle->state.idle_ticks = 0U;
            handle->state.error_text[0] = '\0';
            handle->state.record_ticks = 0U;
            handle->state.tap_to_talk_active = false;
            handle->talk_held = true;
            handle->talk_hold_ticks = 0U;
            ++handle->state.cmd_start_record_serial;
            emit_haptic(handle, 45U, 24U);
        }
    } else {
        if (handle->talk_held && handle->state.status == AGENT_STATUS_LISTENING) {
            handle->talk_held = false;
            if (handle->talk_hold_ticks >= AGENT_HOLD_TICKS) {
                /* Hold-to-Talk release -> stop & send */
                finish_recording(handle);
            } else {
                /* Short tap -> stay in Tap-to-Talk mode until next tap */
                handle->state.tap_to_talk_active = true;
            }
        }
    }
}

void app_game_set_content_height(app_game_handle_t handle, int32_t max_scroll_y)
{
    if (!handle) return;
    handle->state.max_scroll_y = max_scroll_y > 0 ? max_scroll_y : 0;
    if (handle->state.scroll_y > handle->state.max_scroll_y) {
        handle->state.scroll_y = handle->state.max_scroll_y;
    }
    if (handle->state.scroll_y < 0) {
        handle->state.scroll_y = 0;
    }
}

static void handle_main_tap(app_game_handle_t g, int32_t x, int32_t y)
{
    /* Top bar (y=16..54): Model pill (66..282) | 새 대화 (288..360) | ⋮ Menu (366..414) */
    if (hit_rect(x, y, 64, 12, 220, 48)) {
        app_game_open_quick(g);
        return;
    }
    if (hit_rect(x, y, 286, 12, 76, 48)) {
        app_game_new_chat(g);
        return;
    }
    if (hit_rect(x, y, 364, 12, 56, 48)) {
        app_game_open_menu(g);
        return;
    }
    /* Bottom 3-button circular dock: CAM (128,418) | MIC (240,414) | TTS (352,418) */
    if (hit_circle(x, y, 128, 418, 42)) {
        app_game_toggle_cam(g);
        return;
    }
    if (hit_circle(x, y, 352, 418, 42)) {
        app_game_toggle_tts(g);
        return;
    }
    /* Center tap during NEEDS_TOKEN opens Setup; during SPEAKING interrupts */
    if (g->state.status == AGENT_STATUS_NEEDS_TOKEN && hit_rect(x, y, 60, 120, 360, 240)) {
        app_game_open_setup(g);
    } else if (g->state.status == AGENT_STATUS_SPEAKING && hit_rect(x, y, 40, 80, 400, 290)) {
        app_game_talk_button(g, true);
    }
}

static int hit_menu_item_index(const app_game_handle_t g, int32_t x, int32_t y)
{
    if (!hit_rect(x, y, MENU_LIST_X, MENU_LIST_Y, MENU_LIST_W, MENU_LIST_H)) {
        return -1;
    }
    int32_t ry = MENU_LIST_Y - g->state.menu_scroll_y;
    for (int i = 0; i < AGENT_MENU_ITEM_COUNT; ++i) {
        int32_t rh = s_menu_items[i].row_h;
        if (y >= ry && y < ry + rh) {
            return i;
        }
        ry += rh + MENU_ROW_GAP;
    }
    return -1;
}

static void apply_menu_slider_x(app_game_handle_t g, int slider_id, int32_t x)
{
    int32_t span = MENU_SLIDER_X1 - MENU_SLIDER_X0;
    int32_t rel = x - MENU_SLIDER_X0;
    if (rel < 0) rel = 0;
    if (rel > span) rel = span;
    uint8_t pct = (uint8_t)((rel * 100 + span / 2) / span);
    if (slider_id == AGENT_MENU_ID_VOLUME && g->state.volume != pct) {
        g->state.volume = pct;
        g->slider_dirty = true;
    }
}

static void handle_menu_tap(app_game_handle_t g, int32_t x, int32_t y)
{
    /* Bottom CLOSE button (x=140..340, y=402..454) */
    if (hit_rect(x, y, 130, 398, 220, 62)) {
        app_game_close_menu(g);
        return;
    }
    int idx = hit_menu_item_index(g, x, y);
    if (idx < 0) return;
    switch (s_menu_items[idx].id) {
    case AGENT_MENU_ID_LANG:
        if (x >= 358) {
            app_game_set_language(g, AGENT_LANG_EN);
        } else if (x >= 278) {
            app_game_set_language(g, AGENT_LANG_KO);
        } else {
            app_game_set_language(g, (g->state.language == AGENT_LANG_KO)
                                         ? AGENT_LANG_EN : AGENT_LANG_KO);
        }
        break;
    case AGENT_MENU_ID_WEB_SEARCH:
        if (x >= 358) {
            if (g->state.web_search_enabled) app_game_toggle_web_search(g);
        } else if (x >= 278) {
            if (!g->state.web_search_enabled) app_game_toggle_web_search(g);
        } else {
            app_game_toggle_web_search(g);
        }
        break;
    case AGENT_MENU_ID_WIFI:
        app_game_open_wifi(g);
        break;
    case AGENT_MENU_ID_LLM:
        app_game_open_quick(g);
        break;
    default:
        break;
    }
}

static void handle_wifi_tap(app_game_handle_t g, int32_t x, int32_t y)
{
    /* Wi-Fi 1 quick-switch card (x=40..440, y=170..236) */
    if (g->state.wifi1_ssid[0] && hit_rect(x, y, 40, 170, 400, 66)) {
        app_game_select_wifi_ssid(g, g->state.wifi1_ssid);
        return;
    }
    /* Wi-Fi 2 quick-switch card (x=40..440, y=248..314) */
    if (g->state.wifi2_ssid[0] && hit_rect(x, y, 40, 248, 400, 66)) {
        app_game_select_wifi_ssid(g, g->state.wifi2_ssid);
        return;
    }
    /* Bottom action row: [모바일 QR 설정] (x=44..244) | [뒤로] (x=256..436) at y=390..448 */
    if (hit_rect(x, y, 44, 386, 200, 62)) {
        app_game_open_setup(g);
        return;
    }
    if (hit_rect(x, y, 256, 386, 180, 62)) {
        app_game_close_wifi(g);
        return;
    }
}

static void handle_setup_tap(app_game_handle_t g, int32_t x, int32_t y)
{
    /* Bottom CLOSE/BACK button (x=140..340, y=402..456) */
    if (hit_rect(x, y, 130, 398, 220, 62)) {
        app_game_close_setup(g);
    }
}

static void handle_quick_tap(app_game_handle_t g, int32_t x, int32_t y)
{
    /* 5 model preset chips: rows y=94..268 */
    for (int i = 0; i < AGENT_MODEL_PRESET_COUNT; ++i) {
        int col = i % 2;
        int row = i / 2;
        int bx = (i == 4) ? 136 : (48 + col * 196);
        int by = 92 + row * 54;
        int bw = (i == 4) ? 208 : 188;
        if (hit_rect(x, y, bx, by, bw, 44)) {
            app_game_set_model(g, s_model_presets[i]);
            return;
        }
    }
    /* 4 reasoning effort pills: y=296..344 */
    for (int r = 0; r < AGENT_REASON_COUNT; ++r) {
        int rx = 44 + r * 99;
        if (hit_rect(x, y, rx, 294, 93, 48)) {
            app_game_set_reasoning(g, (agent_reasoning_t)r);
            return;
        }
    }
    /* Bottom action row: [QR SETUP] (x=48..228) | [DONE] (x=248..432) at y=384..444 */
    if (hit_rect(x, y, 48, 384, 180, 58)) {
        app_game_open_setup(g);
        return;
    }
    if (hit_rect(x, y, 248, 384, 184, 58)) {
        app_game_close_quick(g);
        return;
    }
}

void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed)
{
    if (!handle) return;
    int32_t cx = x < 0 ? 0 : (x >= handle->config.width ? handle->config.width - 1 : x);
    int32_t cy = y < 0 ? 0 : (y >= handle->config.height ? handle->config.height - 1 : y);

    bool just_pressed = pressed && !handle->was_pointer_down;
    bool just_released = !pressed && handle->was_pointer_down;
    handle->was_pointer_down = pressed;

    if (handle->state.paused) {
        if (!pressed) {
            handle->scroll_dragging = false;
            handle->talk_btn_pressed_by_touch = false;
        }
        return;
    }

    if (just_pressed) {
        wake_from_idle(handle);
        handle->press_x = cx;
        handle->press_y = cy;
        handle->prev_y = cy;
        handle->scroll_dragging = false;
        handle->talk_btn_pressed_by_touch = false;
        handle->active_slider_id = -1;
        handle->slider_dirty = false;

        /* Immediate press response on the center circular MIC button for crisp Hold-to-Talk */
        if (handle->state.screen == AGENT_SCREEN_MAIN && hit_circle(cx, cy, 240, 414, 48)) {
            handle->talk_btn_pressed_by_touch = true;
            app_game_talk_button(handle, true);
        } else if (handle->state.screen == AGENT_SCREEN_MENU) {
            int idx = hit_menu_item_index(handle, cx, cy);
            if (idx >= 0 && s_menu_items[idx].kind == AGENT_MENU_ITEM_SLIDER) {
                handle->active_slider_id = (int)s_menu_items[idx].id;
                apply_menu_slider_x(handle, handle->active_slider_id, cx);
            }
        }
    } else if (pressed) {
        if (handle->talk_btn_pressed_by_touch) {
            return;
        }
        if (handle->state.screen == AGENT_SCREEN_MENU && handle->active_slider_id >= 0) {
            apply_menu_slider_x(handle, handle->active_slider_id, cx);
            return;
        }
        if (handle->state.screen == AGENT_SCREEN_MENU && handle->state.menu_max_scroll_y > 0) {
            int32_t dy_total = cy - handle->press_y;
            if (!handle->scroll_dragging && abs(dy_total) >= AGENT_SCROLL_DRAG_PX) {
                handle->scroll_dragging = true;
            }
            if (handle->scroll_dragging) {
                int32_t step = handle->prev_y - cy;
                int32_t next_s = handle->state.menu_scroll_y + step;
                if (next_s < 0) next_s = 0;
                if (next_s > handle->state.menu_max_scroll_y) next_s = handle->state.menu_max_scroll_y;
                handle->state.menu_scroll_y = next_s;
                handle->prev_y = cy;
            }
        } else if (handle->state.screen == AGENT_SCREEN_MAIN && handle->state.max_scroll_y > 0) {
            int32_t dy_total = cy - handle->press_y;
            if (!handle->scroll_dragging && abs(dy_total) >= AGENT_SCROLL_DRAG_PX) {
                handle->scroll_dragging = true;
            }
            if (handle->scroll_dragging) {
                int32_t step = handle->prev_y - cy;
                int32_t next_s = handle->state.scroll_y + step;
                if (next_s < 0) next_s = 0;
                if (next_s > handle->state.max_scroll_y) next_s = handle->state.max_scroll_y;
                handle->state.scroll_y = next_s;
                handle->prev_y = cy;
            }
        }
    } else if (just_released) {
        if (handle->talk_btn_pressed_by_touch) {
            handle->talk_btn_pressed_by_touch = false;
            app_game_talk_button(handle, false);
            return;
        }
        if (handle->active_slider_id >= 0) {
            handle->active_slider_id = -1;
            if (handle->slider_dirty) {
                handle->slider_dirty = false;
                ++handle->state.cmd_config_changed_serial;
                emit_haptic(handle, 22U, 10U);
            }
            return;
        }
        if (!handle->scroll_dragging && abs(cx - handle->press_x) < 28 && abs(cy - handle->press_y) < 28) {
            if (handle->state.screen == AGENT_SCREEN_MAIN) {
                handle_main_tap(handle, cx, cy);
            } else if (handle->state.screen == AGENT_SCREEN_MENU) {
                handle_menu_tap(handle, cx, cy);
            } else if (handle->state.screen == AGENT_SCREEN_WIFI) {
                handle_wifi_tap(handle, cx, cy);
            } else if (handle->state.screen == AGENT_SCREEN_SETUP) {
                handle_setup_tap(handle, cx, cy);
            } else if (handle->state.screen == AGENT_SCREEN_QUICK) {
                handle_quick_tap(handle, cx, cy);
            }
        }
        handle->scroll_dragging = false;
    }
}

void app_game_set_imu(app_game_handle_t handle, float ax, float ay)
{
    if (!handle || !isfinite(ax) || !isfinite(ay)) return;
    if (handle->imu_seen) {
        float motion = fabsf(ax - handle->imu_prev_x) + fabsf(ay - handle->imu_prev_y);
        if (motion > 0.42f) {
            wake_from_idle(handle);
        }
    }
    handle->imu_prev_x = ax;
    handle->imu_prev_y = ay;
    handle->imu_raw_x = ax;
    handle->imu_raw_y = ay;
    if (!handle->imu_seen) {
        handle->imu_base_y = ay;
        handle->imu_seen = true;
    }
}

void app_game_on_network_state(app_game_handle_t handle, bool wifi_connected,
                               const char *ssid, const char *ip_str,
                               const char *setup_url, const char *pin)
{
    if (!handle) return;
    handle->state.wifi_connected = wifi_connected;
    if (ssid) copy_str(handle->state.wifi_ssid, sizeof(handle->state.wifi_ssid), ssid);
    if (ip_str) copy_str(handle->state.wifi_ip, sizeof(handle->state.wifi_ip), ip_str);
    if (setup_url && setup_url[0]) {
        copy_str(handle->state.setup_url, sizeof(handle->state.setup_url), setup_url);
    }
    if (pin && pin[0]) {
        copy_str(handle->state.setup_pin, sizeof(handle->state.setup_pin), pin);
    }
}

void app_game_on_wifi_profiles(app_game_handle_t handle, const char *wifi1_ssid,
                               const char *wifi2_ssid)
{
    if (!handle) return;
    copy_str(handle->state.wifi1_ssid, sizeof(handle->state.wifi1_ssid), wifi1_ssid ? wifi1_ssid : "");
    copy_str(handle->state.wifi2_ssid, sizeof(handle->state.wifi2_ssid), wifi2_ssid ? wifi2_ssid : "");
}

void app_game_on_config_loaded(app_game_handle_t handle, bool has_api_key,
                               const char *model, agent_reasoning_t reasoning,
                               bool cam_enabled, bool tts_enabled,
                               bool web_search_enabled, uint8_t volume,
                               agent_lang_t language)
{
    if (!handle) return;
    handle->state.has_api_key = has_api_key;
    if (model && model[0]) {
        copy_str(handle->state.model, sizeof(handle->state.model), model);
    }
    if (reasoning < AGENT_REASON_COUNT) {
        handle->state.reasoning = reasoning;
    }
    handle->state.cam_enabled = cam_enabled;
    handle->state.tts_enabled = tts_enabled;
    handle->state.web_search_enabled = web_search_enabled;
    handle->state.volume = (volume > 100U) ? 100U : volume;
    if (language < AGENT_LANG_COUNT) {
        handle->state.language = language;
    }
    if (has_api_key) {
        if (handle->state.status == AGENT_STATUS_NEEDS_TOKEN) {
            handle->state.status = AGENT_STATUS_IDLE;
        }
        if (handle->state.screen == AGENT_SCREEN_SETUP) {
            handle->setup_return_screen = AGENT_SCREEN_MAIN;
            app_game_close_setup(handle);
        }
    } else {
        handle->state.status = AGENT_STATUS_NEEDS_TOKEN;
        app_game_open_setup(handle);
    }
}

void app_game_on_mic_level(app_game_handle_t handle, float level_01)
{
    if (!handle || !isfinite(level_01)) return;
    if (level_01 < 0.0f) level_01 = 0.0f;
    if (level_01 > 1.0f) level_01 = 1.0f;
    handle->state.mic_level = handle->state.mic_level * 0.55f + level_01 * 0.45f;
}

void app_game_on_transcribed(app_game_handle_t handle, const char *user_utf8, bool with_photo)
{
    if (!handle) return;
    copy_str(handle->state.user_text, sizeof(handle->state.user_text), user_utf8 ? user_utf8 : "");
    handle->state.attached_photo = with_photo;
    handle->state.mood = user_text_looks_unclear(user_utf8) ? AGENT_MOOD_CONFUSED : AGENT_MOOD_NORMAL;
    handle->state.idle_ticks = 0U;
    handle->state.status = AGENT_STATUS_THINKING;
    handle->state.scroll_y = 0;
    handle->sim_phase_ticks = 0U;
}

void app_game_on_reply_received(app_game_handle_t handle, const char *reply_utf8,
                                bool will_speak, bool used_web_search)
{
    if (!handle) return;
    copy_str(handle->state.reply_text, sizeof(handle->state.reply_text), reply_utf8 ? reply_utf8 : "");
    handle->state.error_text[0] = '\0';
    handle->state.scroll_y = 0;
    handle->state.idle_ticks = 0U;
    handle->state.used_web_search = used_web_search;
    handle->state.mood = reply_looks_confused(reply_utf8) ? AGENT_MOOD_CONFUSED : AGENT_MOOD_NORMAL;
    ++handle->state.turn_count;
    handle->state.status = (will_speak && handle->state.tts_enabled)
                               ? AGENT_STATUS_SPEAKING
                               : AGENT_STATUS_IDLE;
    handle->sim_phase_ticks = 0U;
    emit_haptic(handle, 35U, 18U);
}

void app_game_on_speaking_done(app_game_handle_t handle)
{
    if (!handle) return;
    if (handle->state.status == AGENT_STATUS_SPEAKING) {
        handle->state.status = AGENT_STATUS_IDLE;
        handle->state.mic_level = 0.0f;
        handle->state.idle_ticks = 0U;
    }
}

void app_game_on_error(app_game_handle_t handle, const char *error_utf8)
{
    if (!handle) return;
    copy_str(handle->state.error_text, sizeof(handle->state.error_text),
             error_utf8 ? error_utf8 : "요청 처리에 실패했습니다.");
    handle->state.status = AGENT_STATUS_ERROR;
    handle->state.mood = AGENT_MOOD_CONFUSED;
    handle->state.idle_ticks = 0U;
    handle->state.tap_to_talk_active = false;
    handle->talk_held = false;
    handle->state.mic_level = 0.0f;
    emit_haptic(handle, 60U, 45U);
}

void app_game_update(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) return;
    ++handle->state.tick;

    /* 1) Update smooth pupil gaze from device IMU tilt angle */
    float target_gx = 0.0f;
    float target_gy = 0.0f;
    if (handle->imu_seen) {
        /* Slowly adapt vertical resting pitch so both desk-flat and handheld angles recenter */
        handle->imu_base_y += (handle->imu_raw_y - handle->imu_base_y) * 0.012f;
        float dx = handle->imu_raw_x * 1.45f;
        float dy = (handle->imu_raw_y - handle->imu_base_y) * 1.65f;
        if (fabsf(dx) < 0.06f) dx = 0.0f;
        if (fabsf(dy) < 0.06f) dy = 0.0f;
        target_gx = dx;
        target_gy = dy;
    } else if (handle->config.sim_mode) {
        /* Gentle organic idle glance when running without hardware IMU */
        float t = (float)handle->state.tick * 0.04f;
        target_gx = 0.35f * sinf(t);
        target_gy = 0.18f * cosf(t * 0.7f);
    }
    if (target_gx < -1.0f) target_gx = -1.0f;
    if (target_gx >  1.0f) target_gx =  1.0f;
    if (target_gy < -1.0f) target_gy = -1.0f;
    if (target_gy >  1.0f) target_gy =  1.0f;
    handle->state.gaze_x += (target_gx - handle->state.gaze_x) * 0.22f;
    handle->state.gaze_y += (target_gy - handle->state.gaze_y) * 0.22f;

    /* 2) Natural occasional eye blinking (every ~2.4..5.4s, occasional cute double-blink) */
    if (handle->blink_rng == 0U) {
        handle->blink_rng = 0x5A3C9E17U;
        handle->blink_cooldown = 75U;
    }
    if (handle->blink_frame > 0U) {
        /* 7-tick smooth close & open curve: 1->0.45, 2->0.90, 3->1.0, 4->1.0, 5->0.70, 6->0.30, 7->0 */
        static const float s_blink_curve[8] = {0.0f, 0.45f, 0.92f, 1.0f, 1.0f, 0.70f, 0.30f, 0.0f};
        handle->state.blink = s_blink_curve[handle->blink_frame];
        ++handle->blink_frame;
        if (handle->blink_frame >= 8U) {
            handle->blink_frame = 0U;
            handle->state.blink = 0.0f;
        }
    } else {
        handle->state.blink = 0.0f;
        if (handle->blink_cooldown > 0U) {
            --handle->blink_cooldown;
        } else {
            handle->blink_frame = 1U;
            /* LCG pseudo-random next blink interval */
            handle->blink_rng = handle->blink_rng * 1664525U + 1013904223U;
            uint32_t r = (handle->blink_rng >> 16) & 0xFFFFU;
            /* 18% chance of a cute quick double-blink (12 ticks later), else 72..165 ticks */
            handle->blink_cooldown = ((r % 11U) < 2U) ? 12U : (uint16_t)(72U + (r % 94U));
        }
    }

    /* 3) Idle boredom progression: awake -> whistling (12s) -> sleepy dozing (26s+) */
    if (handle->state.status == AGENT_STATUS_IDLE && handle->state.screen == AGENT_SCREEN_MAIN) {
        if (handle->state.mood != AGENT_MOOD_CONFUSED) {
            ++handle->state.idle_ticks;
            if (handle->state.idle_ticks < AGENT_WHISTLE_TICKS) {
                handle->state.mood = AGENT_MOOD_NORMAL;
            } else if (handle->state.idle_ticks < AGENT_SLEEPY_TICKS) {
                handle->state.mood = AGENT_MOOD_WHISTLING;
            } else {
                /* Alternate 20s dozing off <-> 10s bored whistling so it stays lively */
                uint32_t cycle = (handle->state.idle_ticks - AGENT_SLEEPY_TICKS) % 900U;
                handle->state.mood = (cycle < 600U) ? AGENT_MOOD_SLEEPY : AGENT_MOOD_WHISTLING;
            }
        }
    } else if (handle->state.status != AGENT_STATUS_ERROR) {
        handle->state.idle_ticks = 0U;
    }

    if (handle->state.status == AGENT_STATUS_LISTENING) {
        ++handle->state.record_ticks;
        if (handle->talk_held) {
            ++handle->talk_hold_ticks;
        }
        if (handle->config.sim_mode) {
            float t = (float)handle->state.tick * 0.24f;
            float wave = 0.35f + 0.35f * sinf(t) + 0.22f * cosf(t * 2.3f);
            app_game_on_mic_level(handle, wave);
        }
        if (handle->state.record_ticks >= AGENT_MAX_RECORD_TICKS) {
            finish_recording(handle);
        }
    } else if (handle->config.sim_mode) {
        /* Host simulator interactive pipeline preview */
        if (handle->state.status == AGENT_STATUS_TRANSCRIBING) {
            ++handle->sim_phase_ticks;
            if (handle->sim_phase_ticks >= 24U) {
                app_game_on_transcribed(
                    handle,
                    handle->state.attached_photo
                        ? "지금 카메라에 보이는 게 뭐야?"
                        : "ESP-Mosaico에서 추론 모델 잘 동작해?",
                    handle->state.attached_photo);
            }
        } else if (handle->state.status == AGENT_STATUS_THINKING) {
            ++handle->sim_phase_ticks;
            if (handle->sim_phase_ticks >= 36U) {
                char buf[384];
                snprintf(buf, sizeof(buf),
                         "[%s · %s] %s",
                         handle->state.model,
                         agent_reasoning_name(handle->state.reasoning),
                         handle->state.attached_photo
                             ? "카메라 이미지를 함께 분석했습니다! 깔끔한 데스크 위 테스트 화면이 보입니다. 궁금한 점을 더 물어보세요."
                             : "네! 16kHz 마이크 녹음과 24kHz TTS 음성 스트리밍까지 완벽하게 준비되었습니다. 다음 질문도 편하게 말씀해 주세요!");
                app_game_on_reply_received(handle, buf, handle->state.tts_enabled,
                                           handle->state.web_search_enabled);
            }
        } else if (handle->state.status == AGENT_STATUS_SPEAKING) {
            ++handle->sim_phase_ticks;
            float t = (float)handle->state.tick * 0.32f;
            app_game_on_mic_level(handle, 0.40f + 0.35f * fabsf(sinf(t)));
            if (handle->sim_phase_ticks >= 75U) {
                app_game_on_speaking_done(handle);
            }
        }
    }
}

app_game_snapshot_t app_game_read(app_game_handle_t handle)
{
    return handle ? handle->state : (app_game_snapshot_t){0};
}

void app_game_read_into(app_game_handle_t handle, app_game_snapshot_t *out)
{
    if (!out) return;
    if (handle) {
        *out = handle->state;
    } else {
        memset(out, 0, sizeof(*out));
    }
}
