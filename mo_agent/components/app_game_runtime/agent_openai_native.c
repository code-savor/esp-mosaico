// SPDX-License-Identifier: Apache-2.0
#include "private/agent_openai.h"
#include "private/agent_audio.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"

#define TAG "mo_openai"

#define OPENAI_STT_URL       "https://api.openai.com/v1/audio/transcriptions"
#define OPENAI_RESPONSES_URL "https://api.openai.com/v1/responses"
#define OPENAI_TTS_URL       "https://api.openai.com/v1/audio/speech"

#define STT_RESP_BUF_CAP     8192U
#define LLM_RESP_BUF_CAP     196608U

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

static void buf_append_raw(char *dst, size_t cap, size_t *pos, const char *raw)
{
    if (!dst || !pos || !raw) return;
    size_t n = strlen(raw);
    if (*pos + n >= cap) {
        n = (cap > *pos + 1U) ? (cap - *pos - 1U) : 0U;
    }
    if (n > 0U) {
        memcpy(dst + *pos, raw, n);
        *pos += n;
    }
    dst[*pos] = '\0';
}

static void buf_append_json_str(char *dst, size_t cap, size_t *pos, const char *src)
{
    if (!dst || !pos || !src) return;
    while (*src && *pos + 6U < cap) {
        unsigned char c = (unsigned char)*src++;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)c;
        } else if (c == '\n') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'n';
        } else if (c == '\r') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'r';
        } else if (c == '\t') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 't';
        } else if (c < 0x20U) {
            /* skip control chars */
        } else {
            dst[(*pos)++] = (char)c;
        }
    }
    dst[*pos] = '\0';
}

static int hex4_parse(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    *out = v;
    return 1;
}

