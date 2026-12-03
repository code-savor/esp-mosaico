// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdlib.h>
#include "include/app_game.h"

#define PARTY_SFX_HOLD_TICKS 4U

struct app_game {
    app_game_config_t config;
    app_party_home_layout_t home_layout;
    app_game_snapshot_t state;
    cam_rps_game_handle_t cam_rps;
    bottle_game_handle_t bottle;
    rps_game_handle_t rps;
    dice_game_handle_t dice;

    uint32_t last_cam_rps_sfx_serial;
    uint32_t last_cam_rps_haptic_serial;
    uint32_t last_bottle_sfx_serial;
    uint32_t last_bottle_haptic_serial;
    uint32_t last_rps_sfx_serial;
    uint32_t last_rps_haptic_serial;
    uint32_t last_dice_sfx_serial;
    uint32_t last_dice_haptic_serial;
    uint8_t sfx_hold;
    bool was_pointer_down;
};

static bool point_in_rect(int32_t x, int32_t y, app_party_rect_t r)
{
    return x >= r.x && x < (r.x + r.width) && y >= r.y && y < (r.y + r.height);
}

static void emit_sfx(app_game_handle_t game, app_party_sfx_t sfx)
{
    if (!game || sfx == APP_PARTY_SFX_NONE) {
        return;
    }
    game->state.sfx = sfx;
    game->sfx_hold = PARTY_SFX_HOLD_TICKS;
    ++game->state.sfx_serial;
}

static void emit_haptic(app_game_handle_t game, uint8_t s1, uint16_t ms1,
                        uint16_t gap_ms, uint8_t s2, uint16_t ms2)
{
    if (!game || s1 == 0U || ms1 == 0U) {
        return;
    }
    game->state.haptic_strength = s1 > 100U ? 100U : s1;
    game->state.haptic_ms = ms1;
    game->state.haptic_gap_ms = gap_ms;
    game->state.haptic_2nd_strength = s2 > 100U ? 100U : s2;
    game->state.haptic_2nd_ms = ms2;
    ++game->state.haptic_serial;
}

static app_party_sfx_t map_rps_sfx(app_rps_sfx_t sfx)
{
    switch (sfx) {
    case APP_RPS_SFX_SELECT:      return APP_PARTY_SFX_SELECT;
    case APP_RPS_SFX_COUNTDOWN_1: return APP_PARTY_SFX_COUNTDOWN_1;
    case APP_RPS_SFX_COUNTDOWN_2: return APP_PARTY_SFX_COUNTDOWN_2;
    case APP_RPS_SFX_COUNTDOWN_3: return APP_PARTY_SFX_COUNTDOWN_3;
    case APP_RPS_SFX_WIN:         return APP_PARTY_SFX_WIN;
    case APP_RPS_SFX_LOSE:        return APP_PARTY_SFX_LOSE;
    case APP_RPS_SFX_DRAW:        return APP_PARTY_SFX_DRAW;
    case APP_RPS_SFX_MATCH_WIN:   return APP_PARTY_SFX_MATCH_WIN;
    case APP_RPS_SFX_MATCH_LOSE:  return APP_PARTY_SFX_MATCH_LOSE;
    case APP_RPS_SFX_RESET:       return APP_PARTY_SFX_RESET;
    default:                      return APP_PARTY_SFX_NONE;
    }
}

