// SPDX-License-Identifier: Apache-2.0
#include "private/agent_audio.h"

#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_board_manager.h"
#include "esp_board_periph.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es8311_codec.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define TAG "mo_audio"

/* ESP-Mosaico ES8311 hardware wiring (verified from gen_board_periph_config.c & gen_board_device_config.c) */
#define AUDIO_I2S_PORT        I2S_NUM_0
#define AUDIO_I2S_MCLK_GPIO   54
#define AUDIO_I2S_BCLK_GPIO   37
#define AUDIO_I2S_WS_GPIO     49
#define AUDIO_I2S_DOUT_GPIO   52
#define AUDIO_I2S_DIN_GPIO    40
#define AUDIO_ES8311_ADDR     0x32U /* 7-bit 0x19 << 1 */
#define AUDIO_PA_GPIO         45

#define REC_SAMPLE_RATE       16000U
#define REC_MAX_SECONDS       16U
#define REC_MAX_SAMPLES       (REC_SAMPLE_RATE * REC_MAX_SECONDS)
#define WAV_HEADER_SIZE       44U
#define WAV_BUF_BYTES         (WAV_HEADER_SIZE + REC_MAX_SAMPLES * sizeof(int16_t))
#define REC_CHUNK_FRAMES      256U  /* 16 ms @ 16 kHz */

#define PLAY_SAMPLE_RATE      24000U
#define PLAY_OUT_VOL          82
#define MIC_IN_GAIN_DB        30.0f

typedef enum {
    AUDIO_MODE_IDLE = 0,
    AUDIO_MODE_REC,
    AUDIO_MODE_PLAY,
} audio_mode_t;

static i2c_master_bus_handle_t s_i2c_bus = NULL;
static bool s_inited = false;
static audio_mode_t s_mode = AUDIO_MODE_IDLE;

static i2s_chan_handle_t s_i2s_chan = NULL;
static const audio_codec_ctrl_if_t *s_ctrl_if = NULL;
static const audio_codec_data_if_t *s_data_if = NULL;
static const audio_codec_gpio_if_t *s_gpio_if = NULL;
static const audio_codec_if_t *s_codec_if = NULL;
static esp_codec_dev_handle_t s_codec_dev = NULL;
static bool s_codec_open = false;
static volatile int s_out_vol = PLAY_OUT_VOL;
static int s_applied_vol = -1;

static uint8_t *s_wav_buf = NULL;
static size_t s_rec_samples = 0;

static int16_t s_rx_stereo[REC_CHUNK_FRAMES * 2U];
static int16_t s_tx_stereo[1024U * 2U];

static void close_active_codec(void)
{
    s_mode = AUDIO_MODE_IDLE;
    s_applied_vol = -1;
    if (s_codec_open && s_codec_dev) {
        esp_codec_dev_close(s_codec_dev);
        s_codec_open = false;
    }
    if (s_codec_dev) {
        esp_codec_dev_delete(s_codec_dev);
        s_codec_dev = NULL;
    }
    if (s_codec_if) {
        audio_codec_delete_codec_if(s_codec_if);
        s_codec_if = NULL;
    }
    if (s_data_if) {
        audio_codec_delete_data_if(s_data_if);
        s_data_if = NULL;
    }
    if (s_ctrl_if) {
        audio_codec_delete_ctrl_if(s_ctrl_if);
        s_ctrl_if = NULL;
    }
    if (s_gpio_if) {
        audio_codec_delete_gpio_if(s_gpio_if);
        s_gpio_if = NULL;
    }
    if (s_i2s_chan) {
        i2s_channel_disable(s_i2s_chan);
        i2s_del_channel(s_i2s_chan);
        s_i2s_chan = NULL;
    }
}

static void write_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void write_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void fill_wav_header(uint8_t *hdr, uint32_t data_bytes, uint32_t sample_rate)
{
    memcpy(hdr + 0, "RIFF", 4);
    write_le32(hdr + 4, 36U + data_bytes);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    write_le32(hdr + 16, 16U);            /* PCM chunk size */
    write_le16(hdr + 20, 1U);             /* PCM format */
    write_le16(hdr + 22, 1U);             /* Mono */
    write_le32(hdr + 24, sample_rate);    /* Sample rate */
    write_le32(hdr + 28, sample_rate * 2U); /* Byte rate */
    write_le16(hdr + 32, 2U);             /* Block align */
    write_le16(hdr + 34, 16U);            /* Bits per sample */
    memcpy(hdr + 36, "data", 4);
    write_le32(hdr + 40, data_bytes);
}

