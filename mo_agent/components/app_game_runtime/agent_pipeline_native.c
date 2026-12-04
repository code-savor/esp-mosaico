// SPDX-License-Identifier: Apache-2.0
#include "private/agent_pipeline.h"
#include "private/agent_audio.h"
#include "private/agent_cam.h"
#include "private/agent_net.h"
#include "private/agent_openai.h"
#include "private/agent_store.h"
#include "private/agent_view.h"

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "mbedtls/platform_util.h"

#define TAG "mo_pipe"
#define EV_QUEUE_CAP 6

typedef enum {
    PIPE_EV_NONE = 0,
    PIPE_EV_TRANSCRIBED,
    PIPE_EV_REPLY,
    PIPE_EV_SPEAKING_DONE,
    PIPE_EV_ERROR,
} pipe_ev_type_t;

typedef struct {
    pipe_ev_type_t type;
    uint32_t gen;
    bool flag;
    bool flag2;
    char *text; /* heap-allocated UTF-8 owned by queue entry */
} pipe_ev_t;

static SemaphoreHandle_t s_lock = NULL;
static TaskHandle_t volatile s_task = NULL;
static volatile bool s_running = false;
static volatile bool s_start_req = false;
static volatile bool s_stop_rec_req = false;
static volatile bool s_cancel_req = false;
static volatile bool s_new_chat_req = false;
static volatile bool s_level_active = false;
static volatile float s_live_level = 0.0f;
static uint32_t s_turn_gen = 0;

static pipe_ev_t s_ev_ring[EV_QUEUE_CAP];
static int s_ev_head = 0;
static int s_ev_tail = 0;

static char s_prev_resp_id[AGENT_RESP_ID_MAX];
static uint16_t s_pending_thumb[AGENT_CAM_THUMB_W * AGENT_CAM_THUMB_H];
static bool s_thumb_ready_to_push = false;
static bool s_thumb_clear_pending = false;

static char *dup_str_psram(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s) + 1U;
    char *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void flush_ev_ring_locked(void)
{
    while (s_ev_head != s_ev_tail) {
        free(s_ev_ring[s_ev_head].text);
        s_ev_ring[s_ev_head].text = NULL;
        s_ev_head = (s_ev_head + 1) % EV_QUEUE_CAP;
    }
}

static void post_event_gen(uint32_t turn_gen, pipe_ev_type_t type,
                           const char *text, bool flag, bool flag2)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (turn_gen != s_turn_gen) {
        xSemaphoreGive(s_lock);
        return; /* Stale event from a cancelled/reset turn */
    }
    int next_tail = (s_ev_tail + 1) % EV_QUEUE_CAP;
    if (next_tail == s_ev_head) {
        /* Drop oldest event to avoid blocking worker */
        free(s_ev_ring[s_ev_head].text);
        s_ev_ring[s_ev_head].text = NULL;
        s_ev_head = (s_ev_head + 1) % EV_QUEUE_CAP;
    }
    s_ev_ring[s_ev_tail].type = type;
    s_ev_ring[s_ev_tail].gen = turn_gen;
    s_ev_ring[s_ev_tail].flag = flag;
    s_ev_ring[s_ev_tail].flag2 = flag2;
    s_ev_ring[s_ev_tail].text = text ? dup_str_psram(text) : NULL;
    s_ev_tail = next_tail;
    xSemaphoreGive(s_lock);
}

static void on_tts_level(float lvl, void *ctx)
{
    (void)ctx;
    s_live_level = lvl;
}

