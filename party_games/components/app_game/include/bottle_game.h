// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque 3D Pixel Cola Bottle Spin game model (logic-only, no rendering/platform deps). */
typedef struct bottle_game *bottle_game_handle_t;

typedef enum {
    APP_BOTTLE_LANG_KO = 0,
    APP_BOTTLE_LANG_EN = 1,
} app_bottle_lang_t;

typedef enum {
    APP_BOTTLE_PHASE_IDLE = 0,
    APP_BOTTLE_PHASE_SPINNING,
    APP_BOTTLE_PHASE_RESULT,
} app_bottle_phase_t;

typedef enum {
    APP_BOTTLE_SFX_NONE = 0,
    APP_BOTTLE_SFX_SELECT,
    APP_BOTTLE_SFX_SPIN_START,
    APP_BOTTLE_SFX_TICK_1,
    APP_BOTTLE_SFX_TICK_2,
    APP_BOTTLE_SFX_STOP,
    APP_BOTTLE_SFX_RESET,
} app_bottle_sfx_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} app_bottle_rect_t;

typedef struct {
    int32_t table_cx;
    int32_t table_cy;
    int32_t table_radius;
    app_bottle_rect_t spin_button;
    app_bottle_rect_t home_button;
    app_bottle_rect_t reset_button;
    app_bottle_rect_t lang_button;
} app_bottle_layout_t;

typedef struct {
    uint32_t tick;
    uint32_t phase_ticks;
    app_bottle_lang_t lang;
    app_bottle_phase_t phase;
    bool paused;

    /* Bottle angle in radians: 0 = 12 o'clock (top), +PI/2 = 3 o'clock (right),
     * +PI = 6 o'clock (bottom), +3*PI/2 = 9 o'clock (left). */
    float angle_rad;
    float angular_vel;       /* rad/tick (+CW, -CCW) */
    float roll_rad;          /* Bottle self-roll around its lengthwise axis for 3D gleam */
    float speed_norm;        /* 0.0..1.0 normalized current spin intensity */

    uint16_t angle_deg;      /* 0..359 */
    uint8_t clock_hour;      /* 1..12 (12 = top, 3 = right, 6 = bottom, 9 = left) */
    uint16_t spin_count;
    uint32_t result_seq;

    bool dragging_bottle;
    bool spin_pressed;
    bool home_pressed;
    bool reset_pressed;
    bool lang_pressed;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;

    app_bottle_sfx_t sfx;
    uint32_t sfx_serial;

    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint8_t haptic_2nd_strength;
    uint16_t haptic_gap_ms;
    uint16_t haptic_2nd_ms;
    uint32_t haptic_serial;
} bottle_snapshot_t;

app_bottle_layout_t app_bottle_compute_layout(uint16_t width, uint16_t height);

bottle_game_handle_t bottle_game_create(uint16_t width, uint16_t height, uint32_t seed);
void bottle_game_destroy(bottle_game_handle_t *handle);

void bottle_game_reset(bottle_game_handle_t game);
void bottle_game_set_lang(bottle_game_handle_t game, app_bottle_lang_t lang, bool silent);
void bottle_game_toggle_lang(bottle_game_handle_t game);
void bottle_game_set_paused(bottle_game_handle_t game, bool paused);

void bottle_game_spin(bottle_game_handle_t game, float dir_hint, float power_hint);
void bottle_game_stop_spin(bottle_game_handle_t game);
void bottle_game_confirm(bottle_game_handle_t game);
void bottle_game_clear_pointer(bottle_game_handle_t game);
bool bottle_game_consume_home_request(bottle_game_handle_t game);

void bottle_game_set_pointer(bottle_game_handle_t game, int32_t x, int32_t y, bool pressed);
void bottle_game_update(bottle_game_handle_t game);
bottle_snapshot_t bottle_game_read(bottle_game_handle_t game);

#ifdef __cplusplus
}
#endif
