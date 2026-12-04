// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_game.h"
#include "private/qr_encode.h"

int main(void)
{
    /* 1. Verify QR encoder produces valid v2/v3 finder patterns for setup URLs */
    qr_matrix_t qr;
    assert(qr_encode_text("http://192.168.0.2/setup", &qr));
    assert(qr.size == 25); /* Version 2 for 24-byte URL */
    assert(qr_get_module(&qr, 0, 0));
    assert(qr_get_module(&qr, 3, 3));
    assert(!qr_get_module(&qr, 1, 1));
    assert(qr_get_module(&qr, 8, qr.size - 8)); /* Fixed dark module */
    assert(!qr_encode_text("", &qr));

    /* 2. Native-mode default state starts with gpt-6-luna + low + NEEDS_TOKEN */
    app_game_config_t cfg = {.width = 480, .height = 480, .sim_mode = false};
    app_game_handle_t g = NULL;
    assert(app_game_create(&cfg, &g) == APP_GAME_OK);

    app_game_snapshot_t s = app_game_read(g);
    assert(strcmp(s.model, "gpt-6-luna") == 0);
    assert(s.reasoning == AGENT_REASON_LOW);
    assert(s.status == AGENT_STATUS_NEEDS_TOKEN);
    assert(!s.cam_enabled);
    assert(s.tts_enabled);

    /* 3. Loading config with API key transitions to IDLE */
    app_game_on_config_loaded(g, true, "gpt-6-luna", AGENT_REASON_MEDIUM, true, true);
    s = app_game_read(g);
    assert(s.status == AGENT_STATUS_IDLE);
    assert(s.has_api_key);
    assert(s.reasoning == AGENT_REASON_MEDIUM);
    assert(s.cam_enabled);

    /* 4. Hold-to-Talk: press >= 12 ticks, release -> stops & sends */
    uint32_t start0 = s.cmd_start_record_serial;
    uint32_t stop0 = s.cmd_stop_record_serial;
    app_game_talk_button(g, true);
    for (int i = 0; i < 15; ++i) {
        app_game_update(g);
    }
    assert(app_game_read(g).status == AGENT_STATUS_LISTENING);
    assert(app_game_read(g).cmd_start_record_serial == start0 + 1U);
    app_game_talk_button(g, false);
    s = app_game_read(g);
    assert(s.status == AGENT_STATUS_TRANSCRIBING);
    assert(s.cmd_stop_record_serial == stop0 + 1U);
    assert(s.attached_photo);

    /* 5. Transcribed -> Thinking -> Reply -> Speaking -> Barge-in cancel */
    app_game_on_transcribed(g, "테스트 질문", true);
    assert(app_game_read(g).status == AGENT_STATUS_THINKING);
    app_game_on_reply_received(g, "테스트 답변입니다.", true);
    s = app_game_read(g);
    assert(s.status == AGENT_STATUS_SPEAKING);
    assert(s.turn_count == 1U);

    uint32_t cancel0 = s.cmd_cancel_serial;
    app_game_talk_button(g, true); /* Barge-in */
    app_game_talk_button(g, false);
    s = app_game_read(g);
    assert(s.status == AGENT_STATUS_IDLE);
    assert(s.cmd_cancel_serial == cancel0 + 1U);

    /* 6. Tap-to-Talk: quick tap (< 12 ticks) keeps listening until second tap */
    app_game_talk_button(g, true);
    app_game_update(g);
    app_game_talk_button(g, false);
    s = app_game_read(g);
    assert(s.status == AGENT_STATUS_LISTENING);
    assert(s.tap_to_talk_active);

    app_game_talk_button(g, true);
    app_game_talk_button(g, false);
    assert(app_game_read(g).status == AGENT_STATUS_TRANSCRIBING);

    /* 7. Quick settings screen & Setup screen transitions */
    app_game_new_chat(g);
    assert(app_game_read(g).turn_count == 0U);
    app_game_open_quick(g);
    assert(app_game_read(g).screen == AGENT_SCREEN_QUICK);
    app_game_set_model(g, "gpt-5.2");
    app_game_set_reasoning(g, AGENT_REASON_HIGH);
    s = app_game_read(g);
    assert(strcmp(s.model, "gpt-5.2") == 0);
    assert(s.reasoning == AGENT_REASON_HIGH);

    app_game_open_setup(g);
    assert(app_game_read(g).screen == AGENT_SCREEN_SETUP);
    assert(app_game_read(g).portal_active);
    app_game_close_setup(g);
    assert(app_game_read(g).screen == AGENT_SCREEN_MAIN);
    assert(!app_game_read(g).portal_active);

    app_game_destroy(&g);
    printf("mo_agent Phase 1 (Core FSM + QR Encoder + Hybrid PTT) unit tests: ALL PASSED!\n");
    return 0;
}
