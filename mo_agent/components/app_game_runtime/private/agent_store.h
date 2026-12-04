// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "../../app_game/include/app_game.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AGENT_PROVIDER_MAX    16
#define AGENT_API_KEY_MAX    256
#define AGENT_VOICE_MAX       16
#define AGENT_PROMPT_MAX     512
#define AGENT_WIFI_SSID_MAX   40
#define AGENT_WIFI_PASS_MAX   72

typedef struct {
    char provider[AGENT_PROVIDER_MAX];
    char api_key[AGENT_API_KEY_MAX];
    char model[AGENT_MODEL_MAX_LEN];
    agent_reasoning_t reasoning;
    bool cam_enabled;
    bool tts_enabled;
    bool web_search_enabled;
    uint8_t volume; /* 0 .. 100 speaker output volume */
    agent_lang_t language; /* AGENT_LANG_KO / AGENT_LANG_EN */
    char tts_voice[AGENT_VOICE_MAX];
    char system_prompt[AGENT_PROMPT_MAX];
    /* Optional app-owned Wi-Fi profiles (1: primary/home, 2: backup/hotspot).
     * If wifi_ssid is empty, agent_net falls back to Vibe Mode sysmeta/shared Wi-Fi. */
    char wifi_ssid[AGENT_WIFI_SSID_MAX];
    char wifi_pass[AGENT_WIFI_PASS_MAX];
    char wifi2_ssid[AGENT_WIFI_SSID_MAX];
    char wifi2_pass[AGENT_WIFI_PASS_MAX];
} agent_persisted_cfg_t;

bool agent_store_init(void);
void agent_store_get(agent_persisted_cfg_t *out);
bool agent_store_save(const agent_persisted_cfg_t *cfg);
bool agent_store_save_quick_prefs(const char *model, agent_reasoning_t reasoning,
                                  bool cam_enabled, bool tts_enabled,
                                  bool web_search_enabled, uint8_t volume,
                                  agent_lang_t language);
/* Atomically seeds Wi-Fi 1 from sysmeta/shared if Wi-Fi 1 is empty and differs from Wi-Fi 2. */
bool agent_store_seed_primary_wifi_if_empty(const char *ssid, const char *pass);
bool agent_store_has_key(void);
void agent_store_key_hint(char *out, size_t cap);

#ifdef __cplusplus
}
#endif
