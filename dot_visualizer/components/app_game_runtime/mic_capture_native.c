// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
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
#include "esp_log.h"

#include "app_game.h"
#include "private/mic_capture.h"

#define TAG "dot_viz_mic"

/* ESP-Mosaico ES8311 I2S + I2C wiring (matches board_peripherals.yaml / gen_bmgr_codes) */
#define MIC_I2S_PORT        I2S_NUM_0
#define MIC_I2S_MCLK_GPIO   54
#define MIC_I2S_BCLK_GPIO   37
#define MIC_I2S_WS_GPIO     49
#define MIC_I2S_DIN_GPIO    40
#define MIC_ES8311_ADDR     0x32U /* 7-bit 0x19 << 1 */
#define MIC_SAMPLE_RATE     16000U
#define MIC_CHANNELS        2U
#define MIC_BITS            16U
#define MIC_IN_GAIN_DB      30.0f

typedef struct {
    i2s_chan_handle_t rx_chan;
    const audio_codec_ctrl_if_t *ctrl_if;
    const audio_codec_data_if_t *data_if;
    const audio_codec_if_t *codec_if;
    esp_codec_dev_handle_t codec_dev;
    bool codec_open;
    TaskHandle_t task;
    volatile bool running;
    volatile bool ready;
    volatile uint32_t seq;
    portMUX_TYPE lock;
    float bands[VIZ_BAND_COUNT];
    float rms;
} mic_ctx_t;

static mic_ctx_t s_mic = {
    .lock = portMUX_INITIALIZER_UNLOCKED,
};

static int16_t s_raw_stereo[VIZ_FFT_SIZE * MIC_CHANNELS];
static int16_t s_mono[VIZ_FFT_SIZE];

static void mic_capture_task(void *arg)
{
    (void)arg;
    /* 256 stereo frames = 512 int16 samples = 1024 bytes (~16 ms @ 16 kHz) */
    float bands[VIZ_BAND_COUNT];
    bool logged_active = false;
    uint32_t err_streak = 0U;

    ESP_LOGI(TAG, "Mic capture task started (ES8311 16 kHz, 256-pt FFT)");

    while (s_mic.running) {
        if (!s_mic.codec_dev) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        int rc = esp_codec_dev_read(s_mic.codec_dev, s_raw_stereo, (int)sizeof(s_raw_stereo));
        if (rc != ESP_CODEC_DEV_OK) {
            err_streak++;
            if (err_streak == 1U || (err_streak % 50U) == 0U) {
                ESP_LOGW(TAG, "esp_codec_dev_read failed (rc=%d, streak=%lu)",
                         rc, (unsigned long)err_streak);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        err_streak = 0U;

        /* Extract active mic channel (ES8311 FC on slot 0, fallback to slot 1 if slot 0 is 0) */
        int64_t ch0_abs = 0;
        int64_t ch1_abs = 0;
        for (size_t i = 0U; i < VIZ_FFT_SIZE; ++i) {
            int16_t s0 = s_raw_stereo[i * 2U];
            int16_t s1 = s_raw_stereo[i * 2U + 1U];
            ch0_abs += (s0 < 0) ? -s0 : s0;
            ch1_abs += (s1 < 0) ? -s1 : s1;
            s_mono[i] = s0;
        }
        if (ch0_abs == 0 && ch1_abs > 0) {
            for (size_t i = 0U; i < VIZ_FFT_SIZE; ++i) {
                s_mono[i] = s_raw_stereo[i * 2U + 1U];
            }
        }

        float rms = 0.0f;
        viz_compute_fft_bands(s_mono, bands, &rms);

        portENTER_CRITICAL(&s_mic.lock);
        memcpy(s_mic.bands, bands, sizeof(bands));
        s_mic.rms = rms;
        s_mic.seq++;
        portEXIT_CRITICAL(&s_mic.lock);

        if (!logged_active && (ch0_abs > 0 || ch1_abs > 0)) {
            logged_active = true;
            ESP_LOGI(TAG, "Live mic stream active (rms=%.4f ch0_abs=%lld ch1_abs=%lld)",
                     (double)rms, (long long)ch0_abs, (long long)ch1_abs);
        }
    }

    ESP_LOGI(TAG, "Mic capture task exiting");
    s_mic.task = NULL;
    vTaskDelete(NULL);
}

bool mic_capture_init(void)
{
    if (s_mic.ready) {
        return true;
    }

    /* 1) Reuse shared I2C master bus managed by esp_board_manager (handles v1.0 & v1.2 pins) */
    i2c_master_bus_handle_t i2c_bus = NULL;
    esp_err_t err = esp_board_manager_get_periph_handle("i2c_master", (void **)&i2c_bus);
    if (err != ESP_OK || !i2c_bus) {
        ESP_LOGW(TAG, "Failed to get i2c_master handle (%s); falling back to Demo Beat",
                 esp_err_to_name(err));
        return false;
    }

    /* 2) Release unused board-manager i2s_audio_out TX peripheral (ref_count=1) so I2S0 is free for RX */
    esp_err_t rel = esp_board_periph_deinit("i2s_audio_out");
    ESP_LOGI(TAG, "Release unused i2s_audio_out on I2S0: %s", esp_err_to_name(rel));

    /* 3) Create I2S0 RX standard channel for ES8311 on-board microphone */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(MIC_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    err = i2s_new_channel(&chan_cfg, NULL, &s_mic.rx_chan);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s_new_channel(RX) failed (%s); falling back to Demo Beat",
                 esp_err_to_name(err));
        goto fail;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = MIC_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = MIC_I2S_MCLK_GPIO,
            .bclk = MIC_I2S_BCLK_GPIO,
            .ws = MIC_I2S_WS_GPIO,
            .dout = I2S_GPIO_UNUSED,
            .din = MIC_I2S_DIN_GPIO,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    err = i2s_channel_init_std_mode(s_mic.rx_chan, &std_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s_channel_init_std_mode failed (%s)", esp_err_to_name(err));
        goto fail;
    }
    err = i2s_channel_enable(s_mic.rx_chan);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s_channel_enable(RX) failed (%s)", esp_err_to_name(err));
        goto fail;
    }

    /* 3) Configure ES8311 ADC via esp_codec_dev v2.0 API */
    audio_codec_i2c_cfg_t i2c_ctrl_cfg = {
        .addr = MIC_ES8311_ADDR,
        .bus_handle = i2c_bus,
        .clock_speed_hz = 400000,
    };
    s_mic.ctrl_if = audio_codec_new_i2c_ctrl(&i2c_ctrl_cfg);
    if (!s_mic.ctrl_if) {
        ESP_LOGW(TAG, "audio_codec_new_i2c_ctrl failed");
        goto fail;
    }

    audio_codec_i2s_cfg_t i2s_data_cfg = {
        .port = MIC_I2S_PORT,
        .rx_handle = s_mic.rx_chan,
        .tx_handle = NULL,
    };
    s_mic.data_if = audio_codec_new_i2s_data(&i2s_data_cfg);
    if (!s_mic.data_if) {
        ESP_LOGW(TAG, "audio_codec_new_i2s_data failed");
        goto fail;
    }

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = s_mic.ctrl_if,
        .gpio_if = NULL,
        .sys_cfg = {
            .is_master = false,
            .no_mclk = false,
        },
        .adc_cfg = {
            .digital_mic = false,
            .label = "FC,RE",
        },
        .pa_cfg = {
            .pa_pin = -1,
        },
    };
    s_mic.codec_if = es8311_codec_new(&es8311_cfg);
    if (!s_mic.codec_if) {
        ESP_LOGW(TAG, "es8311_codec_new failed");
        goto fail;
    }

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = s_mic.codec_if,
        .data_if = s_mic.data_if,
    };
    s_mic.codec_dev = esp_codec_dev_new(&dev_cfg);
    if (!s_mic.codec_dev) {
        ESP_LOGW(TAG, "esp_codec_dev_new(IN) failed");
        goto fail;
    }

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = MIC_SAMPLE_RATE,
        .bits_per_sample = MIC_BITS,
        .channel = MIC_CHANNELS,
        .channel_mask = 0,
    };
    if (esp_codec_dev_open(s_mic.codec_dev, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "esp_codec_dev_open(ES8311 ADC) failed");
        goto fail;
    }
    s_mic.codec_open = true;

    if (esp_codec_dev_set_in_gain(s_mic.codec_dev, MIC_IN_GAIN_DB) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "esp_codec_dev_set_in_gain failed (continuing with default gain)");
    }

    /* 4) Spawn dedicated Core 1 FFT capture worker */
    s_mic.running = true;
    s_mic.ready = true;
    BaseType_t ok = xTaskCreatePinnedToCore(
        mic_capture_task,
        "viz_mic_fft",
        8192,
        NULL,
        4,
        &s_mic.task,
        1);
    if (ok != pdPASS) {
        ESP_LOGW(TAG, "Failed to spawn viz_mic_fft task");
        s_mic.running = false;
        s_mic.ready = false;
        goto fail;
    }

    ESP_LOGI(TAG, "ES8311 live mic capture initialized (I2S0 RX 16 kHz, gain=%.0f dB)",
             (double)MIC_IN_GAIN_DB);
    return true;

