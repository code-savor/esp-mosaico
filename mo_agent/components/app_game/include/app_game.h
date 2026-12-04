// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AGENT_MODEL_MAX_LEN      48
#define AGENT_URL_MAX_LEN        64
#define AGENT_PIN_LEN             5
#define AGENT_USER_TEXT_MAX     384
#define AGENT_REPLY_TEXT_MAX   2048
#define AGENT_ERROR_TEXT_MAX    160
#define AGENT_MODEL_PRESET_COUNT  5

typedef struct app_game *app_game_handle_t;

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    AGENT_SCREEN_MAIN = 0,
    AGENT_SCREEN_MENU,   /* Extensible Settings Menu (opened via top-right ⋮ button) */
    AGENT_SCREEN_WIFI,   /* Wi-Fi settings & 1-tap Wi-Fi 1/2 switch */
    AGENT_SCREEN_QUICK,  /* LLM settings (model + reasoning) */
    AGENT_SCREEN_SETUP,  /* Mobile QR Setup Portal */
} agent_screen_t;

typedef enum {
    AGENT_LANG_KO = 0,
    AGENT_LANG_EN,
    AGENT_LANG_COUNT,
} agent_lang_t;

typedef enum {
    AGENT_MENU_ITEM_ACTION = 0, /* Tappable row -> opens sub-screen or action */
    AGENT_MENU_ITEM_SLIDER,     /* Inline horizontal slider bar (no sub-menu) */
    AGENT_MENU_ITEM_TOGGLE,     /* Inline segmented toggle row (e.g., KO / EN) */
} agent_menu_item_kind_t;

typedef enum {
    AGENT_MENU_ID_VOLUME = 0,
    AGENT_MENU_ID_LANG,
    AGENT_MENU_ID_WEB_SEARCH,
    AGENT_MENU_ID_WIFI,
    AGENT_MENU_ID_LLM,
    AGENT_MENU_ITEM_COUNT,
} agent_menu_item_id_t;

typedef struct {
    agent_menu_item_id_t id;
    agent_menu_item_kind_t kind;
    const char *title;
    int16_t row_h;
} agent_menu_item_t;

typedef enum {
    AGENT_STATUS_NEEDS_TOKEN = 0,
    AGENT_STATUS_IDLE,
    AGENT_STATUS_LISTENING,
    AGENT_STATUS_TRANSCRIBING,
    AGENT_STATUS_THINKING,
    AGENT_STATUS_SPEAKING,
    AGENT_STATUS_ERROR,
} agent_status_t;

typedef enum {
    AGENT_REASON_NONE = 0,
    AGENT_REASON_LOW,
    AGENT_REASON_MEDIUM,
    AGENT_REASON_HIGH,
    AGENT_REASON_COUNT,
} agent_reasoning_t;

typedef enum {
    AGENT_MOOD_NORMAL = 0,
    AGENT_MOOD_WHISTLING,  /* Bored idle -> whistling with floating musical notes */
    AGENT_MOOD_SLEEPY,     /* Long idle -> nodding off with floating Zzz */
    AGENT_MOOD_CONFUSED,   /* Couldn't understand or error -> flustered & sweating */
} agent_mood_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    bool sim_mode; /* true on host simulator for interactive mock pipeline */
} app_game_config_t;

typedef struct {
    uint32_t tick;
    bool paused;

    agent_screen_t screen;
    agent_status_t status;

    /* Persisted user configuration (never stores raw API key in UI snapshot!) */
    char model[AGENT_MODEL_MAX_LEN];
    agent_reasoning_t reasoning;
    bool cam_enabled;
    bool tts_enabled;
    bool web_search_enabled;
    uint8_t volume;        /* 0 .. 100 speaker output volume */
    agent_lang_t language; /* AGENT_LANG_KO (한국어) / AGENT_LANG_EN (English) */
    bool has_api_key;
    bool wifi_connected;
    bool portal_active;

    /* Setup portal & saved Wi-Fi display metadata (SSIDs only, never passwords!) */
    char setup_url[AGENT_URL_MAX_LEN];
    char setup_pin[AGENT_PIN_LEN];
    char wifi_ssid[40];
    char wifi_ip[20];
    char wifi1_ssid[40];
    char wifi2_ssid[40];

    /* Live voice/turn telemetry */
    float mic_level;       /* 0.0 .. 1.0 live voice amplitude during LISTENING / SPEAKING */
    float gaze_x;          /* -1.0 .. +1.0 smooth horizontal pupil gaze from IMU tilt */
    float gaze_y;          /* -1.0 .. +1.0 smooth vertical pupil gaze from IMU tilt */
    float blink;           /* 0.0 (open) .. 1.0 (closed) natural occasional eye blink */
    agent_mood_t mood;     /* Expressive idle/reaction mood (whistling, sleepy, confused) */
    uint32_t idle_ticks;   /* Consecutive idle ticks without user interaction */
    uint16_t record_ticks; /* elapsed ticks during LISTENING (30 ticks = 1 sec) */
    bool tap_to_talk_active;
    uint16_t turn_count;
    bool attached_photo;   /* true if current/last turn included a camera snapshot */
    bool used_web_search;  /* true if the assistant used OpenAI web_search for the reply */

    /* Conversation text & scroll state */
    char user_text[AGENT_USER_TEXT_MAX];
    char reply_text[AGENT_REPLY_TEXT_MAX];
    char error_text[AGENT_ERROR_TEXT_MAX];
    int32_t scroll_y;
    int32_t max_scroll_y;
    int32_t menu_scroll_y;
    int32_t menu_max_scroll_y;

    /* Edge-triggered command serials consumed by platform runtime (audio/net/cam/portal) */
    uint32_t cmd_start_record_serial;
    uint32_t cmd_stop_record_serial;
    uint32_t cmd_cancel_serial;
    uint32_t cmd_new_chat_serial;
    uint32_t cmd_portal_open_serial;
    uint32_t cmd_portal_close_serial;
    uint32_t cmd_config_changed_serial;
    uint32_t cmd_wifi_select_serial;
    int8_t wifi_select_idx;
    char wifi_select_ssid[40];

    /* Haptic feedback cue */
    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint32_t haptic_serial;
} app_game_snapshot_t;

