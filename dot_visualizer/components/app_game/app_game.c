// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "include/app_game.h"

#define PI_F 3.14159265358979323846f
#define TWO_PI_F 6.28318530717958647692f

#define VIZ_HUD_DURATION_TICKS 54U
#define VIZ_LONG_PRESS_TICKS 20U
#define VIZ_SWIPE_THRESHOLD_PX 16
#define VIZ_HORIZ_LOCK_PX 20
#define VIZ_HORIZ_COMMIT_PX 44
#define VIZ_GAIN_MIN 0.50f
#define VIZ_GAIN_MAX 3.00f
#define VIZ_GAIN_DEFAULT 1.45f

typedef enum {
    VIZ_GESTURE_NONE = 0,
    VIZ_GESTURE_VERT_GAIN,
    VIZ_GESTURE_HORIZ_MODE,
} viz_gesture_t;

struct app_game {
    app_game_config_t config;
    app_game_snapshot_t state;

    float target_bands[VIZ_BAND_COUNT];
    float peak_hold_ticks[VIZ_BAND_COUNT];
    float peak_vel[VIZ_BAND_COUNT];
    float noise_floor[VIZ_BAND_COUNT];
    float agc_scale;
    float vu_vel;

    float mic_raw_bands[VIZ_BAND_COUNT];
    float mic_raw_rms;
    uint32_t last_mic_seq;
    uint32_t silent_mic_ticks;

    /* Pointer gesture state */
    bool was_pointer_down;
    int32_t press_start_x;
    int32_t press_start_y;
    int32_t drag_prev_y;
    uint32_t press_ticks;
    viz_gesture_t gesture;
    bool long_press_fired;
};