fail:
    mic_capture_shutdown();
    return false;
}

void mic_capture_poll(mic_spectrum_reading_t *out_reading)
{
    if (!out_reading) {
        return;
    }
    memset(out_reading, 0, sizeof(*out_reading));
    if (!s_mic.ready) {
        return;
    }
    portENTER_CRITICAL(&s_mic.lock);
    out_reading->ready = (s_mic.seq > 0U);
    out_reading->frame_seq = s_mic.seq;
    out_reading->rms = s_mic.rms;
    memcpy(out_reading->bands, s_mic.bands, sizeof(s_mic.bands));
    portEXIT_CRITICAL(&s_mic.lock);
}

void mic_capture_shutdown(void)
{
    s_mic.running = false;
    for (int i = 0; i < 40 && s_mic.task != NULL; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (s_mic.codec_open && s_mic.codec_dev) {
        esp_codec_dev_close(s_mic.codec_dev);
        s_mic.codec_open = false;
    }
    if (s_mic.codec_dev) {
        esp_codec_dev_delete(s_mic.codec_dev);
        s_mic.codec_dev = NULL;
    }
    if (s_mic.codec_if) {
        audio_codec_delete_codec_if(s_mic.codec_if);
        s_mic.codec_if = NULL;
    }
    if (s_mic.data_if) {
        audio_codec_delete_data_if(s_mic.data_if);
        s_mic.data_if = NULL;
    }
    if (s_mic.ctrl_if) {
        audio_codec_delete_ctrl_if(s_mic.ctrl_if);
        s_mic.ctrl_if = NULL;
    }
    if (s_mic.rx_chan) {
        i2s_channel_disable(s_mic.rx_chan);
        i2s_del_channel(s_mic.rx_chan);
        s_mic.rx_chan = NULL;
    }
    s_mic.ready = false;
}