static float compute_level_01(const int16_t *pcm, size_t count)
{
    if (!pcm || count == 0U) return 0.0f;
    double sum_sq = 0.0;
    for (size_t i = 0; i < count; ++i) {
        double v = (double)pcm[i] / 32768.0;
        sum_sq += v * v;
    }
    float rms = (float)sqrt(sum_sq / (double)count);
    /* Boost conversational speech RMS (~0.01..0.25) smoothly into 0..1 */
    float lvl = rms * 4.5f;
    if (lvl > 1.0f) lvl = 1.0f;
    return lvl;
}

bool agent_audio_init(void)
{
    if (s_inited) return true;

    esp_err_t err = esp_board_manager_get_periph_handle("i2c_master", (void **)&s_i2c_bus);
    if (err != ESP_OK || !s_i2c_bus) {
        ESP_LOGE(TAG, "Failed to get i2c_master handle (%s)", esp_err_to_name(err));
        return false;
    }

    /* Release default board-manager TX-only I2S0 so we can switch I2S0 half-duplex (16k RX / 24k TX) */
    esp_err_t rel = esp_board_periph_deinit("i2s_audio_out");
    ESP_LOGI(TAG, "Released board-manager i2s_audio_out: %s", esp_err_to_name(rel));

    s_wav_buf = heap_caps_malloc(WAV_BUF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_wav_buf) {
        ESP_LOGE(TAG, "Failed to allocate %u-byte PSRAM WAV buffer", (unsigned)WAV_BUF_BYTES);
        return false;
    }

    s_inited = true;
    ESP_LOGI(TAG, "Audio subsystem ready (PSRAM WAV buffer=%u KB)", (unsigned)(WAV_BUF_BYTES / 1024U));
    return true;
}

void agent_audio_shutdown(void)
{
    close_active_codec();
    if (s_wav_buf) {
        heap_caps_free(s_wav_buf);
        s_wav_buf = NULL;
    }
    s_inited = false;
}

bool agent_audio_record_start(void)
{
    if (!s_inited && !agent_audio_init()) return false;
    close_active_codec();

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(AUDIO_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    esp_err_t err = i2s_new_channel(&chan_cfg, NULL, &s_i2s_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel(RX) failed: %s", esp_err_to_name(err));
        goto fail;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = REC_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = AUDIO_I2S_MCLK_GPIO,
            .bclk = AUDIO_I2S_BCLK_GPIO,
            .ws = AUDIO_I2S_WS_GPIO,
            .dout = I2S_GPIO_UNUSED,
            .din = AUDIO_I2S_DIN_GPIO,
            .invert_flags = { false, false, false },
        },
    };
    if (i2s_channel_init_std_mode(s_i2s_chan, &std_cfg) != ESP_OK ||
        i2s_channel_enable(s_i2s_chan) != ESP_OK) {
        ESP_LOGE(TAG, "I2S RX init/enable failed");
        goto fail;
    }

    audio_codec_i2c_cfg_t i2c_ctrl = {
        .addr = AUDIO_ES8311_ADDR,
        .bus_handle = s_i2c_bus,
        .clock_speed_hz = 400000,
    };
    s_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_ctrl);
    audio_codec_i2s_cfg_t i2s_data = {
        .port = AUDIO_I2S_PORT,
        .rx_handle = s_i2s_chan,
        .tx_handle = NULL,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_data);
    if (!s_ctrl_if || !s_data_if) goto fail;

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if = s_ctrl_if,
        .gpio_if = NULL,
        .sys_cfg = { .is_master = false, .no_mclk = false },
        .adc_cfg = { .digital_mic = false, .label = "FC,RE" },
        .pa_cfg = { .pa_pin = -1 },
    };
    s_codec_if = es8311_codec_new(&es_cfg);
    if (!s_codec_if) goto fail;

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = s_codec_if,
        .data_if = s_data_if,
    };
    s_codec_dev = esp_codec_dev_new(&dev_cfg);
    if (!s_codec_dev) goto fail;

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = REC_SAMPLE_RATE,
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0,
    };
    if (esp_codec_dev_open(s_codec_dev, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "esp_codec_dev_open(RX) failed");
        goto fail;
    }
    s_codec_open = true;
    (void)esp_codec_dev_set_in_gain(s_codec_dev, MIC_IN_GAIN_DB);

    s_rec_samples = 0;
    s_mode = AUDIO_MODE_REC;
    ESP_LOGI(TAG, "Mic recording started (ES8311 16 kHz mono WAV)");
    return true;