static void run_voice_turn(uint32_t turn_gen)
{
    /* Do NOT clear s_stop_rec_req / s_cancel_req here: they are cleared atomically in
     * agent_pipeline_start_record() so fast stop/cancel before worker wakeup is never lost! */
    if (s_cancel_req) {
        return;
    }
    s_live_level = 0.0f;
    s_level_active = true;

    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_thumb_ready_to_push = false;
        s_thumb_clear_pending = true;
        xSemaphoreGive(s_lock);
    }

    if (!agent_audio_record_start()) {
        s_level_active = false;
        post_event_gen(turn_gen, PIPE_EV_ERROR, "마이크를 시작할 수 없습니다. ES8311 연결을 확인하세요.", false, false);
        return;
    }

    while (s_running && !s_stop_rec_req && !s_cancel_req) {
        float lvl = 0.0f;
        if (!agent_audio_record_step(&lvl)) {
            break; /* Reached max 16s buffer or read error */
        }
        s_live_level = lvl;
    }

    const uint8_t *wav_ptr = NULL;
    size_t wav_len = agent_audio_record_stop(&wav_ptr);
    s_live_level = 0.0f;
    s_level_active = false;

    if (!s_running || s_cancel_req) {
        return;
    }
    if (!wav_ptr || wav_len <= 44U) {
        post_event_gen(turn_gen, PIPE_EV_ERROR, "녹음이 너무 짧습니다. 조금 더 길게 말씀해 주세요.", false, false);
        return;
    }

    agent_net_status_t net;
    agent_net_get_status(&net);
    if (!net.sta_connected) {
        ESP_LOGI(TAG, "Wi-Fi offline for voice turn; retrying primary & failing over to backup Wi-Fi...");
        if (!agent_net_ensure_connected(15000U, &s_cancel_req)) {
            if (!s_cancel_req) {
                post_event_gen(turn_gen, PIPE_EV_ERROR, "Wi-Fi 연결 실패 (기본·보조 Wi-Fi를 확인해 주세요)", false, false);
            }
            return;
        }
    }

    agent_persisted_cfg_t cfg;
    agent_store_get(&cfg);
    if (!cfg.api_key[0]) {
        mbedtls_platform_zeroize(&cfg, sizeof(cfg));
        post_event_gen(turn_gen, PIPE_EV_ERROR, "OpenAI API 토큰이 등록되어 있지 않습니다.", false, false);
        return;
    }

    char *user_text = heap_caps_malloc(AGENT_USER_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *reply_text = heap_caps_malloc(AGENT_REPLY_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char err_msg[AGENT_ERROR_TEXT_MAX] = {0};
    if (!user_text || !reply_text) {
        free(user_text);
        free(reply_text);
        mbedtls_platform_zeroize(&cfg, sizeof(cfg));
        post_event_gen(turn_gen, PIPE_EV_ERROR, "텍스트 버퍼 메모리 부족", false, false);
        return;
    }
    user_text[0] = '\0';
    reply_text[0] = '\0';

    uint8_t *jpeg_data = NULL;
    size_t jpeg_len = 0;
    bool with_photo = false;
    if (cfg.cam_enabled && !s_cancel_req) {
        uint16_t *tmp_thumb = heap_caps_malloc(sizeof(s_pending_thumb),
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        bool has_thumb = false;
        char cam_err[AGENT_ERROR_TEXT_MAX] = {0};
        bool is_en = (cfg.language == AGENT_LANG_EN);
        if (agent_cam_capture_jpeg(&jpeg_data, &jpeg_len, tmp_thumb, &has_thumb,
                                   cam_err, sizeof(cam_err), is_en) &&
            jpeg_data && jpeg_len > 0U) {
            with_photo = true;
            if (has_thumb && tmp_thumb && s_lock) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                if (turn_gen == s_turn_gen) {
                    memcpy(s_pending_thumb, tmp_thumb, sizeof(s_pending_thumb));
                    s_thumb_ready_to_push = true;
                    s_thumb_clear_pending = false;
                }
                xSemaphoreGive(s_lock);
            }
            ESP_LOGI(TAG, "Vision snapshot ready (%u bytes JPEG, thumb=%d)",
                     (unsigned)jpeg_len, (int)has_thumb);
        } else {
            ESP_LOGW(TAG, "CAM ON but capture failed: %s", cam_err[0] ? cam_err : "unknown");
            if (tmp_thumb) free(tmp_thumb);
            if (!s_cancel_req) {
                post_event_gen(turn_gen, PIPE_EV_ERROR,
                               cam_err[0] ? cam_err
                                          : (is_en ? "Camera capture failed. Check left camera module."
                                                   : "카메라 촬영 실패: 왼쪽 카메라 모듈 연결을 확인해 주세요."),
                               false, false);
            }
            goto cleanup;
        }
        if (tmp_thumb) free(tmp_thumb);
    } else if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_thumb_ready_to_push = false;
        s_thumb_clear_pending = true;
        xSemaphoreGive(s_lock);
    }

    /* 1) Speech-to-Text (with automatic Wi-Fi failover retry on L3 transport failure) */
    bool ok = agent_openai_stt(&cfg, wav_ptr, wav_len,
                               user_text, AGENT_USER_TEXT_MAX,
                               err_msg, sizeof(err_msg), &s_cancel_req);
    if (!ok && !s_cancel_req && strstr(err_msg, "네트워크") != NULL) {
        ESP_LOGW(TAG, "STT transport failed; triggering Wi-Fi failover and retrying once...");
        agent_net_report_comm_failure();
        if (agent_net_ensure_connected(14000U, &s_cancel_req)) {
            err_msg[0] = '\0';
            ok = agent_openai_stt(&cfg, wav_ptr, wav_len,
                                  user_text, AGENT_USER_TEXT_MAX,
                                  err_msg, sizeof(err_msg), &s_cancel_req);
        }
    }
    if (!ok) {
        if (!s_cancel_req) {
            post_event_gen(turn_gen, PIPE_EV_ERROR, err_msg[0] ? err_msg : "음성 인식에 실패했습니다.", false, false);
        }
        goto cleanup;
    }
    if (s_cancel_req) goto cleanup;

    ESP_LOGI(TAG, "User STT (%u bytes, photo=%d): %.80s",
             (unsigned)strlen(user_text), (int)with_photo, user_text);
    post_event_gen(turn_gen, PIPE_EV_TRANSCRIBED, user_text, with_photo, false);

    /* 2) OpenAI Responses API (+ optional Vision JPEG + optional Web Search, with failover retry) */
    err_msg[0] = '\0';
    bool used_web_search = false;
    ok = agent_openai_respond(&cfg, user_text, jpeg_data, jpeg_len,
                              s_prev_resp_id, sizeof(s_prev_resp_id),
                              reply_text, AGENT_REPLY_TEXT_MAX, &used_web_search,
                              err_msg, sizeof(err_msg), &s_cancel_req);
    if (!ok && !s_cancel_req && strstr(err_msg, "네트워크") != NULL) {
        ESP_LOGW(TAG, "Responses transport failed; triggering Wi-Fi failover and retrying once...");
        agent_net_report_comm_failure();
        if (agent_net_ensure_connected(14000U, &s_cancel_req)) {
            err_msg[0] = '\0';
            used_web_search = false;
            ok = agent_openai_respond(&cfg, user_text, jpeg_data, jpeg_len,
                                      s_prev_resp_id, sizeof(s_prev_resp_id),
                                      reply_text, AGENT_REPLY_TEXT_MAX, &used_web_search,
                                      err_msg, sizeof(err_msg), &s_cancel_req);
        }
    }
    agent_cam_free_jpeg(jpeg_data);
    jpeg_data = NULL;
    jpeg_len = 0;
    if (!ok) {
        if (!s_cancel_req) {
            post_event_gen(turn_gen, PIPE_EV_ERROR, err_msg[0] ? err_msg : "모델 응답 생성에 실패했습니다.", false, false);
        }
        goto cleanup;
    }
    if (s_cancel_req) goto cleanup;

    ESP_LOGI(TAG, "AI Reply (%u bytes, tts=%d, web=%d)",
             (unsigned)strlen(reply_text), (int)cfg.tts_enabled, (int)used_web_search);
    post_event_gen(turn_gen, PIPE_EV_REPLY, reply_text, cfg.tts_enabled, used_web_search);

    /* 3) Streaming TTS to ES8311 speaker (24 kHz PCM) */
    if (cfg.tts_enabled && !s_cancel_req) {
        s_live_level = 0.0f;
        s_level_active = true;
        err_msg[0] = '\0';
        bool tts_ok = agent_openai_tts_stream(&cfg, reply_text,
                                              on_tts_level, NULL,
                                              err_msg, sizeof(err_msg), &s_cancel_req);
        s_live_level = 0.0f;
        s_level_active = false;
        if (!tts_ok && !s_cancel_req) {
            ESP_LOGW(TAG, "TTS playback skipped/failed: %s", err_msg);
        }
        post_event_gen(turn_gen, PIPE_EV_SPEAKING_DONE, NULL, false, false);
    }

cleanup:
    agent_cam_free_jpeg(jpeg_data);
    free(user_text);
    free(reply_text);
    mbedtls_platform_zeroize(&cfg, sizeof(cfg));
}

