// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../components/app_game/include/app_game.h"

#define TWO_PI_F 6.28318530717958647692f

static int argmax_band(const float bands[VIZ_BAND_COUNT])
{
    int best = 0;
    for (int i = 1; i < VIZ_BAND_COUNT; ++i) {
        if (bands[i] > bands[best]) {
            best = i;
        }
    }
    return best;
}

static void fill_sine(int16_t pcm[VIZ_FFT_SIZE], float freq_hz)
{
    for (int i = 0; i < VIZ_FFT_SIZE; ++i) {
        float v = sinf(TWO_PI_F * freq_hz * ((float)i / 16000.0f));
        pcm[i] = (int16_t)(v * 16000.0f);
    }
}

int main(void)
{
    /* 1. Verify 256-pt Radix-2 FFT maps low/mid/high sine waves to expected log bands */
    int16_t pcm[VIZ_FFT_SIZE] = {0};
    float bands[VIZ_BAND_COUNT] = {0};
    float rms = 0.0f;

    viz_compute_fft_bands(pcm, bands, &rms);
    assert(rms == 0.0f);
    for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
        assert(bands[i] == 0.0f);
    }

    fill_sine(pcm, 180.0f);
    viz_compute_fft_bands(pcm, bands, &rms);
    assert(rms > 0.5f);
    assert(argmax_band(bands) <= 2);

    fill_sine(pcm, 1200.0f);
    viz_compute_fft_bands(pcm, bands, &rms);
    int mid_b = argmax_band(bands);
    assert(mid_b >= 5 && mid_b <= 7);

    fill_sine(pcm, 4800.0f);
    viz_compute_fft_bands(pcm, bands, &rms);
    assert(argmax_band(bands) >= 9);

    /* 2. Verify model lifecycle, gestures, peak-hold, and HUD auto-fade */
    app_game_config_t cfg = {.width = 480, .height = 480, .default_demo_mode = true};
    app_game_handle_t g = NULL;
    assert(app_game_create(&cfg, &g) == APP_GAME_OK);
    assert(g != NULL);

    app_game_snapshot_t s = app_game_read(g);
    assert(s.theme == VIZ_THEME_VU_METER);
    assert(s.source == VIZ_SOURCE_DEMO);
    assert(s.hud_kind == VIZ_HUD_NONE);

    /* Quick tap cycles theme and triggers transient HUD */
    app_game_set_pointer(g, 240, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 242, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.theme == VIZ_THEME_RAINBOW);
    assert(s.hud_kind == VIZ_HUD_THEME);
    assert(s.hud_ticks > 0U);

    /* Let HUD auto-fade back to full clean screen */
    for (int i = 0; i < 65; ++i) {
        app_game_update(g);
    }
    assert(app_game_read(g).hud_kind == VIZ_HUD_NONE);

    /* Vertical swipe UP increases gain */
    float g0 = app_game_read(g).gain;
    app_game_set_pointer(g, 240, 320, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 220, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 160, false);
    app_game_update(g);
    assert(app_game_read(g).gain > g0);
    assert(app_game_read(g).hud_kind == VIZ_HUD_GAIN);

    /* Long press (>= 20 ticks) toggles DEMO -> MIC */
    app_game_set_pointer(g, 240, 240, true);
    for (int i = 0; i < 22; ++i) {
        app_game_update(g);
    }
    app_game_set_pointer(g, 240, 240, false);
    app_game_update(g);
    assert(app_game_read(g).source == VIZ_SOURCE_MIC);
    assert(app_game_read(g).hud_kind == VIZ_HUD_SOURCE);

    /* Feed live mic spectrum burst -> verify bars & peak-hold respond */
    float burst[VIZ_BAND_COUNT] = {0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 0.85f};
    app_game_set_mic_spectrum(g, burst, 0.8f, true, 1U);
    for (int i = 0; i < 6; ++i) {
        app_game_update(g);
    }
    s = app_game_read(g);
    assert(s.bands[0] > 0.5f);
    assert(s.peaks[0] >= s.bands[0]);

    /* Drop mic to silence -> peak-hold stays above falling bar */
    float zero[VIZ_BAND_COUNT] = {0};
    app_game_set_mic_spectrum(g, zero, 0.0f, true, 2U);
    for (int i = 0; i < 8; ++i) {
        app_game_update(g);
    }
    s = app_game_read(g);
    assert(s.peaks[0] > s.bands[0]);

    /* Horizontal swipe LEFT switches 3D DOT -> ANALOG VU */
    assert(s.mode == VIZ_MODE_DOT_3D);
    app_game_set_pointer(g, 340, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 242, true);
    app_game_update(g);
    app_game_set_pointer(g, 160, 240, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.mode == VIZ_MODE_ANALOG_VU);
    assert(s.hud_kind == VIZ_HUD_MODE);

    /* Quick tap in ANALOG VU cycles vintage lamp style */
    assert(s.vu_lamp == VIZ_VU_LAMP_AMBER);
    app_game_set_pointer(g, 240, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 240, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.vu_lamp == VIZ_VU_LAMP_BLUE);
    assert(s.hud_kind == VIZ_HUD_VU_LAMP);

    /* Loud mic burst drives analog VU needle above 0.5 */
    app_game_set_mic_spectrum(g, burst, 0.9f, true, 3U);
    for (int i = 0; i < 12; ++i) {
        app_game_update(g);
    }
    assert(app_game_read(g).vu_needle > 0.50f);

    /* Horizontal swipe LEFT switches ANALOG VU -> RADIAL DOT */
    app_game_set_pointer(g, 340, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 150, 242, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.mode == VIZ_MODE_RADIAL_DOT);
    assert(s.hud_kind == VIZ_HUD_MODE);

    /* Quick tap in RADIAL DOT cycles radial color palette */
    assert(s.radial_palette == VIZ_RADIAL_SPECTRUM);
    app_game_set_pointer(g, 240, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 240, false);
    app_game_update(g);
    s = app_game_read(g);
    assert(s.radial_palette == VIZ_RADIAL_CYBER);
    assert(s.hud_kind == VIZ_HUD_RADIAL_PAL);

    /* Horizontal swipe LEFT wraps RADIAL DOT -> 3D DOT */
    app_game_set_pointer(g, 340, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 240, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 150, 242, false);
    app_game_update(g);
    assert(app_game_read(g).mode == VIZ_MODE_DOT_3D);

    /* Horizontal swipe RIGHT wraps 3D DOT -> RADIAL DOT */
    app_game_set_pointer(g, 140, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 260, 240, true);
    app_game_update(g);
    app_game_set_pointer(g, 330, 242, false);
    app_game_update(g);
    assert(app_game_read(g).mode == VIZ_MODE_RADIAL_DOT);

    app_game_destroy(&g);
    assert(g == NULL);
    printf("dot_visualizer (256-pt FFT + 3D Dot Visualizer logic) unit tests: ALL PASSED!\n");
    return 0;
}