static app_party_sfx_t map_dice_sfx(app_dice_sfx_t sfx)
{
    switch (sfx) {
    case APP_DICE_SFX_SELECT:  return APP_PARTY_SFX_SELECT;
    case APP_DICE_SFX_SHAKE_1: return APP_PARTY_SFX_SHAKE_1;
    case APP_DICE_SFX_SHAKE_2: return APP_PARTY_SFX_SHAKE_2;
    case APP_DICE_SFX_SHAKE_3: return APP_PARTY_SFX_SHAKE_3;
    case APP_DICE_SFX_ROLL_1:  return APP_PARTY_SFX_ROLL_1;
    case APP_DICE_SFX_ROLL_2:  return APP_PARTY_SFX_ROLL_2;
    case APP_DICE_SFX_LAND:    return APP_PARTY_SFX_LAND;
    case APP_DICE_SFX_FACE_1:  return APP_PARTY_SFX_FACE_1;
    case APP_DICE_SFX_FACE_2:  return APP_PARTY_SFX_FACE_2;
    case APP_DICE_SFX_FACE_3:  return APP_PARTY_SFX_FACE_3;
    case APP_DICE_SFX_FACE_4:  return APP_PARTY_SFX_FACE_4;
    case APP_DICE_SFX_FACE_5:  return APP_PARTY_SFX_FACE_5;
    case APP_DICE_SFX_FACE_6:  return APP_PARTY_SFX_FACE_6;
    case APP_DICE_SFX_WINNER:  return APP_PARTY_SFX_WINNER;
    default:                   return APP_PARTY_SFX_NONE;
    }
}

static app_party_sfx_t map_bottle_sfx(app_bottle_sfx_t sfx)
{
    switch (sfx) {
    case APP_BOTTLE_SFX_SELECT:     return APP_PARTY_SFX_SELECT;
    case APP_BOTTLE_SFX_SPIN_START: return APP_PARTY_SFX_SHAKE_1;
    case APP_BOTTLE_SFX_TICK_1:     return APP_PARTY_SFX_ROLL_1;
    case APP_BOTTLE_SFX_TICK_2:     return APP_PARTY_SFX_ROLL_2;
    case APP_BOTTLE_SFX_STOP:       return APP_PARTY_SFX_WINNER;
    case APP_BOTTLE_SFX_RESET:      return APP_PARTY_SFX_RESET;
    default:                        return APP_PARTY_SFX_NONE;
    }
}

static void sync_all_langs_silent(app_game_handle_t game, app_party_lang_t lang)
{
    app_rps_lang_t rlang = (lang == APP_PARTY_LANG_EN) ? APP_RPS_LANG_EN : APP_RPS_LANG_KO;
    app_bottle_lang_t blang = (lang == APP_PARTY_LANG_EN) ? APP_BOTTLE_LANG_EN : APP_BOTTLE_LANG_KO;
    app_dice_lang_t dlang = (lang == APP_PARTY_LANG_EN) ? APP_DICE_LANG_EN : APP_DICE_LANG_KO;
    cam_rps_game_set_lang(game->cam_rps, rlang, true);
    bottle_game_set_lang(game->bottle, blang, true);
    rps_game_set_lang(game->rps, rlang, true);
    dice_game_set_lang(game->dice, dlang, true);
}

