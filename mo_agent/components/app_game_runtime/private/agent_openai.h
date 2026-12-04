// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "agent_store.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AGENT_RESP_ID_MAX 96

typedef void (*agent_audio_level_cb_t)(float level_01, void *ctx);

/* Speech-to-Text: POST /v1/audio/transcriptions (16 kHz mono WAV -> UTF-8 text). */
bool agent_openai_stt(const agent_persisted_cfg_t *cfg,
                      const uint8_t *wav_data, size_t wav_len,
                      char *out_text, size_t out_text_cap,
                      char *out_err, size_t out_err_cap,
                      const volatile bool *cancel_flag);

/* Chat/Reasoning (+ optional Vision JPEG + optional Web Search): POST /v1/responses. */
bool agent_openai_respond(const agent_persisted_cfg_t *cfg,
                          const char *user_utf8,
                          const uint8_t *jpeg_data, size_t jpeg_len,
                          char *inout_prev_resp_id, size_t resp_id_cap,
                          char *out_reply, size_t out_reply_cap,
                          bool *out_used_web_search,
                          char *out_err, size_t out_err_cap,
                          const volatile bool *cancel_flag);

/* Streaming Text-to-Speech: POST /v1/audio/speech (response_format=pcm 24 kHz -> ES8311 DAC). */
bool agent_openai_tts_stream(const agent_persisted_cfg_t *cfg,
                             const char *text_utf8,
                             agent_audio_level_cb_t on_level, void *level_ctx,
                             char *out_err, size_t out_err_cap,
                             const volatile bool *cancel_flag);

#ifdef __cplusplus
}
#endif
