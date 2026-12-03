// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../components/app_game/include/app_game.h"

static void simulate_imu_shake_and_stop(app_game_handle_t game)
{
    /* Establish resting baseline at 1g */
    app_game_set_imu(game, 0.0f, 0.0f, 1.0f);
    app_game_update(game);

    /* Shake in realistic wrist strokes (4 ticks each direction) -> full-screen wall hits & haptics! */
    uint32_t hits_before = app_game_read(game).wall_hit_seq;
    uint32_t hap_before = app_game_read(game).haptic_serial;
    for (int i = 0; i < 40; ++i) {
        float sign = ((i / 10) & 1) ? 1.0f : -1.0f;
        app_game_set_imu(game, sign * 2.2f, -sign * 1.6f, 1.0f + sign * 0.9f);
        app_game_update(game);
    }
    app_game_snapshot_t sh = app_game_read(game);
    assert(sh.phase == APP_DICE_PHASE_SHAKING);
    assert(sh.wall_hit_seq > hits_before);
    assert(sh.haptic_serial > hap_before);
    assert(sh.arena_expand > 0.95f);

    /* Stop shaking -> hold still at 1g until high-pass filter settles & ROLLING begins */
    for (int i = 0; i < APP_DICE_STILL_STOP_TICKS + 18; ++i) {
        app_game_set_imu(game, 0.0f, 0.0f, 1.0f);
        app_game_update(game);
        if (app_game_read(game).phase == APP_DICE_PHASE_ROLLING) {
            break;
        }
    }
    assert(app_game_read(game).phase == APP_DICE_PHASE_ROLLING);
    assert(app_game_read(game).sfx == APP_DICE_SFX_ROLL_1);

    /* Watch decelerating multi-face flips before settling on final result! */
    uint32_t flips_before = app_game_read(game).roll_flip_seq;
    uint32_t roll_hap_before = app_game_read(game).haptic_serial;
    for (int i = 0; i < APP_DICE_ROLL_TICKS; ++i) {
        app_game_set_imu(game, 0.0f, 0.0f, 1.0f);
        app_game_update(game);
    }
    app_game_snapshot_t s = app_game_read(game);
    assert(s.phase == APP_DICE_PHASE_RESULT);
    assert(s.roll_flip_seq >= flips_before + APP_DICE_ROLL_STEPS);
    assert(s.haptic_serial > roll_hap_before + 3U);
    assert(s.active_face >= 1U && s.active_face <= 6U);
    assert(s.sfx == (app_dice_sfx_t)(APP_DICE_SFX_FACE_1 + (s.active_face - 1U)));

    /* Arena smoothly shrinks back to 0.0 on RESULT */
    for (int i = 0; i < 20; ++i) {
        app_game_update(game);
    }
    assert(app_game_read(game).arena_expand < 0.05f);
}

int main(void)
{
    app_game_handle_t game = NULL;
    app_game_config_t cfg = {480, 480, 0x11223344U};
    assert(app_game_create(&cfg, &game) == APP_GAME_OK);

    /* Test 1..8 player bounds */
    app_game_adjust_players(game, -5);
    assert(app_game_read(game).player_count == 1U);
    app_game_adjust_players(game, 20);
    assert(app_game_read(game).player_count == 8U);

    /* Test 6-player match via IMU shake-stop */
    app_game_adjust_players(game, -2);
    assert(app_game_read(game).player_count == 6U);
    app_game_start_match(game);
    assert(app_game_read(game).phase == APP_DICE_PHASE_READY);

    for (uint8_t p = 0; p < 6U; ++p) {
        assert(app_game_read(game).current_player == p);
        simulate_imu_shake_and_stop(game);
        app_game_snapshot_t s = app_game_read(game);
        assert(s.player_rolls[p] == s.active_face);
        app_game_confirm(game);
    }

    app_game_snapshot_t end = app_game_read(game);
    assert(end.phase == APP_DICE_PHASE_SUMMARY);
    assert(end.sfx == APP_DICE_SFX_WINNER);
    assert(end.highest_roll >= 1U && end.highest_roll <= 6U);
    assert(end.winner_mask != 0U && end.winner_count >= 1U);

    uint8_t expected_max = 0U;
    for (int i = 0; i < 6; ++i) {
        assert(end.player_rolls[i] >= 1U && end.player_rolls[i] <= 6U);
        if (end.player_rolls[i] > expected_max) {
            expected_max = end.player_rolls[i];
        }
    }
    assert(end.highest_roll == expected_max);
    for (int i = 0; i < 6; ++i) {
        bool is_win = ((end.winner_mask >> i) & 1U) != 0U;
        assert(is_win == (end.player_rolls[i] == expected_max));
    }

    /* Language toggle persists across play-again */
    assert(end.lang == APP_DICE_LANG_KO);
    app_game_toggle_lang(game);
    assert(app_game_read(game).lang == APP_DICE_LANG_EN);
    app_game_confirm(game);
    assert(app_game_read(game).phase == APP_DICE_PHASE_READY);
    assert(app_game_read(game).lang == APP_DICE_LANG_EN);
    assert(strcmp(app_dice_sfx_name(APP_DICE_SFX_FACE_6), "face_6") == 0);

    app_game_destroy(&game);
    assert(game == NULL);
    printf("test_dice_game: ALL PASSED\n");
    return 0;
}
