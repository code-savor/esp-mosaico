// SPDX-License-Identifier: Apache-2.0
#include "private/agent_store.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TAG "mo_store"
#define STORE_NVS_NS "agent_cfg"

static const char *DEFAULT_SYSTEM_PROMPT =
    "당신은 ESP-Mosaico 기기에서 동작하는 친절한 AI 어시스턴트 Mo Agent입니다. "
    "작은 화면과 음성 출력에 맞게 핵심 위주로 간결하고 자연스러운 한국어로 답하세요.";

static SemaphoreHandle_t s_lock = NULL;
static agent_persisted_cfg_t s_cfg;
static agent_persisted_cfg_t s_save_tmp; /* Guarded by s_lock; avoids 1 KB stack copy */
static bool s_ready = false;

static void copy_z(char *dst, size_t cap, const char *src)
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

static void set_defaults(agent_persisted_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    copy_z(c->provider, sizeof(c->provider), "openai");
    copy_z(c->model, sizeof(c->model), "gpt-6-luna");
    c->reasoning = AGENT_REASON_LOW;
    c->cam_enabled = false;
    c->tts_enabled = true;
    c->web_search_enabled = true;
    c->volume = 82U;
    c->language = AGENT_LANG_KO;
    copy_z(c->tts_voice, sizeof(c->tts_voice), "coral");
    copy_z(c->system_prompt, sizeof(c->system_prompt), DEFAULT_SYSTEM_PROMPT);
}

static void read_nvs_str(nvs_handle_t h, const char *key, char *dst, size_t cap)
{
    size_t len = cap;
    if (nvs_get_str(h, key, dst, &len) != ESP_OK) {
        return;
    }
    dst[cap - 1U] = '\0';
}

bool agent_store_init(void)
{
    if (s_ready) return true;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return false;
    }

    /* Initialize default 'nvs' partition (NEVER touch 'sysmeta' here!) */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Formatting default nvs partition (%s)", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return false;
    }

    set_defaults(&s_cfg);

    nvs_handle_t h = 0;
    err = nvs_open(STORE_NVS_NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        read_nvs_str(h, "provider", s_cfg.provider, sizeof(s_cfg.provider));
        read_nvs_str(h, "api_key", s_cfg.api_key, sizeof(s_cfg.api_key));
        read_nvs_str(h, "model", s_cfg.model, sizeof(s_cfg.model));
        read_nvs_str(h, "voice", s_cfg.tts_voice, sizeof(s_cfg.tts_voice));
        read_nvs_str(h, "prompt", s_cfg.system_prompt, sizeof(s_cfg.system_prompt));
        read_nvs_str(h, "wifi_ssid", s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid));
        read_nvs_str(h, "wifi_pass", s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass));
        read_nvs_str(h, "wifi2_ssid", s_cfg.wifi2_ssid, sizeof(s_cfg.wifi2_ssid));
        read_nvs_str(h, "wifi2_pass", s_cfg.wifi2_pass, sizeof(s_cfg.wifi2_pass));

        uint8_t u8 = 0;
        if (nvs_get_u8(h, "reasoning", &u8) == ESP_OK && u8 < AGENT_REASON_COUNT) {
            s_cfg.reasoning = (agent_reasoning_t)u8;
        }
        if (nvs_get_u8(h, "cam", &u8) == ESP_OK) {
            s_cfg.cam_enabled = (u8 != 0U);
        }
        if (nvs_get_u8(h, "tts", &u8) == ESP_OK) {
            s_cfg.tts_enabled = (u8 != 0U);
        }
        if (nvs_get_u8(h, "web_search", &u8) == ESP_OK) {
            s_cfg.web_search_enabled = (u8 != 0U);
        }
        if (nvs_get_u8(h, "vol", &u8) == ESP_OK) {
            s_cfg.volume = (u8 > 100U) ? 100U : u8;
        }
        if (nvs_get_u8(h, "lang", &u8) == ESP_OK && u8 < AGENT_LANG_COUNT) {
            s_cfg.language = (agent_lang_t)u8;
        }
        nvs_close(h);
        ESP_LOGI(TAG, "Loaded agent_cfg (provider=%s model=%s reasoning=%s has_key=%s)",
                 s_cfg.provider, s_cfg.model, agent_reasoning_name(s_cfg.reasoning),
                 s_cfg.api_key[0] ? "yes" : "no");
    } else {
        ESP_LOGI(TAG, "No saved agent_cfg yet; using defaults (model=%s)", s_cfg.model);
    }

    s_ready = true;
    return true;
}