fail:
    close_active_codec();
    return false;
}

bool agent_audio_record_step(float *out_level_01)
{
    if (s_mode != AUDIO_MODE_REC || !s_codec_dev || !s_wav_buf) return false;
    if (s_rec_samples + REC_CHUNK_FRAMES > REC_MAX_SAMPLES) return false;

    if (esp_codec_dev_read(s_codec_dev, s_rx_stereo, (int)sizeof(s_rx_stereo)) != ESP_CODEC_DEV_OK) {
        return false;
    }

    int16_t *dst = (int16_t *)(s_wav_buf + WAV_HEADER_SIZE) + s_rec_samples;
    int64_t ch0_abs = 0;
    int64_t ch1_abs = 0;
    for (size_t i = 0; i < REC_CHUNK_FRAMES; ++i) {
        int16_t s0 = s_rx_stereo[i * 2U];
        int16_t s1 = s_rx_stereo[i * 2U + 1U];
        ch0_abs += (s0 < 0) ? -s0 : s0;
        ch1_abs += (s1 < 0) ? -s1 : s1;
        dst[i] = s0;
    }
    if (ch0_abs == 0 && ch1_abs > 0) {
        for (size_t i = 0; i < REC_CHUNK_FRAMES; ++i) {
            dst[i] = s_rx_stereo[i * 2U + 1U];
        }
    }

    if (out_level_01) {
        *out_level_01 = compute_level_01(dst, REC_CHUNK_FRAMES);
    }
    s_rec_samples += REC_CHUNK_FRAMES;
    return true;
}

size_t agent_audio_record_stop(const uint8_t **out_wav_ptr)
{
    size_t samples = s_rec_samples;
    close_active_codec();

    if (out_wav_ptr) *out_wav_ptr = NULL;
    if (!s_wav_buf || samples < (REC_SAMPLE_RATE / 4U)) {
        ESP_LOGW(TAG, "Recording too short (%u samples)", (unsigned)samples);
        return 0;
    }

    uint32_t data_bytes = (uint32_t)(samples * sizeof(int16_t));
    fill_wav_header(s_wav_buf, data_bytes, REC_SAMPLE_RATE);
    if (out_wav_ptr) *out_wav_ptr = s_wav_buf;

    ESP_LOGI(TAG, "Mic recording stopped: %.2fs (%u bytes WAV)",
             (double)samples / (double)REC_SAMPLE_RATE, (unsigned)(WAV_HEADER_SIZE + data_bytes));
    return WAV_HEADER_SIZE + data_bytes;
}

void agent_audio_set_volume(uint8_t volume_0_100)
{
    /* Thread-safe atomic volume update: Core 1 playback loop applies it to ES8311 DAC
     * on the very next audio chunk (~42 ms), avoiding cross-thread UAF / I2C contention. */
    int v = (volume_0_100 > 100U) ? 100 : (int)volume_0_100;
    s_out_vol = v;
}