static void append_utf8_cp(char *dst, size_t cap, size_t *pos, uint32_t cp)
{
    if (cp <= 0x7FU) {
        if (*pos + 1U < cap) dst[(*pos)++] = (char)cp;
    } else if (cp <= 0x7FFU) {
        if (*pos + 2U < cap) {
            dst[(*pos)++] = (char)(0xC0U | (cp >> 6));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp <= 0xFFFFU) {
        if (*pos + 3U < cap) {
            dst[(*pos)++] = (char)(0xE0U | (cp >> 12));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp <= 0x10FFFFU) {
        if (*pos + 4U < cap) {
            dst[(*pos)++] = (char)(0xF0U | (cp >> 18));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 12) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    }
    dst[*pos] = '\0';
}

/* Decode JSON string starting right AFTER the opening '"'. Returns pointer past closing '"', or NULL. */
static const char *json_decode_str(const char *p, char *dst, size_t cap, size_t *io_pos)
{
    size_t pos = io_pos ? *io_pos : 0U;
    if (dst && cap > 0U && pos < cap) dst[pos] = '\0';

    while (*p) {
        char c = *p++;
        if (c == '"') {
            if (dst && cap > 0U) dst[pos < cap ? pos : cap - 1U] = '\0';
            if (io_pos) *io_pos = pos;
            return p;
        }
        if (c == '\\' && *p) {
            char e = *p++;
            switch (e) {
            case '"':  case '\\': case '/':
                if (dst && pos + 1U < cap) dst[pos++] = e;
                break;
            case 'n':
                if (dst && pos + 1U < cap) dst[pos++] = '\n';
                break;
            case 'r':
                if (dst && pos + 1U < cap) dst[pos++] = '\r';
                break;
            case 't':
                if (dst && pos + 1U < cap) dst[pos++] = '\t';
                break;
            case 'b':
                if (dst && pos + 1U < cap) dst[pos++] = '\b';
                break;
            case 'f':
                if (dst && pos + 1U < cap) dst[pos++] = '\f';
                break;
            case 'u': {
                uint32_t u1 = 0;
                if (p[0] && p[1] && p[2] && p[3] && hex4_parse(p, &u1)) {
                    p += 4;
                    if (u1 >= 0xD800U && u1 <= 0xDBFFU && p[0] == '\\' && p[1] == 'u') {
                        uint32_t u2 = 0;
                        if (p[2] && p[3] && p[4] && p[5] && hex4_parse(p + 2, &u2) &&
                            u2 >= 0xDC00U && u2 <= 0xDFFFU) {
                            p += 6;
                            u1 = 0x10000U + (((u1 - 0xD800U) << 10) | (u2 - 0xDC00U));
                        }
                    }
                    if (dst && cap > 0U) append_utf8_cp(dst, cap, &pos, u1);
                }
                break;
            }
            default:
                if (dst && pos + 1U < cap) dst[pos++] = e;
                break;
            }
        } else {
            if (dst && pos + 1U < cap) dst[pos++] = c;
        }
    }
    if (dst && cap > 0U) dst[pos < cap ? pos : cap - 1U] = '\0';
    if (io_pos) *io_pos = pos;
    return NULL;
}

static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    return p;
}

/* Find the end of a JSON string starting at opening '"'. Returns pointer to closing '"', or NULL. */
static const char *skip_json_string(const char *p)
{
    if (!p || *p != '"') return NULL;
    ++p;
    while (*p) {
        if (*p == '\\' && p[1]) {
            p += 2;
        } else if (*p == '"') {
            return p;
        } else {
            ++p;
        }
    }
    return NULL;
}

/* Scan a bounded JSON slice [start, end) for `"key" : "value"`. */
static const char *json_find_string_in_range(const char *start, const char *end,
                                             const char *key,
                                             char *out, size_t out_cap, bool append)
{
    if (!start || !end || start >= end || !key) return NULL;
    size_t key_len = strlen(key);
    const char *p = start;

    while (p < end && *p) {
        if (*p != '"') {
            ++p;
            continue;
        }
        const char *kstart = p + 1;
        const char *kend = skip_json_string(p);
        if (!kend || kend >= end) return NULL;

        const char *after = skip_ws(kend + 1);
        if (after < end && *after == ':') {
            bool match = ((size_t)(kend - kstart) == key_len && memcmp(kstart, key, key_len) == 0);
            const char *val = skip_ws(after + 1);
            if (match && val < end && *val == '"') {
                size_t pos = (append && out) ? strlen(out) : 0U;
                return json_decode_str(val + 1, out, out_cap, &pos);
            }
        }
        p = kend + 1;
    }
    return NULL;
}

/* Scan JSON tokens cleanly (skipping inside strings) to find `"key" : "value"`.
 * Returns pointer after value's closing quote, or NULL if not found. */
static const char *json_find_string_field(const char *start, const char *key,
                                          char *out, size_t out_cap, bool append)
{
    if (!start || !key) return NULL;
    return json_find_string_in_range(start, start + strlen(start), key, out, out_cap, append);
}

/* Find `"key" :` (any value type) in JSON, returning pointer to value start. */
static const char *json_find_key_value(const char *start, const char *key)
{
    if (!start || !key) return NULL;
    size_t key_len = strlen(key);
    const char *p = start;
    while (*p) {
        if (*p != '"') {
            ++p;
            continue;
        }
        const char *kstart = p + 1;
        const char *kend = skip_json_string(p);
        if (!kend) return NULL;
        const char *after = skip_ws(kend + 1);
        if (*after == ':') {
            if ((size_t)(kend - kstart) == key_len && memcmp(kstart, key, key_len) == 0) {
                return skip_ws(after + 1);
            }
        }
        p = kend + 1;
    }
    return NULL;
}

/* Given pointer to '{' or '[', return pointer past its matching closing '}' or ']'. */
static const char *skip_json_container(const char *p)
{
    if (!p || (*p != '{' && *p != '[')) return NULL;
    char open_ch = *p;
    char close_ch = (open_ch == '{') ? '}' : ']';
    int depth = 0;
    while (*p) {
        if (*p == '"') {
            const char *endq = skip_json_string(p);
            if (!endq) return NULL;
            p = endq + 1;
            continue;
        }
        if (*p == open_ch) ++depth;
        else if (*p == close_ch) {
            --depth;
            if (depth == 0) return p + 1;
        }
        ++p;
    }
    return NULL;
}

/* Strip noisy inline markdown citations like "([source](https://...))" or "[label](https://...)"
 * so both small-screen display and spoken TTS sound clean and natural. */
static void strip_markdown_links(char *s)
{
    if (!s) return;
    char *r = s;
    char *w = s;
    while (*r) {
        /* Pattern 1: "([label](http...))" -> omit parenthesized citation cleanly */
        if (r[0] == '(' && r[1] == '[') {
            const char *rb = strchr(r + 2, ']');
            if (rb && rb[1] == '(' && (strncmp(rb + 2, "http", 4) == 0)) {
                const char *rp = strchr(rb + 2, ')');
                if (rp && rp[1] == ')') {
                    if (w > s && w[-1] == ' ') --w; /* avoid double space before period */
                    r = (char *)(rp + 2);
                    continue;
                }
            }
        }
        /* Pattern 2: "[label](http...)" -> keep just "label" */
        if (r[0] == '[') {
            const char *rb = strchr(r + 1, ']');
            if (rb && rb[1] == '(' && (strncmp(rb + 2, "http", 4) == 0)) {
                const char *rp = strchr(rb + 2, ')');
                if (rp) {
                    size_t l = (size_t)(rb - (r + 1));
                    memmove(w, r + 1, l);
                    w += l;
                    r = (char *)(rp + 1);
                    continue;
                }
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

/* Extract assistant reply text, response id & web_search usage from OpenAI /v1/responses JSON. */
static bool parse_responses_payload(const char *json,
                                    char *out_reply, size_t reply_cap,
                                    char *out_id, size_t id_cap,
                                    bool *out_used_web_search)
{
    if (!json || !out_reply || reply_cap == 0U) return false;
    out_reply[0] = '\0';
    if (out_used_web_search) *out_used_web_search = false;

    /* Top-level response id ("resp_...") */
    if (out_id && id_cap > 0U) {
        char id_tmp[AGENT_RESP_ID_MAX] = {0};
        const char *p = json;
        while ((p = json_find_string_field(p, "id", id_tmp, sizeof(id_tmp), false)) != NULL) {
            if (strncmp(id_tmp, "resp_", 5) == 0) {
                copy_z(out_id, id_cap, id_tmp);
                break;
            }
        }
    }

    const char *out_arr = json_find_key_value(json, "output");
    const char *out_end = (out_arr && *out_arr == '[') ? skip_json_container(out_arr) : NULL;
    if (out_arr && out_end && out_used_web_search) {
        const char *ws = strstr(out_arr, "\"web_search_call\"");
        if (ws && ws < out_end) {
            *out_used_web_search = true;
        }
    }

    /* 1) Direct top-level "output_text": "..." if present */
    if (json_find_string_field(json, "output_text", out_reply, reply_cap, false) && out_reply[0]) {
        strip_markdown_links(out_reply);
        return true;
    }

    /* 2) Inspect every `{ ... }` object inside `"output": [ ... ]`
     *    regardless of key order (`text` before OR after `type:"output_text"`). */
    if (out_arr && out_end) {
        bool found = false;
        const char *p = out_arr + 1;
        while (p < out_end) {
            if (*p == '"') {
                const char *endq = skip_json_string(p);
                if (!endq) break;
                p = endq + 1;
                continue;
            }
            if (*p == '{') {
                const char *obj_end = skip_json_container(p);
                if (!obj_end || obj_end > out_end) break;

                /* Check if this leaf object contains `"type":"output_text"` anywhere inside it */
                const char *sub_content = json_find_key_value(p, "content");
                if (!sub_content || sub_content >= obj_end) {
                    bool is_out_text = false;
                    const char *ts = p;
                    char type_val[32] = {0};
                    while ((ts = json_find_string_in_range(ts, obj_end, "type", type_val, sizeof(type_val), false)) != NULL) {
                        if (strcmp(type_val, "output_text") == 0) {
                            is_out_text = true;
                            break;
                        }
                    }
                    if (is_out_text) {
                        if (found && out_reply[0]) {
                            size_t cur_len = strlen(out_reply);
                            if (cur_len + 2U < reply_cap) {
                                out_reply[cur_len] = '\n';
                                out_reply[cur_len + 1U] = '\0';
                            }
                        }
                        if (json_find_string_in_range(p, obj_end, "text", out_reply, reply_cap, found) &&
                            out_reply[0]) {
                            found = true;
                        }
                        p = obj_end;
                        continue;
                    }
                }
            }
            ++p;
        }
        if (found && out_reply[0]) {
            strip_markdown_links(out_reply);
            return true;
        }

        /* 3) Fallback inside `"output"`: any non-empty `"text":"..."` or `"refusal":"..."` */
        const char *scan = out_arr;
        char tmp[128];
        while ((scan = json_find_string_in_range(scan, out_end, "text", out_reply, reply_cap, false)) != NULL) {
            if (out_reply[0]) {
                strip_markdown_links(out_reply);
                return true;
            }
        }
        if (json_find_string_in_range(out_arr, out_end, "refusal", out_reply, reply_cap, false) &&
            out_reply[0]) {
            return true;
        }
        (void)tmp;
    }

    return false;
}

static void format_http_error(int status, const char *resp_json, char *out_err, size_t cap)
{
    if (!out_err || cap == 0U) return;
    char api_msg[128] = {0};
    if (resp_json && resp_json[0]) {
        json_find_string_field(resp_json, "message", api_msg, sizeof(api_msg), false);
    }

    if (status == 401) {
        copy_z(out_err, cap, "인증 실패 (401): API 토큰을 확인해 주세요.");
    } else if (status == 429) {
        copy_z(out_err, cap, "호출 한도 초과 또는 크레딧 부족 (429)");
    } else if (status == 404) {
        if (api_msg[0]) {
            snprintf(out_err, cap, "모델/API 없음 (404): %.96s", api_msg);
        } else {
            copy_z(out_err, cap, "선택한 모델을 찾을 수 없습니다 (404)");
        }
    } else if (status >= 400) {
        if (api_msg[0]) {
            snprintf(out_err, cap, "API 오류 (%d): %.100s", status, api_msg);
        } else {
            snprintf(out_err, cap, "OpenAI 요청 오류 (HTTP %d)", status);
        }
    } else {
        copy_z(out_err, cap, "네트워크 오류: Wi-Fi 연결을 확인해 주세요.");
    }
}

static size_t read_http_response_body(esp_http_client_handle_t client, char *buf, size_t cap,
                                      const volatile bool *cancel_flag)
{
    if (!client || !buf || cap < 2U) return 0;
    size_t total = 0;
    int zero_reads = 0;
    while (total + 1U < cap) {
        if (cancel_flag && *cancel_flag) break;
        int r = esp_http_client_read(client, buf + total, (int)(cap - 1U - total));
        if (r < 0) {
            if (r == -ESP_ERR_HTTP_EAGAIN) continue;
            break;
        }
        if (r == 0) {
            if (esp_http_client_is_complete_data_received(client) || ++zero_reads >= 2) break;
            continue;
        }
        zero_reads = 0;
        total += (size_t)r;
    }
    buf[total] = '\0';
    return total;
}

static bool stt_attempt(const agent_persisted_cfg_t *cfg, const char *stt_model,
                        const uint8_t *wav_data, size_t wav_len,
                        char *out_text, size_t out_text_cap,
                        int *out_status, char *out_err, size_t out_err_cap,
                        const volatile bool *cancel_flag)
{
    static const char *BOUNDARY = "----MoAgentWavBoundary8c4e";
    const char *lang_code = (cfg->language == AGENT_LANG_EN) ? "en" : "ko";
    char head[460];
    char tail[64];
    int head_len = snprintf(
        head, sizeof(head),
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"model\"\r\n\r\n"
        "%s\r\n"
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"language\"\r\n\r\n"
        "%s\r\n"
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"response_format\"\r\n\r\n"
        "json\r\n"
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n",
        BOUNDARY, stt_model, BOUNDARY, lang_code, BOUNDARY, BOUNDARY);
    int tail_len = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", BOUNDARY);
    if (head_len <= 0 || tail_len <= 0) return false;

    size_t total_len = (size_t)head_len + wav_len + (size_t)tail_len;
    char content_type[96];
    snprintf(content_type, sizeof(content_type), "multipart/form-data; boundary=%s", BOUNDARY);

    char auth_hdr[AGENT_API_KEY_MAX + 16];
    snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", cfg->api_key);

    esp_http_client_config_t hc_cfg = {
        .url = OPENAI_STT_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 25000,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc_cfg);
    if (!client) {
        mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));
        copy_z(out_err, out_err_cap, "STT HTTP 클라이언트 생성 실패");
        return false;
    }

    esp_http_client_set_header(client, "Authorization", auth_hdr);
    esp_http_client_set_header(client, "Content-Type", content_type);
    mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));

    esp_err_t err = esp_http_client_open(client, (int)total_len);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "STT open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        *out_status = 0;
        format_http_error(0, NULL, out_err, out_err_cap);
        return false;
    }

    bool write_ok = (esp_http_client_write(client, head, head_len) == head_len);
    size_t sent = 0;
    while (write_ok && sent < wav_len) {
        if (cancel_flag && *cancel_flag) {
            write_ok = false;
            break;
        }
        size_t chunk = wav_len - sent;
        if (chunk > 4096U) chunk = 4096U;
        int w = esp_http_client_write(client, (const char *)(wav_data + sent), (int)chunk);
        if (w <= 0) {
            write_ok = false;
            break;
        }
        sent += (size_t)w;
    }
    if (write_ok) {
        write_ok = (esp_http_client_write(client, tail, tail_len) == tail_len);
    }

    if (!write_ok) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        *out_status = 0;
        if (!(cancel_flag && *cancel_flag)) {
            copy_z(out_err, out_err_cap, "음성 업로드 중 연결이 끊어졌습니다.");
        }
        return false;
    }

    (void)esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    *out_status = status;

    char *resp = heap_caps_malloc(STT_RESP_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!resp) resp = malloc(STT_RESP_BUF_CAP);
    if (resp) {
        read_http_response_body(client, resp, STT_RESP_BUF_CAP, cancel_flag);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    bool ok = false;
    if (status == 200 && resp) {
        out_text[0] = '\0';
        if (json_find_string_field(resp, "text", out_text, out_text_cap, false)) {
            /* Trim leading/trailing whitespace */
            char *s = out_text;
            while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') ++s;
            if (s != out_text) memmove(out_text, s, strlen(s) + 1U);
            size_t len = strlen(out_text);
            while (len > 0U && (out_text[len - 1U] == ' ' || out_text[len - 1U] == '\n' ||
                                out_text[len - 1U] == '\r' || out_text[len - 1U] == '\t')) {
                out_text[--len] = '\0';
            }
            if (out_text[0]) {
                ok = true;
            } else {
                copy_z(out_err, out_err_cap, "음성이 인식되지 않았습니다. 조금 더 크게 말씀해 주세요.");
            }
        } else {
            copy_z(out_err, out_err_cap, "음성 인식 응답을 해석하지 못했습니다.");
        }
    } else {
        format_http_error(status, resp, out_err, out_err_cap);
    }

    if (resp) free(resp);
    ESP_LOGI(TAG, "STT (%s): HTTP %d ok=%d", stt_model, status, (int)ok);
    return ok;
}

