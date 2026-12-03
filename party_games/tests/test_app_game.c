// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../components/app_game/include/app_game.h"

static void tap_rect(app_game_handle_t g, int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t cx = x + w / 2;
    int32_t cy = y + h / 2;
    app_game_set_pointer(g, cx, cy, true);
    app_game_update(g);
    app_game_set_pointer(g, cx, cy, false);
    app_game_update(g);
}

static void feed_imu_shake(app_game_handle_t g, int ticks)
{
    for (int i = 0; i < ticks; ++i) {
        float dir = (i % 2 == 0) ? 1.8f : -1.8f;
        app_game_set_imu(g, dir, (i % 3 == 0) ? 1.1f : -0.9f, 1.0f + 0.5f * dir);
        app_game_update(g);
    }
}

static void feed_imu_still(app_game_handle_t g, int ticks)
{
    for (int i = 0; i < ticks; ++i) {
        app_game_set_imu(g, 0.0f, 0.0f, 1.0f);
        app_game_update(g);
    }
}

int main(void)
{
    app_game_config_t cfg = {.width = 480, .height = 480, .seed = 12345U};
    app_game_handle_t g = NULL;
    assert(app_game_create(&cfg, &g) == APP_GAME_OK);
    assert(g != NULL);

    app_party_home_layout_t home = app_party_compute_home_layout(480, 480);
    app_cam_rps_layout_t cam = app_cam_rps_compute_layout(480, 480);
    app_bottle_layout_t bottle = app_bottle_compute_layout(480, 480);
    app_rps_layout_t rps = app_rps_compute_layout(480, 480);
    app_dice_layout_t dice = app_dice_compute_layout(480, 480);

    app_game_snapshot_t s = app_game_read(g);
    assert(s.mode == APP_PARTY_MODE_HOME);
    assert(s.lang == APP_PARTY_LANG_KO);
    feed_imu_still(g, 6);

    /* 1. Launch Camera RPS via top featured Home card */
    tap_rect(g, home.cam_rps_card.x, home.cam_rps_card.y,
             home.cam_rps_card.width, home.cam_rps_card.height);
    s = app_game_read(g);
    assert(s.mode == APP_PARTY_MODE_CAM_RPS);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_IDLE);

    /* Round 1: Start -> 3, 2, 1 countdown -> NO hand shown -> LATE LOSE! */
    tap_rect(g, cam.start_button.x, cam.start_button.y,
             cam.start_button.width, cam.start_button.height);
    s = app_game_read(g);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_COUNTDOWN);
    assert(s.cam_rps.countdown_num == 3U);

    for (int i = 0; i < 31; ++i) app_game_update(g);
    assert(app_game_read(g).cam_rps.countdown_num == 2U);

    for (int i = 0; i < 30; ++i) app_game_update(g);
    assert(app_game_read(g).cam_rps.countdown_num == 1U);

    for (int i = 0; i < 32; ++i) app_game_update(g);
    s = app_game_read(g);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_THROW);
    assert(s.cam_rps.cpu_choice >= APP_RPS_ROCK && s.cam_rps.cpu_choice <= APP_RPS_SCISSORS);

    /* Do not show any hand until throw window expires -> must trigger LATE_LOSE */
    for (int i = 0; i < APP_CAM_RPS_THROW_WINDOW_TICKS + 4; ++i) {
        cam_vision_reading_t empty = {
            .cam_status = APP_CAM_STATUS_READY,
            .hand_detected = false,
            .gesture = APP_RPS_NONE,
            .frame_seq = (uint32_t)(i + 1),
        };
        app_game_set_cam_vision(g, &empty);
        app_game_update(g);
    }
    s = app_game_read(g);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_REVEAL);
    assert(s.cam_rps.player_late == true);
    assert(s.cam_rps.capture_seq == 1U);
    assert(s.cam_rps.captured_vision.hand_detected == false);
    assert(s.cam_rps.last_outcome == APP_CAM_RPS_OUTCOME_LATE_LOSE);
    assert(s.cam_rps.cpu_score == 1U);

    /* Advance past reveal back to IDLE */
    for (int i = 0; i < APP_CAM_RPS_REVEAL_TICKS + 4; ++i) app_game_update(g);
    s = app_game_read(g);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_IDLE);

    /* Round 2: Start -> 3, 2, 1 -> Show valid PAPER hand on time -> Valid judgement! */
    tap_rect(g, cam.start_button.x, cam.start_button.y,
             cam.start_button.width, cam.start_button.height);
    for (int i = 0; i < APP_CAM_RPS_COUNTDOWN_TICKS + 2; ++i) app_game_update(g);
    assert(app_game_read(g).cam_rps.phase == APP_CAM_RPS_PHASE_THROW);

    for (int i = 0; i < 10; ++i) {
        cam_vision_reading_t hand = {
            .cam_status = APP_CAM_STATUS_READY,
            .hand_detected = true,
            .gesture = APP_RPS_PAPER,
            .confidence_pct = 92U,
            .box_x1 = 200U, .box_y1 = 150U, .box_x2 = 800U, .box_y2 = 850U,
            .frame_seq = (uint32_t)(100 + i),
        };
        app_game_set_cam_vision(g, &hand);
        app_game_update(g);
    }
    s = app_game_read(g);
    assert(s.cam_rps.phase == APP_CAM_RPS_PHASE_REVEAL);
    assert(s.cam_rps.player_late == false);
    assert(s.cam_rps.player_choice == APP_RPS_PAPER);
    assert(s.cam_rps.last_outcome != APP_CAM_RPS_OUTCOME_LATE_LOSE);

    /* Return to Home & toggle language on Home only -> syncs to all games */
    assert(cam.lang_button.width == 0);
    assert(bottle.lang_button.width == 0);
    assert(rps.lang_button.width == 0);
    assert(dice.lang_button.width == 0);
    tap_rect(g, cam.home_button.x, cam.home_button.y, cam.home_button.width, cam.home_button.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_HOME);

    tap_rect(g, home.lang_button.x, home.lang_button.y, home.lang_button.width, home.lang_button.height);
    s = app_game_read(g);
    assert(s.lang == APP_PARTY_LANG_EN);
    assert(s.cam_rps.lang == APP_RPS_LANG_EN);
    assert(s.bottle.lang == APP_BOTTLE_LANG_EN);
    assert(s.rps.lang == APP_RPS_LANG_EN);
    assert(s.dice.lang == APP_DICE_LANG_EN);

    /* 2. 3D Cola Bottle Spin test (flick swipe -> spin -> decelerate -> result) */
    tap_rect(g, home.bottle_card.x, home.bottle_card.y,
             home.bottle_card.width, home.bottle_card.height);
    s = app_game_read(g);
    assert(s.mode == APP_PARTY_MODE_BOTTLE);
    assert(s.bottle.phase == APP_BOTTLE_PHASE_IDLE);

    /* Flick clockwise across the top of the bottle */
    app_game_set_pointer(g, bottle.table_cx - 45, bottle.table_cy - 55, true);
    app_game_update(g);
    app_game_set_pointer(g, bottle.table_cx + 15, bottle.table_cy - 58, true);
    app_game_update(g);
    app_game_set_pointer(g, bottle.table_cx + 70, bottle.table_cy - 40, true);
    app_game_update(g);
    app_game_set_pointer(g, bottle.table_cx + 70, bottle.table_cy - 40, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.bottle.phase == APP_BOTTLE_PHASE_SPINNING);
    assert(s.bottle.angular_vel > 0.0f);

    /* Advance ticks until bottle comes to a natural stop */
    for (int i = 0; i < 360; ++i) {
        app_game_update(g);
        if (app_game_read(g).bottle.phase == APP_BOTTLE_PHASE_RESULT) {
            break;
        }
    }
    s = app_game_read(g);
    assert(s.bottle.phase == APP_BOTTLE_PHASE_RESULT);
    assert(s.bottle.spin_count == 1U);
    assert(s.bottle.result_seq == 1U);
    assert(s.bottle.clock_hour >= 1U && s.bottle.clock_hour <= 12U);
    assert(s.bottle.angle_deg < 360U);
    assert(s.bottle.roll_rad >= 0.0f && s.bottle.roll_rad < 6.30f);

    /* Fast 1-frame CCW flick across top (right -> left) must spin CCW */
    app_game_set_pointer(g, bottle.table_cx + 60, bottle.table_cy - 55, true);
    app_game_update(g);
    app_game_set_pointer(g, bottle.table_cx - 40, bottle.table_cy - 55, false);
    app_game_update(g);
    assert(app_game_read(g).bottle.phase == APP_BOTTLE_PHASE_SPINNING);
    assert(app_game_read(g).bottle.angular_vel < 0.0f);

    /* Leaving to Home while spinning must cleanly stop the bottle */
    tap_rect(g, bottle.home_button.x, bottle.home_button.y,
             bottle.home_button.width, bottle.home_button.height);
    s = app_game_read(g);
    assert(s.mode == APP_PARTY_MODE_HOME);
    assert(s.bottle.phase == APP_BOTTLE_PHASE_IDLE);

    /* 3. Touch RPS smoke test */
    tap_rect(g, home.rps_card.x, home.rps_card.y, home.rps_card.width, home.rps_card.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_RPS);
    tap_rect(g, rps.home_button.x, rps.home_button.y, rps.home_button.width, rps.home_button.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_HOME);

    /* 4. Dice Battle test: verify centered Home on SETUP, then play a turn */
    tap_rect(g, home.dice_card.x, home.dice_card.y, home.dice_card.width, home.dice_card.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_DICE);
    tap_rect(g, (480 - dice.home_button.width) / 2, dice.home_button.y,
             dice.home_button.width, dice.home_button.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_HOME);

    tap_rect(g, home.dice_card.x, home.dice_card.y, home.dice_card.width, home.dice_card.height);
    tap_rect(g, dice.start_button.x, dice.start_button.y, dice.start_button.width, dice.start_button.height);
    feed_imu_shake(g, 18);
    assert(app_game_read(g).dice.phase == APP_DICE_PHASE_SHAKING);
    feed_imu_still(g, APP_DICE_STILL_STOP_TICKS + APP_DICE_ROLL_TICKS + 35);
    assert(app_game_read(g).dice.phase == APP_DICE_PHASE_RESULT);
    tap_rect(g, dice.home_button.x, dice.home_button.y, dice.home_button.width, dice.home_button.height);
    assert(app_game_read(g).mode == APP_PARTY_MODE_HOME);

    app_game_destroy(&g);
    assert(g == NULL);
    printf("party_games (4 games: Cam RPS + 3D Cola Bottle + Touch RPS + Dice) unit tests: ALL PASSED!\n");
    return 0;
}
