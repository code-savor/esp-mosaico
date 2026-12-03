// SPDX-License-Identifier: Apache-2.0
#pragma once

#define GAME_NAME "rps_game"
#define GAME_TITLE "Rock Paper Scissors"

/* Viewport dimensions in pixels; fixed update frequency in Hz. */
enum { GAME_WIDTH = 480, GAME_HEIGHT = 480, GAME_TICK_HZ = 30 };

/* Host/device semantic action codes matching Raylib Lite Engine Host conventions. */
enum {
    GAME_ACTION_LEFT = 0,
    GAME_ACTION_RIGHT = 1,
    GAME_ACTION_CONFIRM = 2,
    GAME_ACTION_PAUSE = 3,
    GAME_ACTION_RESET = 4,
    GAME_ACTION_LANG = 6,
};