bool agent_openai_stt(const agent_persisted_cfg_t *cfg,
                      const uint8_t *wav_data, size_t wav_len,
                      char *out_text, size_t out_text_cap,
                      char *out_err, size_t out_err_cap,
                      const volatile bool *cancel_flag)
{
    if (!cfg || !cfg->api_key[0] || !wav_data || wav_len <= 44U || !out_text || out_text_cap == 0U) {
        copy_z(out_err, out_err_cap, "녹음 데이터가 없거나 API 토큰이 비어 있습니다.");
        return false;
    }

    int status = 0;
    if (stt_attempt(cfg, "gpt-4o-mini-transcribe", wav_data, wav_len,
                    out_text, out_text_cap, &status, out_err, out_err_cap, cancel_flag)) {
        return true;
    }
    if (cancel_flag && *cancel_flag) return false;

    /* Fallback to whisper-1 if account/tier rejects gpt-4o-mini-transcribe */
    if (status == 400 || status == 404) {
        ESP_LOGW(TAG, "Retrying STT with whisper-1 fallback (prev HTTP %d)", status);
        return stt_attempt(cfg, "whisper-1", wav_data, wav_len,
                           out_text, out_text_cap, &status, out_err, out_err_cap, cancel_flag);
    }
    return false;
}

static bool respond_attempt(const agent_persisted_cfg_t *cfg,
                            const char *user_utf8,
                            const uint8_t *jpeg_data, size_t jpeg_len,
                            bool include_reasoning,
                            int web_search_mode, /* 0=off, 1=web_search, 2=web_search_preview */
                            const char *prev_resp_id,
                            char *out_new_resp_id, size_t resp_id_cap,
                            char *out_reply, size_t out_reply_cap,
                            bool *out_used_web_search,
                            int *out_status, char *out_err, size_t out_err_cap,
                            const volatile bool *cancel_flag)
{
    size_t b64_max = (jpeg_data && jpeg_len > 0U) ? (((jpeg_len + 2U) / 3U) * 4U + 32U) : 0U;
    size_t body_cap = 8192U + b64_max;
    char *body = heap_caps_malloc(body_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) body = malloc(body_cap);
    if (!body) {
        copy_z(out_err, out_err_cap, "요청 버퍼 메모리 할당 실패");
        return false;
    }

    bool has_photo = (jpeg_data && jpeg_len > 0U && b64_max > 0U);
    size_t pos = 0;
    body[0] = '\0';
    buf_append_raw(body, body_cap, &pos, "{\"model\":\"");
    buf_append_json_str(body, body_cap, &pos, cfg->model);
    buf_append_raw(body, body_cap, &pos, "\",\"instructions\":\"");
    if (cfg->language == AGENT_LANG_EN) {
        buf_append_json_str(
            body, body_cap, &pos,
            "You are Mo Agent, a friendly AI assistant on an ESP-Mosaico device. "
            "Respond concisely and naturally in English, suited for a small screen and voice output.");
        if (has_photo) {
            buf_append_json_str(
                body, body_cap, &pos,
                " The attached image is a live snapshot just captured by the device camera. "
                "Inspect it directly to answer the user's question; never claim you cannot access the camera.");
        }
        if (web_search_mode > 0) {
            buf_append_json_str(
                body, body_cap, &pos,
                " Use web search for current weather, news, prices, or live facts, and summarize cleanly without raw URLs.");
        }
    } else {
        buf_append_json_str(body, body_cap, &pos, cfg->system_prompt);
        if (has_photo) {
            buf_append_json_str(
                body, body_cap, &pos,
                " 첨부된 이미지는 방금 기기 카메라로 촬영한 현재 장면입니다. "
                "카메라에 접근할 수 없다고 말하지 말고 첨부된 이미지를 직접 보고 자연스럽게 답해 주세요.");
        }
        if (web_search_mode > 0) {
            buf_append_json_str(
                body, body_cap, &pos,
                " 최신 날씨, 뉴스, 시세, 실시간 정보 질문에는 웹 검색을 적극 활용하고, URL이나 마크다운 링크 없이 핵심 결과만 자연스럽게 요약해 주세요.");
        }
    }
    buf_append_raw(body, body_cap, &pos, "\"");

    if (prev_resp_id && prev_resp_id[0]) {
        buf_append_raw(body, body_cap, &pos, ",\"previous_response_id\":\"");
        buf_append_json_str(body, body_cap, &pos, prev_resp_id);
        buf_append_raw(body, body_cap, &pos, "\"");
    }

    if (web_search_mode == 1) {
        if (cfg->language == AGENT_LANG_KO) {
            buf_append_raw(body, body_cap, &pos,
                           ",\"tools\":[{\"type\":\"web_search\",\"user_location\":{\"type\":\"approximate\",\"country\":\"KR\"}}]");
        } else {
            buf_append_raw(body, body_cap, &pos, ",\"tools\":[{\"type\":\"web_search\"}]");
        }
    } else if (web_search_mode == 2) {
        buf_append_raw(body, body_cap, &pos, ",\"tools\":[{\"type\":\"web_search_preview\"}]");
    }

    bool model_is_gpt4 = (strncmp(cfg->model, "gpt-4", 5) == 0);
    int max_tokens = (cfg->reasoning >= AGENT_REASON_MEDIUM) ? 3000 : 1500;
    if (include_reasoning && !model_is_gpt4 && cfg->reasoning != AGENT_REASON_NONE) {
        buf_append_raw(body, body_cap, &pos, ",\"reasoning\":{\"effort\":\"");
        buf_append_json_str(body, body_cap, &pos, agent_reasoning_name(cfg->reasoning));
        buf_append_raw(body, body_cap, &pos, "\"}");
    }

    char tok_buf[48];
    snprintf(tok_buf, sizeof(tok_buf), ",\"max_output_tokens\":%d", max_tokens);
    buf_append_raw(body, body_cap, &pos, tok_buf);

    if (has_photo) {
        buf_append_raw(body, body_cap, &pos,
                       ",\"input\":[{\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"");
        buf_append_json_str(body, body_cap, &pos, user_utf8);
        buf_append_raw(body, body_cap, &pos,
                       "\"},{\"type\":\"input_image\",\"image_url\":\"data:image/jpeg;base64,");
        size_t b64_written = 0;
        size_t b64_avail = (body_cap > pos + 32U) ? (body_cap - pos - 32U) : 0U;
        int b64_rc = mbedtls_base64_encode((unsigned char *)(body + pos), b64_avail,
                                           &b64_written, jpeg_data, jpeg_len);
        if (b64_rc != 0 || b64_written == 0U) {
            ESP_LOGE(TAG, "Vision JPEG base64 encode failed (rc=%d jpeg=%u avail=%u)",
                     b64_rc, (unsigned)jpeg_len, (unsigned)b64_avail);
            free(body);
            copy_z(out_err, out_err_cap, "카메라 이미지 인코딩에 실패했습니다.");
            return false;
        }
        pos += b64_written;
        body[pos] = '\0';
        buf_append_raw(body, body_cap, &pos, "\"}]}]}");
    } else {
        buf_append_raw(body, body_cap, &pos, ",\"input\":\"");
        buf_append_json_str(body, body_cap, &pos, user_utf8);
        buf_append_raw(body, body_cap, &pos, "\"}");
    }

    char auth_hdr[AGENT_API_KEY_MAX + 16];
    snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", cfg->api_key);

    esp_http_client_config_t hc_cfg = {
        .url = OPENAI_RESPONSES_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 60000,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc_cfg);
    if (!client) {
        mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));
        free(body);
        copy_z(out_err, out_err_cap, "Responses HTTP 클라이언트 생성 실패");
        return false;
    }

    esp_http_client_set_header(client, "Authorization", auth_hdr);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));

    esp_err_t err = esp_http_client_open(client, (int)pos);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Responses open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        free(body);
        *out_status = 0;
        format_http_error(0, NULL, out_err, out_err_cap);
        return false;
    }

    size_t sent = 0;
    bool write_ok = true;
    while (sent < pos) {
        if (cancel_flag && *cancel_flag) {
            write_ok = false;
            break;
        }
        size_t chunk = pos - sent;
        if (chunk > 4096U) chunk = 4096U;
        int w = esp_http_client_write(client, body + sent, (int)chunk);
        if (w <= 0) {
            write_ok = false;
            break;
        }
        sent += (size_t)w;
    }
    free(body);

    if (!write_ok) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        *out_status = 0;
        if (!(cancel_flag && *cancel_flag)) {
            copy_z(out_err, out_err_cap, "질문 전송 중 연결이 끊어졌습니다.");
        }
        return false;
    }

    (void)esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    *out_status = status;

    char *resp = heap_caps_malloc(LLM_RESP_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!resp) resp = malloc(LLM_RESP_BUF_CAP);
    size_t resp_len = 0;
    if (resp) {
        resp_len = read_http_response_body(client, resp, LLM_RESP_BUF_CAP, cancel_flag);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    bool ok = false;
    bool used_web = false;
    if (status == 200 && resp) {
        if (parse_responses_payload(resp, out_reply, out_reply_cap,
                                    out_new_resp_id, resp_id_cap, &used_web)) {
            ok = true;
            if (out_used_web_search) *out_used_web_search = used_web;
        } else {
            ESP_LOGW(TAG, "Responses parse miss (len=%u): %.220s", (unsigned)resp_len, resp);
            const char *out_pos = strstr(resp, "\"output\"");
            if (out_pos) {
                ESP_LOGW(TAG, "Responses output snippet: %.260s", out_pos);
            }
            copy_z(out_err, out_err_cap, "모델 응답 텍스트를 찾지 못했습니다.");
        }
    } else {
        format_http_error(status, resp, out_err, out_err_cap);
    }

    if (resp) free(resp);
    ESP_LOGI(TAG, "Responses (%s, r=%s, photo=%uB, web=%d->%d): HTTP %d ok=%d",
             cfg->model, include_reasoning ? agent_reasoning_name(cfg->reasoning) : "omitted",
             (unsigned)(has_photo ? jpeg_len : 0U),
             web_search_mode, (int)used_web, status, (int)ok);
    return ok;
}