static void pipeline_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Voice pipeline worker started on core %d", (int)xPortGetCoreID());
    (void)agent_cam_probe_i2c();

    while (s_running) {
        if (s_new_chat_req) {
            s_new_chat_req = false;
            s_prev_resp_id[0] = '\0';
            ESP_LOGI(TAG, "Conversation history reset (previous_response_id cleared)");
        }
        bool do_start = false;
        uint32_t turn_gen = 0;
        if (s_lock) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (s_start_req) {
                s_start_req = false;
                do_start = true;
                turn_gen = s_turn_gen;
            }
            xSemaphoreGive(s_lock);
        }
        if (do_start) {
            run_voice_turn(turn_gen);
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }

    ESP_LOGI(TAG, "Voice pipeline worker exiting");
    s_task = NULL;
    vTaskDelete(NULL);
}

bool agent_pipeline_init(void)
{
    if (s_task) return true;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return false;
    }

    agent_audio_init();

    s_prev_resp_id[0] = '\0';
    s_running = true;
    s_start_req = false;
    s_stop_rec_req = false;
    s_cancel_req = false;
    s_new_chat_req = false;
    s_level_active = false;
    s_live_level = 0.0f;

    TaskHandle_t created = NULL;
    BaseType_t ok = xTaskCreatePinnedToCore(
        pipeline_task,
        "mo_pipeline",
        12288,
        NULL,
        4,
        &created,
        1);
    if (ok != pdPASS) {
        s_running = false;
        ESP_LOGE(TAG, "Failed to spawn mo_pipeline task");
        return false;
    }
    s_task = created;
    return true;
}