static void sync_children_and_cues(app_game_handle_t game)
{
    cam_rps_snapshot_t cs = cam_rps_game_read(game->cam_rps);
    bottle_snapshot_t bs = bottle_game_read(game->bottle);
    rps_snapshot_t rs = rps_game_read(game->rps);
    dice_snapshot_t ds = dice_game_read(game->dice);

    /* Keep shared language synchronized if any child toggled it. */
    app_party_lang_t detected_lang = game->state.lang;
    if (game->state.mode == APP_PARTY_MODE_CAM_RPS) {
        detected_lang = (cs.lang == APP_RPS_LANG_EN) ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO;
    } else if (game->state.mode == APP_PARTY_MODE_BOTTLE) {
        detected_lang = (bs.lang == APP_BOTTLE_LANG_EN) ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO;
    } else if (game->state.mode == APP_PARTY_MODE_RPS) {
        detected_lang = (rs.lang == APP_RPS_LANG_EN) ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO;
    } else if (game->state.mode == APP_PARTY_MODE_DICE) {
        detected_lang = (ds.lang == APP_DICE_LANG_EN) ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO;
    }
    if (detected_lang != game->state.lang) {
        game->state.lang = detected_lang;
        sync_all_langs_silent(game, detected_lang);
        cs = cam_rps_game_read(game->cam_rps);
        bs = bottle_game_read(game->bottle);
        rs = rps_game_read(game->rps);
        ds = dice_game_read(game->dice);
    }

    if (cs.sfx_serial != game->last_cam_rps_sfx_serial) {
        game->last_cam_rps_sfx_serial = cs.sfx_serial;
        if (game->state.mode == APP_PARTY_MODE_CAM_RPS) {
            emit_sfx(game, map_rps_sfx(cs.sfx));
        }
    }
    if (cs.haptic_serial != game->last_cam_rps_haptic_serial) {
        game->last_cam_rps_haptic_serial = cs.haptic_serial;
        if (game->state.mode == APP_PARTY_MODE_CAM_RPS) {
            emit_haptic(game, cs.haptic_strength, cs.haptic_ms,
                        cs.haptic_gap_ms, cs.haptic_2nd_strength, cs.haptic_2nd_ms);
        }
    }

    if (bs.sfx_serial != game->last_bottle_sfx_serial) {
        game->last_bottle_sfx_serial = bs.sfx_serial;
        if (game->state.mode == APP_PARTY_MODE_BOTTLE) {
            emit_sfx(game, map_bottle_sfx(bs.sfx));
        }
    }
    if (bs.haptic_serial != game->last_bottle_haptic_serial) {
        game->last_bottle_haptic_serial = bs.haptic_serial;
        if (game->state.mode == APP_PARTY_MODE_BOTTLE) {
            emit_haptic(game, bs.haptic_strength, bs.haptic_ms,
                        bs.haptic_gap_ms, bs.haptic_2nd_strength, bs.haptic_2nd_ms);
        }
    }

    if (rs.sfx_serial != game->last_rps_sfx_serial) {
        game->last_rps_sfx_serial = rs.sfx_serial;
        if (game->state.mode == APP_PARTY_MODE_RPS) {
            emit_sfx(game, map_rps_sfx(rs.sfx));
        }
    }
    if (rs.haptic_serial != game->last_rps_haptic_serial) {
        game->last_rps_haptic_serial = rs.haptic_serial;
        if (game->state.mode == APP_PARTY_MODE_RPS) {
            emit_haptic(game, rs.haptic_strength, rs.haptic_ms,
                        rs.haptic_gap_ms, rs.haptic_2nd_strength, rs.haptic_2nd_ms);
        }
    }

    if (ds.sfx_serial != game->last_dice_sfx_serial) {
        game->last_dice_sfx_serial = ds.sfx_serial;
        if (game->state.mode == APP_PARTY_MODE_DICE) {
            emit_sfx(game, map_dice_sfx(ds.sfx));
        }
    }
    if (ds.haptic_serial != game->last_dice_haptic_serial) {
        game->last_dice_haptic_serial = ds.haptic_serial;
        if (game->state.mode == APP_PARTY_MODE_DICE) {
            emit_haptic(game, ds.haptic_strength, ds.haptic_ms,
                        ds.haptic_gap_ms, ds.haptic_2nd_strength, ds.haptic_2nd_ms);
        }
    }

    if (cam_rps_game_consume_home_request(game->cam_rps) ||
        bottle_game_consume_home_request(game->bottle) ||
        rps_game_consume_home_request(game->rps) ||
        dice_game_consume_home_request(game->dice)) {
        app_game_enter_home(game);
        cs = cam_rps_game_read(game->cam_rps);
        bs = bottle_game_read(game->bottle);
        rs = rps_game_read(game->rps);
        ds = dice_game_read(game->dice);
    }

    game->state.cam_rps = cs;
    game->state.bottle = bs;
    game->state.rps = rs;
    game->state.dice = ds;
}