const char *agent_model_preset(int index);
const char *agent_reasoning_name(agent_reasoning_t r);
const char *agent_status_label_kr(agent_status_t st);
const char *agent_status_label(agent_status_t st, agent_lang_t lang);
const agent_menu_item_t *agent_menu_items(int *out_count);

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);
void app_game_destroy(app_game_handle_t *handle);

void app_game_reset(app_game_handle_t handle);
void app_game_set_paused(app_game_handle_t handle, bool paused);

/* User inputs */
void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);
void app_game_set_imu(app_game_handle_t handle, float ax, float ay);
void app_game_talk_button(app_game_handle_t handle, bool pressed);
void app_game_set_content_height(app_game_handle_t handle, int32_t max_scroll_y);

/* Direct state/config actions */
void app_game_open_menu(app_game_handle_t handle);
void app_game_close_menu(app_game_handle_t handle);
void app_game_open_wifi(app_game_handle_t handle);
void app_game_close_wifi(app_game_handle_t handle);
void app_game_open_setup(app_game_handle_t handle);
void app_game_close_setup(app_game_handle_t handle);
void app_game_open_quick(app_game_handle_t handle);
void app_game_close_quick(app_game_handle_t handle);
void app_game_set_model(app_game_handle_t handle, const char *model_name);
void app_game_set_reasoning(app_game_handle_t handle, agent_reasoning_t reasoning);
void app_game_set_volume(app_game_handle_t handle, uint8_t volume_0_100);
void app_game_set_language(app_game_handle_t handle, agent_lang_t lang);
void app_game_toggle_web_search(app_game_handle_t handle);
void app_game_select_wifi_profile(app_game_handle_t handle, int index);
void app_game_select_wifi_ssid(app_game_handle_t handle, const char *ssid);
void app_game_toggle_cam(app_game_handle_t handle);
void app_game_toggle_tts(app_game_handle_t handle);
void app_game_new_chat(app_game_handle_t handle);

/* Platform adapter -> core model notifications (Phase 2..4 native hooks) */
void app_game_on_network_state(app_game_handle_t handle, bool wifi_connected,
                               const char *ssid, const char *ip_str,
                               const char *setup_url, const char *pin);
void app_game_on_wifi_profiles(app_game_handle_t handle, const char *wifi1_ssid,
                               const char *wifi2_ssid);
void app_game_on_config_loaded(app_game_handle_t handle, bool has_api_key,
                               const char *model, agent_reasoning_t reasoning,
                               bool cam_enabled, bool tts_enabled,
                               bool web_search_enabled, uint8_t volume,
                               agent_lang_t language);
void app_game_on_mic_level(app_game_handle_t handle, float level_01);
void app_game_on_transcribed(app_game_handle_t handle, const char *user_utf8, bool with_photo);
void app_game_on_reply_received(app_game_handle_t handle, const char *reply_utf8,
                                bool will_speak, bool used_web_search);
void app_game_on_speaking_done(app_game_handle_t handle);
void app_game_on_error(app_game_handle_t handle, const char *error_utf8);

void app_game_update(app_game_handle_t handle);
app_game_snapshot_t app_game_read(app_game_handle_t handle);
void app_game_read_into(app_game_handle_t handle, app_game_snapshot_t *out);

#ifdef __cplusplus
}
#endif