bool agent_audio_play_start(void)
{
    if (!s_inited && !agent_audio_init()) return false;
    close_active_codec();

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(AUDIO_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    esp_err_t err = i2s_new_channel(&chan_cfg, &s_i2s_chan, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel(TX) failed: %s", esp_err_to_name(err));
        goto fail;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = PLAY_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = AUDIO_I2S_MCLK_GPIO,
            .bclk = AUDIO_I2S_BCLK_GPIO,
            .ws = AUDIO_I2S_WS_GPIO,
            .dout = AUDIO_I2S_DOUT_GPIO,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = { false, false, false },
        },
    };
    if (i2s_channel_init_std_mode(s_i2s_chan, &std_cfg) != ESP_OK ||
        i2s_channel_enable(s_i2s_chan) != ESP_OK) {
        ESP_LOGE(TAG, "I2S TX init/enable failed");
        goto fail;
    }

    audio_codec_i2c_cfg_t i2c_ctrl = {
        .addr = AUDIO_ES8311_ADDR,
        .bus_handle = s_i2c_bus,
        .clock_speed_hz = 400000,
    };
    s_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_ctrl);
    audio_codec_i2s_cfg_t i2s_data = {
        .port = AUDIO_I2S_PORT,
        .rx_handle = NULL,
        .tx_handle = s_i2s_chan,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_data);
    s_gpio_if = audio_codec_new_gpio();
    if (!s_ctrl_if || !s_data_if || !s_gpio_if) goto fail;

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if = s_ctrl_if,
        .gpio_if = s_gpio_if,
        .sys_cfg = { .is_master = false, .no_mclk = false },
        .pa_cfg = {
            .pa_pin = AUDIO_PA_GPIO,
            .pa_active_low = false,
            .hw_gain = { .pa_gain = 6.0f },
        },
    };
    s_codec_if = es8311_codec_new(&es_cfg);
    if (!s_codec_if) goto fail;

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = s_codec_if,
        .data_if = s_data_if,
    };
    s_codec_dev = esp_codec_dev_new(&dev_cfg);
    if (!s_codec_dev) goto fail;

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = PLAY_SAMPLE_RATE,
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0,
    };
    if (esp_codec_dev_open(s_codec_dev, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "esp_codec_dev_open(TX) failed");
        goto fail;
    }
    s_codec_open = true;
    int vol = s_out_vol;
    (void)esp_codec_dev_set_out_mute(s_codec_dev, vol == 0);
    (void)esp_codec_dev_set_out_vol(s_codec_dev, vol);
    s_applied_vol = vol;

    s_mode = AUDIO_MODE_PLAY;
    ESP_LOGI(TAG, "Speaker playback started (ES8311 24 kHz PCM, PA=GPIO%d, vol=%d%%)",
             AUDIO_PA_GPIO, vol);
    return true;

fail:
    close_active_codec();
    return false;
}

bool agent_audio_play_pcm_mono(const int16_t *samples, size_t sample_count, float *out_level_01)
{
    if (s_mode != AUDIO_MODE_PLAY || !s_codec_dev || !samples || sample_count == 0U) {
        return false;
    }
    /* Apply any live volume slider change safely on the Core 1 playback thread */
    int vol = s_out_vol;
    if (vol != s_applied_vol) {
        (void)esp_codec_dev_set_out_mute(s_codec_dev, vol == 0);
        (void)esp_codec_dev_set_out_vol(s_codec_dev, vol);
        s_applied_vol = vol;
    }
    if (out_level_01) {
        *out_level_01 = compute_level_01(samples, sample_count);
    }

    size_t offset = 0;
    while (offset < sample_count) {
        size_t n = sample_count - offset;
        if (n > 1024U) n = 1024U;
        for (size_t i = 0; i < n; ++i) {
            int16_t s = samples[offset + i];
            s_tx_stereo[i * 2U] = s;
            s_tx_stereo[i * 2U + 1U] = s;
        }
        if (esp_codec_dev_write(s_codec_dev, s_tx_stereo, (int)(n * 2U * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
            return false;
        }
        offset += n;
    }
    return true;
}

void agent_audio_play_stop(void)
{
    if (s_mode == AUDIO_MODE_PLAY && s_codec_dev) {
        /* Flush ~20 ms silence before muting PA to prevent end-of-speech click */
        memset(s_tx_stereo, 0, sizeof(s_tx_stereo));
        (void)esp_codec_dev_write(s_codec_dev, s_tx_stereo, (int)(480U * 2U * sizeof(int16_t)));
    }
    close_active_codec();
    ESP_LOGI(TAG, "Speaker playback stopped");
}
