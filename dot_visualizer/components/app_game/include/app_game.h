// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VIZ_BAND_COUNT 12
#define VIZ_MAX_CUBES 8
#define VIZ_FFT_SIZE 256

/** Opaque 3D Dot Audio Visualizer model (logic & DSP only, no platform/rendering deps). */
typedef struct app_game *app_game_handle_t;

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    VIZ_MODE_DOT_3D = 0,
    VIZ_MODE_ANALOG_VU,
    VIZ_MODE_RADIAL_DOT,
    VIZ_MODE_COUNT,
} viz_mode_t;

typedef enum {
    VIZ_THEME_VU_METER = 0,
    VIZ_THEME_RAINBOW,
    VIZ_THEME_CYBERPUNK,
    VIZ_THEME_RETRO_GREEN,
    VIZ_THEME_SUNSET,
    VIZ_THEME_COUNT,
} viz_theme_t;

typedef enum {
    VIZ_VU_LAMP_AMBER = 0,
    VIZ_VU_LAMP_BLUE,
    VIZ_VU_LAMP_IVORY,
    VIZ_VU_LAMP_COUNT,
} viz_vu_lamp_t;

typedef enum {
    VIZ_RADIAL_SPECTRUM = 0, /* Red-Orange core -> Vivid Green -> Electric Blue (reference match) */
    VIZ_RADIAL_CYBER,        /* Warm Pink core -> Magenta -> Neon Cyan */
    VIZ_RADIAL_SOLAR,        /* Gold core -> Amber Orange -> Deep Crimson */
    VIZ_RADIAL_AURORA,       /* Ice White core -> Emerald Mint -> Deep Cobalt */
    VIZ_RADIAL_COUNT,
} viz_radial_palette_t;

typedef enum {
    VIZ_SOURCE_MIC = 0,
    VIZ_SOURCE_DEMO = 1,
} viz_source_t;

typedef enum {
    VIZ_HUD_NONE = 0,
    VIZ_HUD_THEME,
    VIZ_HUD_GAIN,
    VIZ_HUD_SOURCE,
    VIZ_HUD_MODE,
    VIZ_HUD_VU_LAMP,
    VIZ_HUD_RADIAL_PAL,
} viz_hud_kind_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    bool default_demo_mode;
} app_game_config_t;

typedef struct {
    uint32_t tick;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pointer_down;
    bool paused;

    viz_mode_t mode;
    viz_theme_t theme;
    viz_vu_lamp_t vu_lamp;
    viz_radial_palette_t radial_palette;
    viz_source_t source;
    float gain; /* 0.50 .. 3.00 */

    /* Smoothed bar heights and floating peak-hold heights (0.0 .. 1.0) */
    float bands[VIZ_BAND_COUNT];
    float peaks[VIZ_BAND_COUNT];
    float rms_level;
    float bass_pulse;

    /* Analog VU meter damped spring needle (0.00=-20dB, ~0.66=0dB, 1.00=+4dB) */
    float vu_needle;
    float vu_peak;

    /* Horizontal slide transition offset in pixels (decays to 0) */
    float slide_offset;

    /* Subtle IMU parallax (-1.0 .. 1.0) */
    float tilt_x;
    float tilt_y;

    /* Live microphone status */
    bool mic_ready;
    uint32_t mic_frame_seq;

    /* Transient HUD overlay (auto-fades to 0 during normal viewing) */
    viz_hud_kind_t hud_kind;
    uint16_t hud_ticks;
    uint16_t hud_max_ticks;

    /* Tactile haptic cue */
    uint8_t haptic_strength;
    uint16_t haptic_ms;
    uint32_t haptic_serial;
} app_game_snapshot_t;

const char *viz_mode_name(viz_mode_t mode);
const char *viz_theme_name(viz_theme_t theme);
const char *viz_vu_lamp_name(viz_vu_lamp_t lamp);
const char *viz_radial_palette_name(viz_radial_palette_t pal);

/** Pure-C 256-point Radix-2 FFT mapping 16 kHz mono PCM samples to 12 log bands + RMS. */
void viz_compute_fft_bands(const int16_t *pcm_256, float out_bands[VIZ_BAND_COUNT], float *out_rms);

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);
void app_game_destroy(app_game_handle_t *handle);

void app_game_reset(app_game_handle_t handle);
void app_game_set_paused(app_game_handle_t handle, bool paused);

void app_game_switch_mode(app_game_handle_t handle, int delta);
void app_game_next_theme(app_game_handle_t handle);
void app_game_prev_theme(app_game_handle_t handle);
void app_game_next_vu_lamp(app_game_handle_t handle);
void app_game_next_radial_palette(app_game_handle_t handle);
void app_game_adjust_gain(app_game_handle_t handle, float delta);
void app_game_toggle_source(app_game_handle_t handle);

void app_game_set_mic_spectrum(app_game_handle_t handle, const float raw_bands[VIZ_BAND_COUNT],
                               float raw_rms, bool mic_ready, uint32_t frame_seq);
void app_game_set_imu(app_game_handle_t handle, float ax, float ay, float az);
void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);

void app_game_update(app_game_handle_t handle);
app_game_snapshot_t app_game_read(app_game_handle_t handle);

#ifdef __cplusplus
}
#endif