app_party_home_layout_t app_party_compute_home_layout(uint16_t width, uint16_t height)
{
    int32_t w = (int32_t)width;
    int32_t h = (int32_t)height;
    int32_t margin_x = (w * 26) / 480;
    int32_t gap = (w * 16) / 480;
    int32_t full_w = w - 2 * margin_x;
    int32_t half_w = (full_w - gap) / 2;
    int32_t row1_y = (h * 84) / 480;
    int32_t row2_y = (h * 258) / 480;
    int32_t card_h = (h * 162) / 480;

    int32_t lang_w = (w * 132) / 480;
    int32_t lang_h = (h * 28) / 480;

    app_party_home_layout_t layout = {
        .cam_rps_card = {
            .x = margin_x,
            .y = row1_y,
            .width = half_w,
            .height = card_h,
        },
        .bottle_card = {
            .x = margin_x + half_w + gap,
            .y = row1_y,
            .width = half_w,
            .height = card_h,
        },
        .rps_card = {
            .x = margin_x,
            .y = row2_y,
            .width = half_w,
            .height = card_h,
        },
        .dice_card = {
            .x = margin_x + half_w + gap,
            .y = row2_y,
            .width = half_w,
            .height = card_h,
        },
        .lang_button = {
            .x = (w - lang_w) / 2,
            .y = (h * 432) / 480,
            .width = lang_w,
            .height = lang_h,
        },
    };
    return layout;
}

const char *app_party_sfx_name(app_party_sfx_t sfx)
{
    switch (sfx) {
    case APP_PARTY_SFX_SELECT:      return "select";
    case APP_PARTY_SFX_COUNTDOWN_1: return "countdown_1";
    case APP_PARTY_SFX_COUNTDOWN_2: return "countdown_2";
    case APP_PARTY_SFX_COUNTDOWN_3: return "countdown_3";
    case APP_PARTY_SFX_WIN:         return "win";
    case APP_PARTY_SFX_LOSE:        return "lose";
    case APP_PARTY_SFX_DRAW:        return "draw";
    case APP_PARTY_SFX_MATCH_WIN:   return "match_win";
    case APP_PARTY_SFX_MATCH_LOSE:  return "match_lose";
    case APP_PARTY_SFX_RESET:       return "reset";
    case APP_PARTY_SFX_SHAKE_1:     return "shake_1";
    case APP_PARTY_SFX_SHAKE_2:     return "shake_2";
    case APP_PARTY_SFX_SHAKE_3:     return "shake_3";
    case APP_PARTY_SFX_ROLL_1:      return "roll_1";
    case APP_PARTY_SFX_ROLL_2:      return "roll_2";
    case APP_PARTY_SFX_LAND:        return "land";
    case APP_PARTY_SFX_FACE_1:      return "face_1";
    case APP_PARTY_SFX_FACE_2:      return "face_2";
    case APP_PARTY_SFX_FACE_3:      return "face_3";
    case APP_PARTY_SFX_FACE_4:      return "face_4";
    case APP_PARTY_SFX_FACE_5:      return "face_5";
    case APP_PARTY_SFX_FACE_6:      return "face_6";
    case APP_PARTY_SFX_WINNER:      return "winner";
    default:                        return "";
    }
}

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle)
{
    if (!out_handle) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    *out_handle = NULL;
    if (!config || !config->width || !config->height) {
        return APP_GAME_INVALID_ARGUMENT;
    }

    app_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return APP_GAME_NO_MEMORY;
    }
    game->cam_rps = cam_rps_game_create(config->width, config->height, config->seed ? config->seed ^ 0x5A5AU : 0U);
    game->bottle = bottle_game_create(config->width, config->height, config->seed ? config->seed ^ 0x3C3CU : 0U);
    game->rps = rps_game_create(config->width, config->height, config->seed);
    game->dice = dice_game_create(config->width, config->height, config->seed ? config->seed ^ 0xA5A5U : 0U);
    if (!game->cam_rps || !game->bottle || !game->rps || !game->dice) {
        cam_rps_game_destroy(&game->cam_rps);
        bottle_game_destroy(&game->bottle);
        rps_game_destroy(&game->rps);
        dice_game_destroy(&game->dice);
        free(game);
        return APP_GAME_NO_MEMORY;
    }

    game->config = *config;
    game->home_layout = app_party_compute_home_layout(config->width, config->height);
    game->state.lang = APP_PARTY_LANG_KO;
    game->state.mode = APP_PARTY_MODE_HOME;
    game->state.home_focus = 0U;
    game->state.home_rot_x = 0.45f;
    game->state.home_rot_y = 0.65f;
    game->state.home_rot_z = 0.15f;
    game->state.cam_rps = cam_rps_game_read(game->cam_rps);
    game->state.bottle = bottle_game_read(game->bottle);
    game->state.rps = rps_game_read(game->rps);
    game->state.dice = dice_game_read(game->dice);
    game->last_cam_rps_sfx_serial = game->state.cam_rps.sfx_serial;
    game->last_cam_rps_haptic_serial = game->state.cam_rps.haptic_serial;
    game->last_bottle_sfx_serial = game->state.bottle.sfx_serial;
    game->last_bottle_haptic_serial = game->state.bottle.haptic_serial;
    game->last_rps_sfx_serial = game->state.rps.sfx_serial;
    game->last_rps_haptic_serial = game->state.rps.haptic_serial;
    game->last_dice_sfx_serial = game->state.dice.sfx_serial;
    game->last_dice_haptic_serial = game->state.dice.haptic_serial;
    *out_handle = game;
    return APP_GAME_OK;
}