void agent_pipeline_shutdown(void)
{
    s_cancel_req = true;
    s_running = false;
    for (int i = 0; i < 60 && s_task != NULL; ++i) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        flush_ev_ring_locked();
        xSemaphoreGive(s_lock);
    }
    agent_audio_shutdown();
}

void agent_pipeline_start_record(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        ++s_turn_gen;
        flush_ev_ring_locked();
        s_cancel_req = false;
        s_stop_rec_req = false;
        s_start_req = true;
        xSemaphoreGive(s_lock);
    }
}

void agent_pipeline_stop_record(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_stop_rec_req = true;
        xSemaphoreGive(s_lock);
    } else {
        s_stop_rec_req = true;
    }
}

void agent_pipeline_cancel(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        ++s_turn_gen;
        flush_ev_ring_locked();
        s_start_req = false;
        s_cancel_req = true;
        s_stop_rec_req = true;
        xSemaphoreGive(s_lock);
    } else {
        s_cancel_req = true;
        s_stop_rec_req = true;
    }
}

void agent_pipeline_new_chat(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        ++s_turn_gen;
        flush_ev_ring_locked();
        s_start_req = false;
        s_cancel_req = true;
        s_stop_rec_req = true;
        s_new_chat_req = true;
        s_thumb_ready_to_push = false;
        s_thumb_clear_pending = true;
        xSemaphoreGive(s_lock);
    } else {
        s_cancel_req = true;
        s_new_chat_req = true;
    }
}

void agent_pipeline_poll(app_game_handle_t game)
{
    if (!game) return;
    if (s_level_active) {
        app_game_on_mic_level(game, s_live_level);
    }
    if (!s_lock) return;

    /* Push newly captured camera thumbnail to OLED view on the UI thread */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_thumb_ready_to_push) {
        s_thumb_ready_to_push = false;
        agent_view_set_photo_thumb(s_pending_thumb, AGENT_CAM_THUMB_W, AGENT_CAM_THUMB_H);
    } else if (s_thumb_clear_pending) {
        s_thumb_clear_pending = false;
        agent_view_clear_photo_thumb();
    }
    xSemaphoreGive(s_lock);

    while (true) {
        pipe_ev_t ev = {0};
        uint32_t cur_gen = 0;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        cur_gen = s_turn_gen;
        if (s_ev_head != s_ev_tail) {
            ev = s_ev_ring[s_ev_head];
            s_ev_ring[s_ev_head].text = NULL;
            s_ev_head = (s_ev_head + 1) % EV_QUEUE_CAP;
        }
        xSemaphoreGive(s_lock);

        if (ev.type == PIPE_EV_NONE) break;
        if (ev.gen != cur_gen) {
            free(ev.text);
            continue;
        }

        switch (ev.type) {
        case PIPE_EV_TRANSCRIBED:
            app_game_on_transcribed(game, ev.text ? ev.text : "", ev.flag);
            break;
        case PIPE_EV_REPLY:
            app_game_on_reply_received(game, ev.text ? ev.text : "", ev.flag, ev.flag2);
            break;
        case PIPE_EV_SPEAKING_DONE:
            app_game_on_speaking_done(game);
            break;
        case PIPE_EV_ERROR:
            app_game_on_error(game, ev.text ? ev.text : "요청 처리 실패");
            break;
        default:
            break;
        }
        free(ev.text);
    }
}