void agent_store_get(agent_persisted_cfg_t *out)
{
    if (!out) return;
    if (!s_ready) {
        set_defaults(out);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_cfg;
    xSemaphoreGive(s_lock);
}

bool agent_store_save(const agent_persisted_cfg_t *cfg)
{
    if (!cfg || !s_ready) return false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(STORE_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        ESP_LOGE(TAG, "nvs_open RW failed: %s", esp_err_to_name(err));
        return false;
    }

    s_save_tmp = *cfg;
    if (!s_save_tmp.provider[0]) copy_z(s_save_tmp.provider, sizeof(s_save_tmp.provider), "openai");
    if (!s_save_tmp.model[0]) copy_z(s_save_tmp.model, sizeof(s_save_tmp.model), "gpt-6-luna");
    if (s_save_tmp.reasoning >= AGENT_REASON_COUNT) s_save_tmp.reasoning = AGENT_REASON_LOW;
    if (!s_save_tmp.tts_voice[0]) copy_z(s_save_tmp.tts_voice, sizeof(s_save_tmp.tts_voice), "coral");
    if (!s_save_tmp.system_prompt[0]) copy_z(s_save_tmp.system_prompt, sizeof(s_save_tmp.system_prompt), DEFAULT_SYSTEM_PROMPT);

    if (s_save_tmp.volume > 100U) s_save_tmp.volume = 100U;
    if (s_save_tmp.language >= AGENT_LANG_COUNT) s_save_tmp.language = AGENT_LANG_KO;
    bool ok = (nvs_set_str(h, "provider", s_save_tmp.provider) == ESP_OK) &&
              (nvs_set_str(h, "api_key", s_save_tmp.api_key) == ESP_OK) &&
              (nvs_set_str(h, "model", s_save_tmp.model) == ESP_OK) &&
              (nvs_set_str(h, "voice", s_save_tmp.tts_voice) == ESP_OK) &&
              (nvs_set_str(h, "prompt", s_save_tmp.system_prompt) == ESP_OK) &&
              (nvs_set_str(h, "wifi_ssid", s_save_tmp.wifi_ssid) == ESP_OK) &&
              (nvs_set_str(h, "wifi_pass", s_save_tmp.wifi_pass) == ESP_OK) &&
              (nvs_set_str(h, "wifi2_ssid", s_save_tmp.wifi2_ssid) == ESP_OK) &&
              (nvs_set_str(h, "wifi2_pass", s_save_tmp.wifi2_pass) == ESP_OK) &&
              (nvs_set_u8(h, "reasoning", (uint8_t)s_save_tmp.reasoning) == ESP_OK) &&
              (nvs_set_u8(h, "cam", s_save_tmp.cam_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "tts", s_save_tmp.tts_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "web_search", s_save_tmp.web_search_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "vol", s_save_tmp.volume) == ESP_OK) &&
              (nvs_set_u8(h, "lang", (uint8_t)s_save_tmp.language) == ESP_OK) &&
              (nvs_commit(h) == ESP_OK);
    nvs_close(h);

    if (ok) {
        s_cfg = s_save_tmp;
        ESP_LOGI(TAG, "Saved agent_cfg (model=%s reasoning=%s cam=%d tts=%d has_key=%s)",
                 s_cfg.model, agent_reasoning_name(s_cfg.reasoning),
                 (int)s_cfg.cam_enabled, (int)s_cfg.tts_enabled,
                 s_cfg.api_key[0] ? "yes" : "no");
    } else {
        ESP_LOGE(TAG, "Failed writing agent_cfg to NVS");
    }
    mbedtls_platform_zeroize(&s_save_tmp, sizeof(s_save_tmp));
    xSemaphoreGive(s_lock);
    return ok;
}

bool agent_store_save_quick_prefs(const char *model, agent_reasoning_t reasoning,
                                  bool cam_enabled, bool tts_enabled,
                                  bool web_search_enabled, uint8_t volume,
                                  agent_lang_t language)
{
    if (!s_ready) return false;

    /* Single atomic critical section: never overwrites api_key/wifi_pass concurrently! */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(STORE_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        ESP_LOGE(TAG, "nvs_open RW failed (quick_prefs): %s", esp_err_to_name(err));
        return false;
    }

    char next_model[AGENT_MODEL_MAX_LEN];
    copy_z(next_model, sizeof(next_model), (model && model[0]) ? model : s_cfg.model);
    agent_reasoning_t next_r = (reasoning < AGENT_REASON_COUNT) ? reasoning : s_cfg.reasoning;
    uint8_t next_vol = (volume > 100U) ? 100U : volume;
    agent_lang_t next_lang = (language < AGENT_LANG_COUNT) ? language : s_cfg.language;

    bool ok = (nvs_set_str(h, "model", next_model) == ESP_OK) &&
              (nvs_set_u8(h, "reasoning", (uint8_t)next_r) == ESP_OK) &&
              (nvs_set_u8(h, "cam", cam_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "tts", tts_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "web_search", web_search_enabled ? 1U : 0U) == ESP_OK) &&
              (nvs_set_u8(h, "vol", next_vol) == ESP_OK) &&
              (nvs_set_u8(h, "lang", (uint8_t)next_lang) == ESP_OK) &&
              (nvs_commit(h) == ESP_OK);
    nvs_close(h);

    if (ok) {
        copy_z(s_cfg.model, sizeof(s_cfg.model), next_model);
        s_cfg.reasoning = next_r;
        s_cfg.cam_enabled = cam_enabled;
        s_cfg.tts_enabled = tts_enabled;
        s_cfg.web_search_enabled = web_search_enabled;
        s_cfg.volume = next_vol;
        s_cfg.language = next_lang;
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool agent_store_seed_primary_wifi_if_empty(const char *ssid, const char *pass)
{
    if (!s_ready || !ssid || !ssid[0]) return false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cfg.wifi_ssid[0] != '\0' || strcmp(ssid, s_cfg.wifi2_ssid) == 0) {
        xSemaphoreGive(s_lock);
        return false;
    }

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(STORE_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        return false;
    }
    const char *p = pass ? pass : "";
    bool ok = (nvs_set_str(h, "wifi_ssid", ssid) == ESP_OK) &&
              (nvs_set_str(h, "wifi_pass", p) == ESP_OK) &&
              (nvs_commit(h) == ESP_OK);
    nvs_close(h);

    if (ok) {
        copy_z(s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid), ssid);
        copy_z(s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass), p);
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool agent_store_has_key(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has = (s_cfg.api_key[0] != '\0');
    xSemaphoreGive(s_lock);
    return has;
}

void agent_store_key_hint(char *out, size_t cap)
{
    if (!out || cap == 0U) return;
    out[0] = '\0';
    if (!s_ready) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t len = strlen(s_cfg.api_key);
    if (len >= 12U) {
        snprintf(out, cap, "%.7s...%.4s", s_cfg.api_key, s_cfg.api_key + len - 4U);
    } else if (len > 0U) {
        snprintf(out, cap, "****(%u)", (unsigned)len);
    }
    xSemaphoreGive(s_lock);
}