void app_game_destroy(app_game_handle_t *handle)
{
    if (!handle || !*handle) {
        return;
    }
    app_game_handle_t game = *handle;
    cam_rps_game_destroy(&game->cam_rps);
    bottle_game_destroy(&game->bottle);
    rps_game_destroy(&game->rps);
    dice_game_destroy(&game->dice);
    free(game);
    *handle = NULL;
}

void app_game_reset(app_game_handle_t handle)
{
    if (!handle) {
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_CAM_RPS) {
        cam_rps_game_reset(handle->cam_rps);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_game_reset(handle->bottle);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_RPS) {
        rps_game_reset(handle->rps);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_DICE) {
        dice_game_reset(handle->dice);
        sync_children_and_cues(handle);
    } else {
        cam_rps_game_reset(handle->cam_rps);
        bottle_game_reset(handle->bottle);
        rps_game_reset(handle->rps);
        dice_game_reset(handle->dice);
        handle->state.home_focus = 0U;
        handle->state.home_cam_rps_pressed = false;
        handle->state.home_bottle_pressed = false;
        handle->state.home_rps_pressed = false;
        handle->state.home_dice_pressed = false;
        handle->state.home_lang_pressed = false;
        handle->was_pointer_down = false;
        handle->state.cam_rps = cam_rps_game_read(handle->cam_rps);
        handle->state.bottle = bottle_game_read(handle->bottle);
        handle->state.rps = rps_game_read(handle->rps);
        handle->state.dice = dice_game_read(handle->dice);
        handle->last_cam_rps_sfx_serial = handle->state.cam_rps.sfx_serial;
        handle->last_cam_rps_haptic_serial = handle->state.cam_rps.haptic_serial;
        handle->last_bottle_sfx_serial = handle->state.bottle.sfx_serial;
        handle->last_bottle_haptic_serial = handle->state.bottle.haptic_serial;
        handle->last_rps_sfx_serial = handle->state.rps.sfx_serial;
        handle->last_rps_haptic_serial = handle->state.rps.haptic_serial;
        handle->last_dice_sfx_serial = handle->state.dice.sfx_serial;
        handle->last_dice_haptic_serial = handle->state.dice.haptic_serial;
        emit_sfx(handle, APP_PARTY_SFX_RESET);
        emit_haptic(handle, 30U, 15U, 0U, 0U, 0U);
    }
}

