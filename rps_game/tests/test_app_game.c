// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../components/app_game/include/app_game.h"

static void test_rules(void)
{
    assert(app_rps_evaluate(APP_RPS_ROCK, APP_RPS_SCISSORS) == APP_RPS_OUTCOME_PLAYER_WIN);
    assert(app_rps_evaluate(APP_RPS_PAPER, APP_RPS_ROCK) == APP_RPS_OUTCOME_PLAYER_WIN);
    assert(app_rps_evaluate(APP_RPS_SCISSORS, APP_RPS_PAPER) == APP_RPS_OUTCOME_PLAYER_WIN);

    assert(app_rps_evaluate(APP_RPS_SCISSORS, APP_RPS_ROCK) == APP_RPS_OUTCOME_CPU_WIN);
    assert(app_rps_evaluate(APP_RPS_ROCK, APP_RPS_PAPER) == APP_RPS_OUTCOME_CPU_WIN);
    assert(app_rps_evaluate(APP_RPS_PAPER, APP_RPS_SCISSORS) == APP_RPS_OUTCOME_CPU_WIN);

    assert(app_rps_evaluate(APP_RPS_ROCK, APP_RPS_ROCK) == APP_RPS_OUTCOME_DRAW);
    assert(app_rps_evaluate(APP_RPS_PAPER, APP_RPS_PAPER) == APP_RPS_OUTCOME_DRAW);
    assert(app_rps_evaluate(APP_RPS_SCISSORS, APP_RPS_SCISSORS) == APP_RPS_OUTCOME_DRAW);
    assert(app_rps_evaluate(APP_RPS_NONE, APP_RPS_ROCK) == APP_RPS_OUTCOME_NONE);

    assert(strcmp(app_rps_sfx_name(APP_RPS_SFX_WIN), "win") == 0);
    assert(strcmp(app_rps_sfx_name(APP_RPS_SFX_COUNTDOWN_3), "countdown_3") == 0);
    assert(strcmp(app_rps_sfx_name(APP_RPS_SFX_NONE), "") == 0);
}

static void test_lifecycle_lang_sfx_and_match_flow(void)
{
    app_game_handle_t game = NULL;
    assert(app_game_create(NULL, &game) == APP_GAME_INVALID_ARGUMENT);
    assert(game == NULL);

    app_game_config_t cfg = {480, 480, 0x12345678U};
    assert(app_game_create(&cfg, &game) == APP_GAME_OK);
    assert(game != NULL);

    app_rps_layout_t layout = app_rps_compute_layout(480, 480);
    app_game_snapshot_t s = app_game_read(game);
    assert(s.phase == APP_RPS_PHASE_CHOOSE);
    assert(s.lang == APP_RPS_LANG_KO);
    assert(s.sfx == APP_RPS_SFX_NONE);

    /* Tap language toggle button switches KO -> EN and emits select SFX */
    int32_t lx = layout.lang_button.x + layout.lang_button.width / 2;
    int32_t ly = layout.lang_button.y + layout.lang_button.height / 2;
    app_game_set_pointer(game, lx, ly, true);
    app_game_set_pointer(game, lx, ly, false);
    s = app_game_read(game);
    assert(s.lang == APP_RPS_LANG_EN);
    assert(s.sfx == APP_RPS_SFX_SELECT);

    /* SFX clears after hold ticks */
    for (int i = 0; i < APP_RPS_SFX_HOLD_TICKS; ++i) {
        app_game_update(game);
    }
    assert(app_game_read(game).sfx == APP_RPS_SFX_NONE);

    /* Toggle back to KO */
    app_game_toggle_lang(game);
    assert(app_game_read(game).lang == APP_RPS_LANG_KO);

    /* Keyboard navigation wraps and emits select SFX */
    app_game_move_focus(game, 1);
    assert(app_game_read(game).focused_choice == APP_RPS_PAPER);
    assert(app_game_read(game).sfx == APP_RPS_SFX_SELECT);
    app_game_move_focus(game, -1);
    assert(app_game_read(game).focused_choice == APP_RPS_ROCK);

    /* Play full match and verify countdown + reveal + match-over SFX */
    int guard = 0;
    while (app_game_read(game).phase != APP_RPS_PHASE_MATCH_OVER && guard < 200) {
        ++guard;
        int idx = guard % 3;
        int32_t cx = layout.choice_cards[idx].x + layout.choice_cards[idx].width / 2;
        int32_t cy = layout.choice_cards[idx].y + layout.choice_cards[idx].height / 2;
        app_game_set_pointer(game, cx, cy, true);
        app_game_set_pointer(game, cx, cy, false);
        assert(app_game_read(game).phase == APP_RPS_PHASE_SHOOT);
        assert(app_game_read(game).sfx == APP_RPS_SFX_COUNTDOWN_1);

        for (int i = 0; i < 9; ++i) {
            app_game_update(game);
        }
        assert(app_game_read(game).sfx == APP_RPS_SFX_COUNTDOWN_2);
        for (int i = 0; i < 9; ++i) {
            app_game_update(game);
        }
        assert(app_game_read(game).sfx == APP_RPS_SFX_COUNTDOWN_3);
        for (int i = 0; i < 9; ++i) {
            app_game_update(game);
        }
        s = app_game_read(game);
        assert(s.phase == APP_RPS_PHASE_REVEAL);
        assert(s.sfx == APP_RPS_SFX_WIN || s.sfx == APP_RPS_SFX_LOSE || s.sfx == APP_RPS_SFX_DRAW);

        for (int i = 0; i < APP_RPS_REVEAL_TICKS; ++i) {
            app_game_update(game);
        }
    }
    s = app_game_read(game);
    assert(s.phase == APP_RPS_PHASE_MATCH_OVER);
    assert(s.sfx == APP_RPS_SFX_MATCH_WIN || s.sfx == APP_RPS_SFX_MATCH_LOSE);

    /* Language persists across PLAY AGAIN and RESET */
    app_game_set_lang(game, APP_RPS_LANG_EN);
    int32_t pa_x = layout.play_again_button.x + layout.play_again_button.width / 2;
    int32_t pa_y = layout.play_again_button.y + layout.play_again_button.height / 2;
    app_game_set_pointer(game, pa_x, pa_y, true);
    app_game_set_pointer(game, pa_x, pa_y, false);
    assert(app_game_read(game).lang == APP_RPS_LANG_EN);
    assert(app_game_read(game).sfx == APP_RPS_SFX_RESET);

    int32_t rst_x = layout.reset_button.x + layout.reset_button.width / 2;
    int32_t rst_y = layout.reset_button.y + layout.reset_button.height / 2;
    app_game_set_pointer(game, rst_x, rst_y, true);
    app_game_set_pointer(game, rst_x, rst_y, false);
    s = app_game_read(game);
    assert(s.lang == APP_RPS_LANG_EN);
    assert(s.match_wins == 0U && s.match_losses == 0U && s.best_streak == 0U);
    assert(s.sfx == APP_RPS_SFX_RESET);

    app_game_destroy(&game);
    assert(game == NULL);
}

int main(void)
{
    test_rules();
    test_lifecycle_lang_sfx_and_match_flow();
    printf("test_app_game: ALL PASSED\n");
    return 0;
}