bool agent_openai_respond(const agent_persisted_cfg_t *cfg,
                          const char *user_utf8,
                          const uint8_t *jpeg_data, size_t jpeg_len,
                          char *inout_prev_resp_id, size_t resp_id_cap,
                          char *out_reply, size_t out_reply_cap,
                          bool *out_used_web_search,
                          char *out_err, size_t out_err_cap,
                          const volatile bool *cancel_flag)
{
    if (out_used_web_search) *out_used_web_search = false;
    if (!cfg || !cfg->api_key[0] || !user_utf8 || !user_utf8[0]) {
        copy_z(out_err, out_err_cap, "질문 내용 또는 API 토큰이 비어 있습니다.");
        return false;
    }

    int status = 0;
    bool use_reasoning = (cfg->reasoning != AGENT_REASON_NONE);
    int web_mode = cfg->web_search_enabled ? 1 : 0;

    if (respond_attempt(cfg, user_utf8, jpeg_data, jpeg_len, use_reasoning, web_mode,
                        inout_prev_resp_id, inout_prev_resp_id, resp_id_cap,
                        out_reply, out_reply_cap, out_used_web_search,
                        &status, out_err, out_err_cap, cancel_flag)) {
        return true;
    }
    if (cancel_flag && *cancel_flag) return false;

    /* Fallback 1: if a model rejects "web_search" (HTTP 400), try "web_search_preview" */
    if (status == 400 && web_mode == 1) {
        ESP_LOGW(TAG, "Retrying /v1/responses with web_search_preview (HTTP 400)");
        if (respond_attempt(cfg, user_utf8, jpeg_data, jpeg_len, use_reasoning, 2,
                            inout_prev_resp_id, inout_prev_resp_id, resp_id_cap,
                            out_reply, out_reply_cap, out_used_web_search,
                            &status, out_err, out_err_cap, cancel_flag)) {
            return true;
        }
        if (cancel_flag && *cancel_flag) return false;
    }

    /* Fallback 2: if model rejects reasoning param or web_search tool (HTTP 400), retry cleanly */
    if (status == 400 && (use_reasoning || web_mode > 0)) {
        ESP_LOGW(TAG, "Retrying /v1/responses without optional tools/reasoning (HTTP 400)");
        if (respond_attempt(cfg, user_utf8, jpeg_data, jpeg_len, false, 0,
                            inout_prev_resp_id, inout_prev_resp_id, resp_id_cap,
                            out_reply, out_reply_cap, out_used_web_search,
                            &status, out_err, out_err_cap, cancel_flag)) {
            return true;
        }
        if (cancel_flag && *cancel_flag) return false;
    }

    /* Fallback 3: if previous_response_id was invalid/expired (HTTP 400/404), clear and retry fresh */
    if ((status == 400 || status == 404) && inout_prev_resp_id && inout_prev_resp_id[0]) {
        ESP_LOGW(TAG, "Clearing previous_response_id and retrying fresh");
        inout_prev_resp_id[0] = '\0';
        return respond_attempt(cfg, user_utf8, jpeg_data, jpeg_len, use_reasoning, web_mode,
                               NULL, inout_prev_resp_id, resp_id_cap,
                               out_reply, out_reply_cap, out_used_web_search,
                               &status, out_err, out_err_cap, cancel_flag);
    }
    return false;
}