void app_game_enter_home(app_game_handle_t handle)
{
    if (!handle) {
        return;
    }
    cam_rps_game_clear_pointer(handle->cam_rps);
    cam_rps_game_cancel_round(handle->cam_rps);
    bottle_game_clear_pointer(handle->bottle);
    bottle_game_stop_spin(handle->bottle);
    rps_game_clear_pointer(handle->rps);
    dice_game_clear_pointer(handle->dice);
    dice_game_set_sim_shake(handle->dice, false);
    handle->state.mode = APP_PARTY_MODE_HOME;
    handle->state.home_cam_rps_pressed = false;
    handle->state.home_bottle_pressed = false;
    handle->state.home_rps_pressed = false;
    handle->state.home_dice_pressed = false;
    handle->state.home_lang_pressed = false;
    handle->was_pointer_down = false;
    emit_sfx(handle, APP_PARTY_SFX_SELECT);
    emit_haptic(handle, 32U, 15U, 0U, 0U, 0U);
}

void app_game_launch_mode(app_game_handle_t handle, app_party_mode_t mode)
{
    if (!handle || handle->state.paused) {
        return;
    }
    if (mode == APP_PARTY_MODE_HOME) {
        app_game_enter_home(handle);
        return;
    }
    handle->was_pointer_down = false;
    handle->state.home_cam_rps_pressed = false;
    handle->state.home_bottle_pressed = false;
    handle->state.home_rps_pressed = false;
    handle->state.home_dice_pressed = false;
    handle->state.home_lang_pressed = false;
    sync_all_langs_silent(handle, handle->state.lang);

    if (mode == APP_PARTY_MODE_CAM_RPS) {
        handle->state.mode = APP_PARTY_MODE_CAM_RPS;
        handle->state.home_focus = 0U;
        cam_rps_game_clear_pointer(handle->cam_rps);
    } else if (mode == APP_PARTY_MODE_BOTTLE) {
        handle->state.mode = APP_PARTY_MODE_BOTTLE;
        handle->state.home_focus = 1U;
        bottle_game_clear_pointer(handle->bottle);
    } else if (mode == APP_PARTY_MODE_RPS) {
        handle->state.mode = APP_PARTY_MODE_RPS;
        handle->state.home_focus = 2U;
        rps_game_clear_pointer(handle->rps);
    } else if (mode == APP_PARTY_MODE_DICE) {
        handle->state.mode = APP_PARTY_MODE_DICE;
        handle->state.home_focus = 3U;
        dice_game_clear_pointer(handle->dice);
    }
    emit_sfx(handle, APP_PARTY_SFX_SELECT);
    emit_haptic(handle, 40U, 18U, 0U, 0U, 0U);
    sync_children_and_cues(handle);
}

void app_game_set_lang(app_game_handle_t handle, app_party_lang_t lang)
{
    if (!handle) {
        return;
    }
    app_party_lang_t target = (lang == APP_PARTY_LANG_EN) ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO;
    if (handle->state.lang != target) {
        handle->state.lang = target;
        sync_all_langs_silent(handle, target);
        emit_sfx(handle, APP_PARTY_SFX_SELECT);
        emit_haptic(handle, 25U, 12U, 0U, 0U, 0U);
        sync_children_and_cues(handle);
    }
}

void app_game_toggle_lang(app_game_handle_t handle)
{
    if (!handle) {
        return;
    }
    app_game_set_lang(handle, handle->state.lang == APP_PARTY_LANG_KO ? APP_PARTY_LANG_EN : APP_PARTY_LANG_KO);
}

void app_game_set_paused(app_game_handle_t handle, bool paused)
{
    if (!handle) {
        return;
    }
    handle->state.paused = paused;
    cam_rps_game_set_paused(handle->cam_rps, paused);
    bottle_game_set_paused(handle->bottle, paused);
    rps_game_set_paused(handle->rps, paused);
    dice_game_set_paused(handle->dice, paused);
    sync_children_and_cues(handle);
}