static float clampf_01(float v)
{
    if (!isfinite(v) || v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static void show_hud(app_game_handle_t game, viz_hud_kind_t kind)
{
    game->state.hud_kind = kind;
    game->state.hud_ticks = VIZ_HUD_DURATION_TICKS;
    game->state.hud_max_ticks = VIZ_HUD_DURATION_TICKS;
}

static void emit_haptic(app_game_handle_t game, uint8_t strength, uint16_t ms)
{
    if (!game || strength == 0U || ms == 0U) {
        return;
    }
    game->state.haptic_strength = (strength > 100U) ? 100U : strength;
    game->state.haptic_ms = ms;
    ++game->state.haptic_serial;
}

const char *viz_mode_name(viz_mode_t mode)
{
    switch (mode) {
    case VIZ_MODE_DOT_3D:     return "3D DOT";
    case VIZ_MODE_ANALOG_VU:  return "ANALOG VU";
    case VIZ_MODE_RADIAL_DOT: return "RADIAL DOT";
    default:                  return "3D DOT";
    }
}

const char *viz_theme_name(viz_theme_t theme)
{
    switch (theme) {
    case VIZ_THEME_VU_METER:    return "VU METER";
    case VIZ_THEME_RAINBOW:     return "RAINBOW";
    case VIZ_THEME_CYBERPUNK:   return "CYBERPUNK";
    case VIZ_THEME_RETRO_GREEN: return "RETRO DOT";
    case VIZ_THEME_SUNSET:      return "SUNSET";
    default:                    return "VU METER";
    }
}

const char *viz_vu_lamp_name(viz_vu_lamp_t lamp)
{
    switch (lamp) {
    case VIZ_VU_LAMP_AMBER: return "WARM AMBER";
    case VIZ_VU_LAMP_BLUE:  return "HI-FI BLUE";
    case VIZ_VU_LAMP_IVORY: return "STUDIO IVORY";
    default:                return "WARM AMBER";
    }
}

const char *viz_radial_palette_name(viz_radial_palette_t pal)
{
    switch (pal) {
    case VIZ_RADIAL_SPECTRUM: return "SPECTRUM";
    case VIZ_RADIAL_CYBER:    return "NEON CYBER";
    case VIZ_RADIAL_SOLAR:    return "SOLAR FIRE";
    case VIZ_RADIAL_AURORA:   return "ICE AURORA";
    default:                  return "SPECTRUM";
    }
}

/* Precomputed Hann window & bit-reversal indices for fast 256-point Radix-2 FFT */
static bool s_fft_tables_ready = false;
static float s_hann[VIZ_FFT_SIZE];
static uint8_t s_bitrev[VIZ_FFT_SIZE];

static void ensure_fft_tables(void)
{
    if (s_fft_tables_ready) {
        return;
    }
    for (int i = 0; i < VIZ_FFT_SIZE; ++i) {
        s_hann[i] = 0.5f * (1.0f - cosf((TWO_PI_F * (float)i) / (float)(VIZ_FFT_SIZE - 1)));
        uint8_t b = 0U;
        uint8_t v = (uint8_t)i;
        for (int k = 0; k < 8; ++k) {
            b = (uint8_t)((b << 1) | (v & 1U));
            v >>= 1;
        }
        s_bitrev[i] = b;
    }
    s_fft_tables_ready = true;
}

void viz_compute_fft_bands(const int16_t *pcm_256, float out_bands[VIZ_BAND_COUNT], float *out_rms)
{
    if (!out_bands) {
        return;
    }
    if (!pcm_256) {
        memset(out_bands, 0, sizeof(float) * VIZ_BAND_COUNT);
        if (out_rms) *out_rms = 0.0f;
        return;
    }
    ensure_fft_tables();

    /* Remove DC offset & compute RMS */
    float mean = 0.0f;
    for (int i = 0; i < VIZ_FFT_SIZE; ++i) {
        mean += (float)pcm_256[i];
    }
    mean /= (float)VIZ_FFT_SIZE;

    float re[VIZ_FFT_SIZE];
    float im[VIZ_FFT_SIZE];
    float sum_sq = 0.0f;
    for (int i = 0; i < VIZ_FFT_SIZE; ++i) {
        float s = ((float)pcm_256[i] - mean) * (1.0f / 32768.0f);
        sum_sq += s * s;
        uint8_t r = s_bitrev[i];
        re[r] = s * s_hann[i];
        im[r] = 0.0f;
    }
    if (out_rms) {
        float rms = sqrtf(sum_sq / (float)VIZ_FFT_SIZE);
        *out_rms = clampf_01(rms * 4.5f);
    }

    /* Iterative Cooley-Tukey Radix-2 FFT */
    for (int len = 2; len <= VIZ_FFT_SIZE; len <<= 1) {
        int half = len >> 1;
        float ang = -TWO_PI_F / (float)len;
        float wlen_r = cosf(ang);
        float wlen_i = sinf(ang);
        for (int i = 0; i < VIZ_FFT_SIZE; i += len) {
            float wr = 1.0f;
            float wi = 0.0f;
            for (int j = 0; j < half; ++j) {
                int u = i + j;
                int v = u + half;
                float tr = re[v] * wr - im[v] * wi;
                float ti = re[v] * wi + im[v] * wr;
                re[v] = re[u] - tr;
                im[v] = im[u] - ti;
                re[u] += tr;
                im[u] += ti;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }

    /* 12 logarithmic frequency bands for Fs=16 kHz (bin spacing = 62.5 Hz, bins 1..127) */
    static const uint8_t s_bin_edges[VIZ_BAND_COUNT + 1] = {
        1, 2, 3, 5, 7, 10, 14, 20, 29, 42, 61, 88, 126
    };
    /* Subtle psychoacoustic high-frequency tilt so treble dances as lively as bass */
    static const float s_tilt[VIZ_BAND_COUNT] = {
        0.72f, 0.85f, 0.96f, 1.05f, 1.15f, 1.26f,
        1.38f, 1.52f, 1.66f, 1.82f, 1.98f, 2.15f
    };

    for (int b = 0; b < VIZ_BAND_COUNT; ++b) {
        int b0 = (int)s_bin_edges[b];
        int b1 = (int)s_bin_edges[b + 1];
        float peak_mag = 0.0f;
        float avg_mag = 0.0f;
        int count = b1 - b0;
        for (int k = b0; k < b1; ++k) {
            float mag = sqrtf(re[k] * re[k] + im[k] * im[k]) * (2.0f / (float)VIZ_FFT_SIZE);
            if (mag > peak_mag) peak_mag = mag;
            avg_mag += mag;
        }
        avg_mag /= (float)(count > 0 ? count : 1);
        /* Blend peak and average for crisp musical response */
        float blended = (peak_mag * 0.65f + avg_mag * 0.35f) * s_tilt[b];
        /* Log compression (approx dB curve, maps ~0.002..0.25 into 0.0..1.0) */
        float compressed = log1pf(blended * 52.0f) / log1pf(16.0f);
        out_bands[b] = clampf_01(compressed);
    }
}

static void generate_demo_spectrum(uint32_t tick, float out_bands[VIZ_BAND_COUNT], float *out_rms)
{
    /* Lively 124 BPM synth-arcade groove so simulator & demo mode pop with life */
    float t = (float)tick / 30.0f;
    float beat_phase = fmodf(t * (124.0f / 60.0f), 1.0f);
    float bar_beat = fmodf(t * (124.0f / 60.0f), 4.0f);

    /* Punchy kick on every beat */
    float kick = expf(-beat_phase * 5.8f);
    /* Crisp snare on beats 2 & 4 */
    float snare_p = (bar_beat >= 1.0f && bar_beat < 2.0f) ? (bar_beat - 1.0f)
                    : ((bar_beat >= 3.0f) ? (bar_beat - 3.0f) : 1.0f);
    float snare = expf(-snare_p * 7.5f);
    /* 16th-note hi-hat sparkle */
    float hat_p = fmodf(t * (124.0f / 15.0f), 1.0f);
    float hat = 0.42f * expf(-hat_p * 9.0f);

    /* Sweeping melody ridge across the 12 columns */
    float melody_pos = 5.5f + 4.4f * sinf(t * 1.15f) + 1.1f * sinf(t * 2.9f);
    float sum = 0.0f;

    for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
        float fi = (float)i;
        float v = 0.14f + 0.06f * sinf(t * 2.2f + fi * 0.7f);

        /* Low-end kick */
        if (i <= 3) {
            float w = 1.0f - (fi * 0.22f);
            v += kick * 0.74f * w;
        }
        /* Mid-range snare + synth body */
        float d_snare = fabsf(fi - 5.2f);
        if (d_snare < 3.2f) {
            v += snare * 0.56f * (1.0f - d_snare / 3.2f);
        }
        /* Melody wave */
        float d_mel = fabsf(fi - melody_pos);
        if (d_mel < 2.8f) {
            float ridge = cosf((d_mel / 2.8f) * (PI_F * 0.5f));
            v += ridge * ridge * (0.44f + 0.20f * sinf(t * 4.1f));
        }
        /* High-end hi-hat shimmer */
        if (i >= 8) {
            float w = (fi - 7.0f) / 4.0f;
            v += hat * (0.65f + 0.35f * sinf(t * 9.0f + fi * 1.7f)) * w;
        }

        out_bands[i] = clampf_01(v);
        sum += out_bands[i];
    }
    if (out_rms) {
        *out_rms = clampf_01(sum / (float)VIZ_BAND_COUNT);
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
    game->config = *config;
    app_game_reset(game);
    *out_handle = game;
    return APP_GAME_OK;
}

void app_game_destroy(app_game_handle_t *handle)
{
    if (!handle || !*handle) {
        return;
    }
    free(*handle);
    *handle = NULL;
}

void app_game_reset(app_game_handle_t handle)
{
    if (!handle) {
        return;
    }
    bool mic_ready = handle->state.mic_ready;
    uint32_t mic_seq = handle->state.mic_frame_seq;
    uint32_t haptic_serial = handle->state.haptic_serial;

    memset(&handle->state, 0, sizeof(handle->state));
    memset(handle->target_bands, 0, sizeof(handle->target_bands));
    memset(handle->peak_hold_ticks, 0, sizeof(handle->peak_hold_ticks));
    memset(handle->peak_vel, 0, sizeof(handle->peak_vel));
    for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
        handle->noise_floor[i] = 0.04f;
    }
    handle->agc_scale = 1.0f;
    handle->vu_vel = 0.0f;
    handle->state.mode = VIZ_MODE_DOT_3D;
    handle->state.theme = VIZ_THEME_VU_METER;
    handle->state.vu_lamp = VIZ_VU_LAMP_AMBER;
    handle->state.radial_palette = VIZ_RADIAL_SPECTRUM;
    handle->state.source = handle->config.default_demo_mode ? VIZ_SOURCE_DEMO : VIZ_SOURCE_MIC;
    handle->state.gain = VIZ_GAIN_DEFAULT;
    handle->state.mic_ready = mic_ready;
    handle->state.mic_frame_seq = mic_seq;
    handle->state.haptic_serial = haptic_serial;

    handle->was_pointer_down = false;
    handle->gesture = VIZ_GESTURE_NONE;
    handle->long_press_fired = false;
    handle->press_ticks = 0U;
}

void app_game_set_paused(app_game_handle_t handle, bool paused)
{
    if (handle) {
        handle->state.paused = paused;
    }
}

void app_game_switch_mode(app_game_handle_t handle, int delta)
{
    if (!handle || handle->state.paused) {
        return;
    }
    int step = (delta < 0) ? -1 : 1;
    int next = ((int)handle->state.mode + step + VIZ_MODE_COUNT) % VIZ_MODE_COUNT;
    handle->state.mode = (viz_mode_t)next;
    handle->state.slide_offset = (step > 0) ? 240.0f : -240.0f;
    show_hud(handle, VIZ_HUD_MODE);
    emit_haptic(handle, 42U, 22U);
}

void app_game_next_vu_lamp(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    handle->state.vu_lamp = (viz_vu_lamp_t)((handle->state.vu_lamp + 1) % VIZ_VU_LAMP_COUNT);
    show_hud(handle, VIZ_HUD_VU_LAMP);
    emit_haptic(handle, 30U, 14U);
}

void app_game_next_radial_palette(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    handle->state.radial_palette =
        (viz_radial_palette_t)((handle->state.radial_palette + 1) % VIZ_RADIAL_COUNT);
    show_hud(handle, VIZ_HUD_RADIAL_PAL);
    emit_haptic(handle, 30U, 14U);
}

void app_game_next_theme(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    handle->state.theme = (viz_theme_t)((handle->state.theme + 1) % VIZ_THEME_COUNT);
    show_hud(handle, VIZ_HUD_THEME);
    emit_haptic(handle, 30U, 14U);
}

void app_game_prev_theme(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    handle->state.theme = (viz_theme_t)((handle->state.theme + VIZ_THEME_COUNT - 1) % VIZ_THEME_COUNT);
    show_hud(handle, VIZ_HUD_THEME);
    emit_haptic(handle, 30U, 14U);
}

void app_game_adjust_gain(app_game_handle_t handle, float delta)
{
    if (!handle || handle->state.paused || !isfinite(delta)) {
        return;
    }
    float g = handle->state.gain + delta;
    if (g < VIZ_GAIN_MIN) g = VIZ_GAIN_MIN;
    if (g > VIZ_GAIN_MAX) g = VIZ_GAIN_MAX;
    handle->state.gain = g;
    show_hud(handle, VIZ_HUD_GAIN);
}

void app_game_toggle_source(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    handle->state.source = (handle->state.source == VIZ_SOURCE_MIC) ? VIZ_SOURCE_DEMO : VIZ_SOURCE_MIC;
    show_hud(handle, VIZ_HUD_SOURCE);
    emit_haptic(handle, 52U, 26U);
}

void app_game_set_mic_spectrum(app_game_handle_t handle, const float raw_bands[VIZ_BAND_COUNT],
                               float raw_rms, bool mic_ready, uint32_t frame_seq)
{
    if (!handle) {
        return;
    }
    handle->state.mic_ready = mic_ready;
    handle->state.mic_frame_seq = frame_seq;
    if (raw_bands && mic_ready) {
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            handle->mic_raw_bands[i] = clampf_01(raw_bands[i]);
        }
        handle->mic_raw_rms = clampf_01(raw_rms);
    }
}

void app_game_set_imu(app_game_handle_t handle, float ax, float ay, float az)
{
    (void)az;
    if (!handle || !isfinite(ax) || !isfinite(ay)) {
        return;
    }
    /* Smooth subtle parallax from board tilt (-1..+1) */
    float tx = ax;
    float ty = ay;
    if (tx < -1.0f) tx = -1.0f;
    if (tx > 1.0f) tx = 1.0f;
    if (ty < -1.0f) ty = -1.0f;
    if (ty > 1.0f) ty = 1.0f;
    handle->state.tilt_x = handle->state.tilt_x * 0.86f + tx * 0.14f;
    handle->state.tilt_y = handle->state.tilt_y * 0.86f + ty * 0.14f;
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

    bool just_pressed = pressed && !handle->was_pointer_down;
    bool just_released = !pressed && handle->was_pointer_down;
    handle->was_pointer_down = pressed;

    if (handle->state.paused) {
        if (!pressed) {
            handle->gesture = VIZ_GESTURE_NONE;
            handle->long_press_fired = false;
            handle->press_ticks = 0U;
        }
        return;
    }

    if (just_pressed) {
        handle->press_start_x = cx;
        handle->press_start_y = cy;
        handle->drag_prev_y = cy;
        handle->press_ticks = 0U;
        handle->gesture = VIZ_GESTURE_NONE;
        handle->long_press_fired = false;
    } else if (pressed) {
        int32_t total_dx = cx - handle->press_start_x;
        int32_t total_dy = cy - handle->press_start_y;
        if (handle->gesture == VIZ_GESTURE_NONE && !handle->long_press_fired) {
            if (abs(total_dx) >= VIZ_HORIZ_LOCK_PX && abs(total_dx) > abs(total_dy)) {
                handle->gesture = VIZ_GESTURE_HORIZ_MODE;
            } else if (abs(total_dy) >= VIZ_SWIPE_THRESHOLD_PX && abs(total_dy) >= abs(total_dx)) {
                handle->gesture = VIZ_GESTURE_VERT_GAIN;
            }
        }
        if (handle->gesture == VIZ_GESTURE_VERT_GAIN) {
            int32_t step_dy = handle->drag_prev_y - cy; /* swipe UP -> +gain */
            if (step_dy != 0) {
                app_game_adjust_gain(handle, (float)step_dy * 0.0085f);
                handle->drag_prev_y = cy;
            }
        } else if (handle->gesture == VIZ_GESTURE_HORIZ_MODE) {
            float drag = (float)total_dx * 0.55f;
            if (drag < -130.0f) drag = -130.0f;
            if (drag > 130.0f) drag = 130.0f;
            handle->state.slide_offset = drag;
        }
    } else if (just_released) {
        int32_t total_dx = cx - handle->press_start_x;
        int32_t total_dy = cy - handle->press_start_y;
        if (handle->gesture == VIZ_GESTURE_HORIZ_MODE) {
            if (abs(total_dx) >= VIZ_HORIZ_COMMIT_PX) {
                /* Swipe left -> next view, swipe right -> prev view */
                app_game_switch_mode(handle, (total_dx < 0) ? 1 : -1);
            }
        } else if (handle->gesture == VIZ_GESTURE_NONE && !handle->long_press_fired) {
            if (abs(total_dx) < 28 && abs(total_dy) < 28) {
                /* Quick tap cycles palette/lamp for the currently active view */
                if (handle->state.mode == VIZ_MODE_ANALOG_VU) {
                    app_game_next_vu_lamp(handle);
                } else if (handle->state.mode == VIZ_MODE_RADIAL_DOT) {
                    app_game_next_radial_palette(handle);
                } else {
                    app_game_next_theme(handle);
                }
            }
        }
        handle->gesture = VIZ_GESTURE_NONE;
        handle->long_press_fired = false;
        handle->press_ticks = 0U;
    }
}

void app_game_update(app_game_handle_t handle)
{
    if (!handle || handle->state.paused) {
        return;
    }
    ++handle->state.tick;

    /* Smooth spring-back / slide-in transition offset when not actively dragging horizontally */
    if (handle->gesture != VIZ_GESTURE_HORIZ_MODE) {
        handle->state.slide_offset *= 0.66f;
        if (fabsf(handle->state.slide_offset) < 0.8f) {
            handle->state.slide_offset = 0.0f;
        }
    }

    /* Long-press detection (0.67s hold without swiping toggles LIVE MIC <-> DEMO BEAT) */
    if (handle->state.pointer_down && handle->gesture == VIZ_GESTURE_NONE && !handle->long_press_fired) {
        ++handle->press_ticks;
        if (handle->press_ticks >= VIZ_LONG_PRESS_TICKS) {
            handle->long_press_fired = true;
            app_game_toggle_source(handle);
        }
    }

    if (handle->state.hud_ticks > 0U) {
        --handle->state.hud_ticks;
        if (handle->state.hud_ticks == 0U) {
            handle->state.hud_kind = VIZ_HUD_NONE;
        }
    }

    float raw[VIZ_BAND_COUNT];
    float rms = 0.0f;
    bool use_mic = (handle->state.source == VIZ_SOURCE_MIC && handle->state.mic_ready);

    if (use_mic) {
        /* Subtract slow adaptive room-noise floor and apply user gain + gentle AGC */
        float frame_max = 0.0f;
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            float s = handle->mic_raw_bands[i];
            /* Track ambient background floor slowly downward & very slowly upward */
            if (s < handle->noise_floor[i]) {
                handle->noise_floor[i] = handle->noise_floor[i] * 0.90f + s * 0.10f;
            } else {
                handle->noise_floor[i] = handle->noise_floor[i] * 0.996f + s * 0.004f;
            }
            if (handle->noise_floor[i] > 0.22f) {
                handle->noise_floor[i] = 0.22f;
            }
            float cleaned = s - (handle->noise_floor[i] * 1.15f + 0.015f);
            if (cleaned < 0.0f) cleaned = 0.0f;
            raw[i] = cleaned;
            if (cleaned > frame_max) frame_max = cleaned;
        }

        /* Adaptive AGC so both quiet desk music and loud voice fill the 3D cubes nicely */
        float desired_agc = (frame_max > 0.06f) ? (0.82f / frame_max) : 1.35f;
        if (desired_agc < 0.75f) desired_agc = 0.75f;
        if (desired_agc > 2.40f) desired_agc = 2.40f;
        float rate = (desired_agc < handle->agc_scale) ? 0.18f : 0.025f;
        handle->agc_scale = handle->agc_scale * (1.0f - rate) + desired_agc * rate;

        float total_gain = handle->state.gain * handle->agc_scale;
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            /* Slight horizontal cross-bleed for organic wave motion */
            float left = (i > 0) ? raw[i - 1] : raw[i];
            float right = (i + 1 < VIZ_BAND_COUNT) ? raw[i + 1] : raw[i];
            float shaped = (raw[i] * 0.80f + (left + right) * 0.10f) * total_gain;
            handle->target_bands[i] = clampf_01(shaped);
        }
        rms = clampf_01(handle->mic_raw_rms * handle->state.gain);
    } else {
        generate_demo_spectrum(handle->state.tick, raw, &rms);
        float demo_gain = 0.72f + 0.22f * handle->state.gain;
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            handle->target_bands[i] = clampf_01(raw[i] * demo_gain);
        }
        rms = clampf_01(rms * demo_gain);
    }

    /* Fast punchy attack + smooth musical gravity release + floating peak-hold cube */
    float bass = 0.0f;
    for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
        float cur = handle->state.bands[i];
        float tgt = handle->target_bands[i];
        if (tgt > cur) {
            cur = cur + (tgt - cur) * 0.62f;
        } else {
            cur = cur * 0.84f + tgt * 0.16f;
            if (cur < 0.01f) cur = 0.0f;
        }
        handle->state.bands[i] = clampf_01(cur);

        /* Peak-hold floating top cube */
        if (cur >= handle->state.peaks[i]) {
            handle->state.peaks[i] = cur;
            handle->peak_hold_ticks[i] = 11.0f; /* brief hang time at crest */
            handle->peak_vel[i] = 0.0f;
        } else if (handle->peak_hold_ticks[i] > 0.0f) {
            handle->peak_hold_ticks[i] -= 1.0f;
        } else {
            handle->peak_vel[i] += 0.0055f;
            handle->state.peaks[i] -= handle->peak_vel[i];
            if (handle->state.peaks[i] < cur) {
                handle->state.peaks[i] = cur;
                handle->peak_vel[i] = 0.0f;
            }
        }
        if (i < 3) {
            bass += handle->state.bands[i];
        }
    }

    handle->state.rms_level = handle->state.rms_level * 0.75f + rms * 0.25f;
    handle->state.bass_pulse = handle->state.bass_pulse * 0.72f + (bass / 3.0f) * 0.28f;

    /* Analog VU meter moving-coil spring-damper ballistics (0.0=-20dB, ~0.68=0dB, 1.0=+4dB) */
    float band_energy = 0.0f;
    float band_peak = 0.0f;
    for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
        float w = (i < 6) ? 1.15f : 0.85f;
        band_energy += handle->target_bands[i] * w;
        if (handle->target_bands[i] > band_peak) {
            band_peak = handle->target_bands[i];
        }
    }
    band_energy /= (float)VIZ_BAND_COUNT;
    float vu_target = clampf_01(band_energy * 0.65f + band_peak * 0.45f);

    float k_spring = (vu_target > handle->state.vu_needle) ? 0.30f : 0.13f;
    float k_damp = (vu_target > handle->state.vu_needle) ? 0.58f : 0.70f;
    handle->vu_vel = handle->vu_vel * k_damp + (vu_target - handle->state.vu_needle) * k_spring;
    handle->state.vu_needle += handle->vu_vel;
    if (handle->state.vu_needle < 0.0f) {
        handle->state.vu_needle = 0.0f;
        handle->vu_vel *= -0.18f;
    } else if (handle->state.vu_needle > 1.04f) {
        handle->state.vu_needle = 1.04f;
        handle->vu_vel *= -0.22f;
    }
    if (handle->state.vu_needle > handle->state.vu_peak) {
        handle->state.vu_peak = handle->state.vu_needle;
    } else {
        handle->state.vu_peak *= 0.94f;
    }
}

app_game_snapshot_t app_game_read(app_game_handle_t handle)
{
    return handle ? handle->state : (app_game_snapshot_t) {
        0
    };
}