/* Truncate UTF-8 cleanly at a character boundary so we never split a Korean multibyte sequence. */
static size_t utf8_safe_limit(const char *s, size_t max_bytes)
{
    size_t len = strlen(s);
    if (len <= max_bytes) return len;
    size_t i = max_bytes;
    while (i > 0U && (((unsigned char)s[i] & 0xC0U) == 0x80U)) {
        --i;
    }
    return i;
}

static bool tts_attempt(const agent_persisted_cfg_t *cfg, const char *tts_model,
                        const char *text_utf8,
                        agent_audio_level_cb_t on_level, void *level_ctx,
                        int *out_status, char *out_err, size_t out_err_cap,
                        const volatile bool *cancel_flag)
{
    size_t text_len = utf8_safe_limit(text_utf8, 1200U);
    char *trimmed = malloc(text_len + 1U);
    if (!trimmed) return false;
    memcpy(trimmed, text_utf8, text_len);
    trimmed[text_len] = '\0';

    size_t body_cap = text_len * 2U + 256U;
    char *body = malloc(body_cap);
    if (!body) {
        free(trimmed);
        return false;
    }

    size_t pos = 0;
    body[0] = '\0';
    buf_append_raw(body, body_cap, &pos, "{\"model\":\"");
    buf_append_json_str(body, body_cap, &pos, tts_model);
    buf_append_raw(body, body_cap, &pos, "\",\"voice\":\"");
    buf_append_json_str(body, body_cap, &pos, cfg->tts_voice[0] ? cfg->tts_voice : "coral");
    buf_append_raw(body, body_cap, &pos, "\",\"response_format\":\"pcm\",\"input\":\"");
    buf_append_json_str(body, body_cap, &pos, trimmed);
    buf_append_raw(body, body_cap, &pos, "\"}");
    free(trimmed);

    char auth_hdr[AGENT_API_KEY_MAX + 16];
    snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", cfg->api_key);

    esp_http_client_config_t hc_cfg = {
        .url = OPENAI_TTS_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 25000,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc_cfg);
    if (!client) {
        mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));
        free(body);
        return false;
    }

    esp_http_client_set_header(client, "Authorization", auth_hdr);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));

    esp_err_t err = esp_http_client_open(client, (int)pos);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        free(body);
        *out_status = 0;
        return false;
    }

    int written = esp_http_client_write(client, body, (int)pos);
    free(body);
    if (written != (int)pos) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        *out_status = 0;
        return false;
    }

    (void)esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    *out_status = status;

    if (status != 200) {
        char err_body[512] = {0};
        read_http_response_body(client, err_body, sizeof(err_body), cancel_flag);
        format_http_error(status, err_body, out_err, out_err_cap);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        ESP_LOGW(TAG, "TTS (%s) failed: HTTP %d", tts_model, status);
        return false;
    }

    bool speaker_started = false;
    uint8_t raw[2050];
    uint8_t carry = 0;
    bool has_carry = false;

    while (!(cancel_flag && *cancel_flag)) {
        size_t offset = has_carry ? 1U : 0U;
        if (has_carry) raw[0] = carry;

        int r = esp_http_client_read(client, (char *)(raw + offset), 2048);
        if (r < 0) {
            if (r == -ESP_ERR_HTTP_EAGAIN) continue;
            break;
        }
        if (r == 0) break;

        size_t avail = offset + (size_t)r;
        has_carry = ((avail & 1U) != 0U);
        if (has_carry) {
            carry = raw[avail - 1U];
            avail -= 1U;
        }
        if (avail == 0U) continue;

        if (!speaker_started) {
            if (!agent_audio_play_start()) {
                copy_z(out_err, out_err_cap, "스피커 초기화 실패");
                break;
            }
            speaker_started = true;
        }

        float lvl = 0.0f;
        if (!agent_audio_play_pcm_mono((const int16_t *)raw, avail / 2U, &lvl)) {
            break;
        }
        if (on_level) on_level(lvl, level_ctx);
    }

    if (speaker_started) {
        agent_audio_play_stop();
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    ESP_LOGI(TAG, "TTS (%s) finished (canceled=%d)",
             tts_model, (int)(cancel_flag && *cancel_flag));
    return true;
}

bool agent_openai_tts_stream(const agent_persisted_cfg_t *cfg,
                             const char *text_utf8,
                             agent_audio_level_cb_t on_level, void *level_ctx,
                             char *out_err, size_t out_err_cap,
                             const volatile bool *cancel_flag)
{
    if (!cfg || !cfg->api_key[0] || !text_utf8 || !text_utf8[0]) return false;

    int status = 0;
    if (tts_attempt(cfg, "gpt-4o-mini-tts", text_utf8, on_level, level_ctx,
                    &status, out_err, out_err_cap, cancel_flag)) {
        return true;
    }
    if (cancel_flag && *cancel_flag) return true;

    if (status == 400 || status == 404) {
        ESP_LOGW(TAG, "Retrying TTS with tts-1 fallback (prev HTTP %d)", status);
        return tts_attempt(cfg, "tts-1", text_utf8, on_level, level_ctx,
                           &status, out_err, out_err_cap, cancel_flag);
    }
    return false;
}