void app_game_move_left_right(app_game_handle_t handle, int32_t delta)
{
    if (!handle || handle->state.paused || delta == 0) {
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_HOME) {
        int32_t next = ((int32_t)handle->state.home_focus + delta) % 4;
        if (next < 0) next += 4;
        handle->state.home_focus = (uint8_t)next;
        emit_sfx(handle, APP_PARTY_SFX_SELECT);
        emit_haptic(handle, 24U, 12U, 0U, 0U, 0U);
    } else if (handle->state.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_game_spin(handle->bottle, delta > 0 ? 1.0f : -1.0f, 0.72f);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_RPS) {
        rps_game_move_focus(handle->rps, delta);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_DICE) {
        dice_game_adjust_players(handle->dice, delta);
        sync_children_and_cues(handle);
    }
}

void app_game_confirm(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_HOME) {
        app_party_mode_t m = APP_PARTY_MODE_CAM_RPS;
        if (handle->state.home_focus == 1U) m = APP_PARTY_MODE_BOTTLE;
        else if (handle->state.home_focus == 2U) m = APP_PARTY_MODE_RPS;
        else if (handle->state.home_focus == 3U) m = APP_PARTY_MODE_DICE;
        app_game_launch_mode(handle, m);
    } else if (handle->state.mode == APP_PARTY_MODE_CAM_RPS) {
        cam_rps_game_confirm(handle->cam_rps);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_game_confirm(handle->bottle);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_RPS) {
        rps_game_confirm(handle->rps);
        sync_children_and_cues(handle);
    } else if (handle->state.mode == APP_PARTY_MODE_DICE) {
        dice_game_confirm(handle->dice);
        sync_children_and_cues(handle);
    }
}

void app_game_set_imu(app_game_handle_t handle, float ax, float ay, float az)
{
    if (!handle) {
        return;
    }
    dice_game_set_imu(handle->dice, ax, ay, az);
}

void app_game_set_sim_shake(app_game_handle_t handle, bool held)
{
    if (!handle || (handle->state.paused && held)) {
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_DICE || !held) {
        dice_game_set_sim_shake(handle->dice, held);
        sync_children_and_cues(handle);
    }
}

void app_game_set_cam_vision(app_game_handle_t handle, const cam_vision_reading_t *reading)
{
    if (!handle || !reading) {
        return;
    }
    cam_rps_game_set_vision(handle->cam_rps, reading);
    handle->state.cam_rps = cam_rps_game_read(handle->cam_rps);
}

void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed)
{
    if (!handle) {
        return;
    }
    int32_t cx = x < 0 ? 0 : (x >= handle->config.width ? handle->config.width - 1 : x);
    int32_t cy = y < 0 ? 0 : (y >= handle->config.height ? handle->config.height - 1 : y);
    handle->state.pointer_x = cx;
    handle->state.pointer_y = cy;
    handle->state.pointer_down = pressed;

    if (handle->state.mode == APP_PARTY_MODE_CAM_RPS) {
        cam_rps_game_set_pointer(handle->cam_rps, cx, cy, pressed);
        sync_children_and_cues(handle);
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_game_set_pointer(handle->bottle, cx, cy, pressed);
        sync_children_and_cues(handle);
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_RPS) {
        rps_game_set_pointer(handle->rps, cx, cy, pressed);
        sync_children_and_cues(handle);
        return;
    }
    if (handle->state.mode == APP_PARTY_MODE_DICE) {
        dice_game_set_pointer(handle->dice, cx, cy, pressed);
        sync_children_and_cues(handle);
        return;
    }

    bool just_pressed = pressed && !handle->was_pointer_down;
    bool just_released = !pressed && handle->was_pointer_down;
    handle->was_pointer_down = pressed;

    if (handle->state.paused) {
        if (!pressed) {
            handle->state.home_cam_rps_pressed = false;
            handle->state.home_bottle_pressed = false;
            handle->state.home_rps_pressed = false;
            handle->state.home_dice_pressed = false;
            handle->state.home_lang_pressed = false;
        }
        return;
    }

    if (just_pressed) {
        handle->state.home_cam_rps_pressed = point_in_rect(cx, cy, handle->home_layout.cam_rps_card);
        handle->state.home_bottle_pressed = point_in_rect(cx, cy, handle->home_layout.bottle_card);
        handle->state.home_rps_pressed = point_in_rect(cx, cy, handle->home_layout.rps_card);
        handle->state.home_dice_pressed = point_in_rect(cx, cy, handle->home_layout.dice_card);
        handle->state.home_lang_pressed = point_in_rect(cx, cy, handle->home_layout.lang_button);
        if (handle->state.home_cam_rps_pressed) handle->state.home_focus = 0U;
        else if (handle->state.home_bottle_pressed) handle->state.home_focus = 1U;
        else if (handle->state.home_rps_pressed) handle->state.home_focus = 2U;
        else if (handle->state.home_dice_pressed) handle->state.home_focus = 3U;
    } else if (just_released) {
        bool prev_cam = handle->state.home_cam_rps_pressed;
        bool prev_bottle = handle->state.home_bottle_pressed;
        bool prev_rps = handle->state.home_rps_pressed;
        bool prev_dice = handle->state.home_dice_pressed;
        bool prev_lang = handle->state.home_lang_pressed;
        handle->state.home_cam_rps_pressed = false;
        handle->state.home_bottle_pressed = false;
        handle->state.home_rps_pressed = false;
        handle->state.home_dice_pressed = false;
        handle->state.home_lang_pressed = false;

        if (prev_lang && point_in_rect(cx, cy, handle->home_layout.lang_button)) {
            app_game_toggle_lang(handle);
        } else if (prev_cam && point_in_rect(cx, cy, handle->home_layout.cam_rps_card)) {
            app_game_launch_mode(handle, APP_PARTY_MODE_CAM_RPS);
        } else if (prev_bottle && point_in_rect(cx, cy, handle->home_layout.bottle_card)) {
            app_game_launch_mode(handle, APP_PARTY_MODE_BOTTLE);
        } else if (prev_rps && point_in_rect(cx, cy, handle->home_layout.rps_card)) {
            app_game_launch_mode(handle, APP_PARTY_MODE_RPS);
        } else if (prev_dice && point_in_rect(cx, cy, handle->home_layout.dice_card)) {
            app_game_launch_mode(handle, APP_PARTY_MODE_DICE);
        }
    }
}

void app_game_update(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    ++handle->state.tick;

    if (handle->sfx_hold > 0U) {
        --handle->sfx_hold;
        if (handle->sfx_hold == 0U) {
            handle->state.sfx = APP_PARTY_SFX_NONE;
        }
    }

    if (handle->state.mode == APP_PARTY_MODE_HOME) {
        handle->state.home_rot_x += 0.022f;
        handle->state.home_rot_y += 0.034f;
        handle->state.home_rot_z += 0.010f;
        handle->state.home_bounce = 0.14f + 0.08f * sinf((float)handle->state.tick * 0.09f);
    } else if (handle->state.mode == APP_PARTY_MODE_CAM_RPS) {
        cam_rps_game_update(handle->cam_rps);
    } else if (handle->state.mode == APP_PARTY_MODE_BOTTLE) {
        bottle_game_update(handle->bottle);
    } else if (handle->state.mode == APP_PARTY_MODE_RPS) {
        rps_game_update(handle->rps);
    } else if (handle->state.mode == APP_PARTY_MODE_DICE) {
        dice_game_update(handle->dice);
    }
    sync_children_and_cues(handle);
}

app_game_snapshot_t app_game_read(app_game_handle_t handle)
{
    return handle ? handle->state : (app_game_snapshot_t) {
        0
    };
}
