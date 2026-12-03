// SPDX-License-Identifier: Apache-2.0
#include "private/cam_vision.h"

#ifdef RAYLIB_LITE_GAME_NATIVE

#include <atomic>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ppa.h"
#include "esp_board_manager.h"
#include "esp_cache.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_sensor_types.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"
#include "hand_detect.hpp"
#include "hand_gesture_recognition.hpp"
#include "linux/videodev2.h"
#include "private/cam_rps_view.h"
#include <sys/time.h>

static const char *TAG = "cam_vision";

extern "C" {
extern volatile uint32_t g_dvp_diag_eof_count;
extern volatile uint32_t g_dvp_diag_last_dma_bytes;
extern volatile uint32_t g_dvp_diag_start_count;
}

static constexpr size_t DMA_ALIGN = 128U;
static constexpr uint32_t V4L2_BUF_COUNT = 2U;
static constexpr float HAND_DETECT_MIN_SCORE = 0.25f;
static constexpr float HAND_DETECT_ZOOMOUT_MIN_SCORE = 0.22f;

/* Read true max sigmoid score across ESPDet's 3 heads even when below threshold. */
static float read_espdet_raw_max_score(HandDetect *detector)
{
    if (!detector) {
        return 0.0f;
    }
    dl::Model *raw = detector->get_raw_model(0);
    if (!raw) {
        return 0.0f;
    }
    const char *names[3] = {"score0", "score1", "score2"};
    float max_prob = 0.0f;
    for (int s = 0; s < 3; ++s) {
        dl::TensorBase *t = raw->get_output(names[s]);
        if (!t || !t->data || t->size <= 0) {
            continue;
        }
        float scale = DL_SCALE(t->exponent);
        float max_logit = -1e9f;
        if (t->dtype == dl::DATA_TYPE_INT8) {
            const int8_t *p = static_cast<const int8_t *>(t->data);
            int8_t best = p[0];
            for (int i = 1; i < t->size; ++i) {
                if (p[i] > best) best = p[i];
            }
            max_logit = static_cast<float>(best) * scale;
        } else if (t->dtype == dl::DATA_TYPE_INT16) {
            const int16_t *p = static_cast<const int16_t *>(t->data);
            int16_t best = p[0];
            for (int i = 1; i < t->size; ++i) {
                if (p[i] > best) best = p[i];
            }
            max_logit = static_cast<float>(best) * scale;
        }
        float prob = 1.0f / (1.0f + expf(-max_logit));
        if (prob > max_prob) {
            max_prob = prob;
        }
    }
    return max_prob;
}

static size_t align_up(size_t value, size_t alignment)
{
    return (value + alignment - 1U) & ~(alignment - 1U);
}

static uint32_t align_down_even(uint32_t value)
{
    return value & ~1U;
}

/** Classify top-K ESP-DL MobileNetV2 gesture predictions into Rock / Paper / Scissors.
 * Note: HaGRID MobileNetV2 has no dedicated "fist" class — closed fists fall into
 * "no_gesture" (or "like"/"dislike"), which is ALSO the model's uncertain/transitional
 * catch-all bucket. Therefore explicit finger classes ("two" for Scissors,
 * "five"/"four"/"three" for Paper) take priority over "no_gesture", and Rock requires
 * high "no_gesture"/fist probability with negligible open-finger evidence. */
static app_rps_choice_t classify_rps_topk(const std::vector<dl::cls::result_t> &res,
                                          float det_score,
                                          uint8_t *out_conf_pct,
                                          char *out_raw_label,
                                          size_t raw_label_cap)
{
    *out_conf_pct = 0U;
    if (out_raw_label && raw_label_cap > 0U) {
        out_raw_label[0] = '\0';
    }
    if (res.empty()) {
        return APP_RPS_NONE;
    }

    const char *top_cat = res[0].cat_name ? res[0].cat_name : "";
    float top_score = res[0].score;
    if (out_raw_label && raw_label_cap > 0U) {
        snprintf(out_raw_label, raw_label_cap, "%s", top_cat);
    }

    float s_one = 0.0f, s_two = 0.0f, s_three = 0.0f, s_four = 0.0f, s_five = 0.0f;
    float s_like = 0.0f, s_dislike = 0.0f, s_ok = 0.0f, s_no_gesture = 0.0f, s_no_hand = 0.0f;

    for (size_t i = 0; i < res.size(); ++i) {
        const char *c = res[i].cat_name;
        float sc = res[i].score;
        if (!c || sc <= 0.0f) {
            continue;
        }
        if (strcmp(c, "one") == 0) s_one += sc;
        else if (strcmp(c, "two") == 0) s_two += sc;
        else if (strcmp(c, "three") == 0) s_three += sc;
        else if (strcmp(c, "four") == 0) s_four += sc;
        else if (strcmp(c, "five") == 0) s_five += sc;
        else if (strcmp(c, "like") == 0) s_like += sc;
        else if (strcmp(c, "dislike") == 0) s_dislike += sc;
        else if (strcmp(c, "ok") == 0) s_ok += sc;
        else if (strcmp(c, "no_gesture") == 0) s_no_gesture += sc;
        else if (strcmp(c, "no_hand") == 0) s_no_hand += sc;
    }

    /* Reject background / non-hand frames cleanly (never default them to ROCK). */
    if (s_no_hand >= 0.60f || (strcmp(top_cat, "no_hand") == 0 && top_score >= 0.45f && det_score < 0.35f)) {
        return APP_RPS_NONE;
    }

    /* Angled peace signs occasionally split probability between "two" and "one";
     * a closed fist rarely activates "two". */
    const float p_scissors = s_two + ((s_two >= 0.05f) ? (s_one * 0.40f) : 0.0f);
    const float p_paper = s_five + s_four + s_three;
    const float p_rock_thumb = s_like + s_dislike;
    const float p_rock_all = s_no_gesture + p_rock_thumb + s_ok;

    app_rps_choice_t best = APP_RPS_NONE;
    float best_sc = 0.0f;

    if (p_scissors >= 0.16f && p_scissors >= p_paper * 0.85f) {
        best = APP_RPS_SCISSORS;
        best_sc = p_scissors;
    } else if (p_paper >= 0.14f && p_paper > p_scissors) {
        best = APP_RPS_PAPER;
        best_sc = p_paper;
    } else if (p_paper < 0.10f && p_scissors < 0.10f) {
        if (p_rock_thumb >= 0.45f) {
            best = APP_RPS_ROCK;
            best_sc = p_rock_thumb;
        } else if (s_no_gesture >= 0.58f && s_no_hand < 0.28f) {
            best = APP_RPS_ROCK;
            best_sc = s_no_gesture;
        } else if (p_rock_all >= 0.68f && s_no_hand < 0.25f) {
            best = APP_RPS_ROCK;
            best_sc = p_rock_all;
        }
    }

    if (best == APP_RPS_NONE) {
        return APP_RPS_NONE;
    }

    float pct = best_sc * 100.0f;
    if (pct < 1.0f) pct = 1.0f;
    if (pct > 99.0f) pct = 99.0f;
    *out_conf_pct = static_cast<uint8_t>(pct);
    return best;
}

/** Convert 160x160 native RGB565 upright preview into 160x160 RGB888 for ESP-DL,
 * computing average luma and applying gentle low-light shadow lift when dim. */
static uint8_t rgb565_to_ai_rgb888(const uint16_t *src565, uint8_t *dst888, size_t pixel_count)
{
    /* Pass A: Fast subsampled luma estimate */
    uint32_t luma_sum = 0U;
    uint32_t samples = 0U;
    for (size_t i = 0; i < pixel_count; i += 4U) {
        uint16_t p = src565[i];
        uint32_t r = ((p >> 11) & 31U) << 3;
        uint32_t g = ((p >> 5) & 63U) << 2;
        uint32_t b = (p & 31U) << 3;
        luma_sum += (r * 77U + g * 150U + b * 29U) >> 8;
        ++samples;
    }
    uint8_t luma_avg = samples ? static_cast<uint8_t>(luma_sum / samples) : 0U;

    /* Pass B: Build adaptive brightness lift LUT if room is dark (luma < 80) */
    uint8_t lut[256];
    bool use_lut = (luma_avg < 80U);
    if (use_lut) {
        float denom = (luma_avg < 24U) ? 24.0f : (float)luma_avg;
        float gain = 105.0f / denom;
        if (gain > 2.2f) gain = 2.2f;
        if (gain < 1.05f) gain = 1.05f;
        for (int v = 0; v < 256; ++v) {
            float boosted = powf((float)v / 255.0f, 0.82f) * 255.0f * (0.65f + 0.35f * gain);
            if (boosted > 255.0f) boosted = 255.0f;
            lut[v] = static_cast<uint8_t>(boosted);
        }
    }

    uint8_t *out = dst888;
    for (size_t i = 0; i < pixel_count; ++i) {
        uint16_t p = src565[i];
        uint8_t r = static_cast<uint8_t>((((p >> 11) & 31U) * 527U + 23U) >> 6);
        uint8_t g = static_cast<uint8_t>((((p >> 5) & 63U) * 259U + 33U) >> 6);
        uint8_t b = static_cast<uint8_t>(((p & 31U) * 527U + 23U) >> 6);
        if (use_lut) {
            r = lut[r];
            g = lut[g];
            b = lut[b];
        }
        out[0] = r;
        out[1] = g;
        out[2] = b;
        out += 3;
    }
    return luma_avg;
}

struct vision_runtime_t {
    SemaphoreHandle_t mutex = nullptr;
    TaskHandle_t task = nullptr;
    std::atomic<bool> active{false};
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> task_exited{false};

    /* Shared latest outputs (guarded by mutex) */
    cam_vision_reading_t reading = {};
    uint16_t *shared_preview = nullptr;
    bool has_preview_frame = false;

    /* Worker-owned hardware & AI resources */
    i2c_master_bus_handle_t subboard_i2c = nullptr;
    bool video_inited = false;
    int fd = -1;
    bool streaming = false;
    uint32_t cam_w = 0;
    uint32_t cam_h = 0;
    uint32_t cam_stride = 0;
    void *v4l2_bufs[V4L2_BUF_COUNT] = {};
    size_t v4l2_lens[V4L2_BUF_COUNT] = {};
    char last_err[16] = {};

    ppa_client_handle_t ppa = nullptr;
    uint16_t *ppa_preview_buf = nullptr;
    size_t ppa_preview_bytes = 0;
    uint8_t *ai_rgb_buf = nullptr;
    size_t ai_rgb_bytes = 0;
    uint8_t *ai_zoomout_buf = nullptr;

    HandDetect *detector = nullptr;
    hand_gesture_recognition::MobileNetV2 *classifier = nullptr;
    uint32_t log_counter = 0;
    uint32_t dq_err_counter = 0;
    bool first_frame_logged = false;
};

static vision_runtime_t s_vis;

static void shutdown_handler(void)
{
    s_vis.stop_requested.store(true);
    s_vis.active.store(false);
    for (int i = 0; i < 15 && !s_vis.task_exited.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void publish_status(app_cam_status_t st, const char *err_note = nullptr)
{
    if (!s_vis.mutex) {
        return;
    }
    if (xSemaphoreTake(s_vis.mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        s_vis.reading.cam_status = st;
        if (st != APP_CAM_STATUS_READY) {
            s_vis.reading.hand_detected = false;
            s_vis.reading.gesture = APP_RPS_NONE;
            s_vis.reading.confidence_pct = 0U;
            s_vis.reading.det_score_pct = 0U;
            if (err_note && err_note[0] != '\0') {
                snprintf(s_vis.reading.raw_label, sizeof(s_vis.reading.raw_label), "%s", err_note);
            } else {
                s_vis.reading.raw_label[0] = '\0';
            }
            s_vis.has_preview_frame = false;
        }
        xSemaphoreGive(s_vis.mutex);
    }
}

static void force_camera_flash_off(void)
{
    /* Keep camera flash LED off (active-low on GPIO34). */
    gpio_config_t flash_cfg = {};
    flash_cfg.pin_bit_mask = BIT64(GPIO_NUM_34);
    flash_cfg.mode = GPIO_MODE_OUTPUT_OD;
    flash_cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    flash_cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    flash_cfg.intr_type = GPIO_INTR_DISABLE;
    (void)gpio_set_level(GPIO_NUM_34, 1);
    (void)gpio_config(&flash_cfg);
    (void)gpio_sleep_sel_dis(GPIO_NUM_34);
}

/**
 * Resolve the ESP-Mosaico left subboard I2C bus (SDA=GPIO0, SCL=GPIO1):
 * - v1.0 (eFuse 0x0100): shared with mainboard I2C0 ("i2c_master").
 * - v1.1/v1.2 (eFuse 0x0101/0x0102): mainboard I2C0 moved to GPIO56/GPIO3;
 *   subboard camera uses dedicated I2C1 on GPIO0(SDA)/GPIO1(SCL).
 */
static i2c_master_bus_handle_t get_subboard_i2c_bus(uint16_t *out_hw_ver)
{
    uint16_t hw_ver = 0x0100U;
    if (esp_efuse_read_field_blob(ESP_EFUSE_USER_DATA, &hw_ver, sizeof(hw_ver) * 8U) != ESP_OK) {
        hw_ver = 0x0100U;
    }
    if (out_hw_ver) {
        *out_hw_ver = hw_ver;
    }

    if (hw_ver == 0x0100U) {
        i2c_master_bus_handle_t bus = nullptr;
        esp_err_t ret = esp_board_manager_get_periph_handle("i2c_master", (void **)&bus);
        if (ret == ESP_OK && bus) {
            return bus;
        }
        ESP_LOGW(TAG, "v1.0 i2c_master unavailable: %s", esp_err_to_name(ret));
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "I2C0 %x", (unsigned)ret);
        return nullptr;
    }

    /* v1.1 / v1.2: try board-manager "i2c_subboard" first, else create I2C_NUM_1 on GPIO0/GPIO1. */
    i2c_master_bus_handle_t bus = nullptr;
    if (esp_board_manager_get_periph_handle("i2c_subboard", (void **)&bus) == ESP_OK && bus) {
        return bus;
    }
    if (!s_vis.subboard_i2c) {
        i2c_master_bus_config_t cfg = {};
        cfg.i2c_port = I2C_NUM_1;
        cfg.clk_source = I2C_CLK_SRC_DEFAULT;
        cfg.sda_io_num = GPIO_NUM_0;
        cfg.scl_io_num = GPIO_NUM_1;
        cfg.glitch_ignore_cnt = 7;
        cfg.flags.enable_internal_pullup = true;
        esp_err_t ret = i2c_new_master_bus(&cfg, &s_vis.subboard_i2c);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Create v%u.%u subboard I2C1 (SDA=0,SCL=1) failed: %s",
                     (unsigned)(hw_ver >> 8), (unsigned)(hw_ver & 0xFFU), esp_err_to_name(ret));
            snprintf(s_vis.last_err, sizeof(s_vis.last_err), "I2C1 %x", (unsigned)ret);
            return nullptr;
        }
        ESP_LOGI(TAG, "Created v%u.%u subboard I2C1 (SDA=0, SCL=1)",
                 (unsigned)(hw_ver >> 8), (unsigned)(hw_ver & 0xFFU));
    }
    return s_vis.subboard_i2c;
}

static void close_camera_device(void)
{
    if (s_vis.fd >= 0) {
        if (s_vis.streaming) {
            enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            (void)ioctl(s_vis.fd, VIDIOC_STREAMOFF, &type);
            s_vis.streaming = false;
        }
        for (uint32_t i = 0; i < V4L2_BUF_COUNT; ++i) {
            if (s_vis.v4l2_bufs[i] && s_vis.v4l2_bufs[i] != MAP_FAILED) {
                munmap(s_vis.v4l2_bufs[i], s_vis.v4l2_lens[i]);
            }
            s_vis.v4l2_bufs[i] = nullptr;
            s_vis.v4l2_lens[i] = 0;
        }
        close(s_vis.fd);
        s_vis.fd = -1;
    }
}

static bool sc101iot_read_paged_reg(int fd, uint8_t page, uint8_t reg_addr, uint8_t *out_val)
{
    esp_cam_sensor_reg_val_t page_reg = { .regaddr = 0xF0U, .value = page };
    struct v4l2_ext_control ctrl = {};
    ctrl.id = ESP_CAM_SENSOR_IOC_S_REG;
    ctrl.size = sizeof(page_reg);
    ctrl.p_u8 = reinterpret_cast<uint8_t *>(&page_reg);
    struct v4l2_ext_controls ctrls = {};
    ctrls.ctrl_class = V4L2_CTRL_CLASS_ESP_CAM_IOCTL;
    ctrls.count = 1;
    ctrls.controls = &ctrl;
    if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &ctrls) != 0) {
        return false;
    }
    esp_cam_sensor_reg_val_t reg = { .regaddr = reg_addr, .value = 0U };
    ctrl.id = ESP_CAM_SENSOR_IOC_G_REG;
    ctrl.size = sizeof(reg);
    ctrl.p_u8 = reinterpret_cast<uint8_t *>(&reg);
    if (ioctl(fd, VIDIOC_G_EXT_CTRLS, &ctrls) != 0) {
        return false;
    }
    *out_val = static_cast<uint8_t>(reg.value);
    return true;
}

static bool sc101iot_write_paged_reg(int fd, uint8_t page, uint8_t reg_addr, uint8_t val)
{
    esp_cam_sensor_reg_val_t page_reg = { .regaddr = 0xF0U, .value = page };
    struct v4l2_ext_control ctrl = {};
    ctrl.id = ESP_CAM_SENSOR_IOC_S_REG;
    ctrl.size = sizeof(page_reg);
    ctrl.p_u8 = reinterpret_cast<uint8_t *>(&page_reg);
    struct v4l2_ext_controls ctrls = {};
    ctrls.ctrl_class = V4L2_CTRL_CLASS_ESP_CAM_IOCTL;
    ctrls.count = 1;
    ctrls.controls = &ctrl;
    if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &ctrls) != 0) {
        return false;
    }
    esp_cam_sensor_reg_val_t reg = { .regaddr = reg_addr, .value = val };
    ctrl.id = ESP_CAM_SENSOR_IOC_S_REG;
    ctrl.size = sizeof(reg);
    ctrl.p_u8 = reinterpret_cast<uint8_t *>(&reg);
    return ioctl(fd, VIDIOC_S_EXT_CTRLS, &ctrls) == 0;
}

static uint16_t query_and_tune_sensor(int fd)
{
    esp_cam_sensor_id_t sid = {};
    struct v4l2_ext_control id_ctrl = {};
    id_ctrl.id = ESP_CAM_SENSOR_IOC_G_CHIP_ID;
    id_ctrl.size = sizeof(sid);
    id_ctrl.p_u8 = reinterpret_cast<uint8_t *>(&sid);
    struct v4l2_ext_controls id_ctrls = {};
    id_ctrls.ctrl_class = V4L2_CTRL_CLASS_ESP_CAM_IOCTL;
    id_ctrls.count = 1;
    id_ctrls.controls = &id_ctrl;
    if (ioctl(fd, VIDIOC_G_EXT_CTRLS, &id_ctrls) != 0) {
        return 0U;
    }
    ESP_LOGI(TAG, "Camera sensor PID=0x%04" PRIx16 " PWDN48=%d RST53=%d",
             sid.pid, gpio_get_level(GPIO_NUM_48), gpio_get_level(GPIO_NUM_53));
    if (sid.pid == 0xDA4AU) {
        /* Release GPIO53 (RESET) HIGH in case ov3640_power_off() left it LOW during auto-detect! */
        if (gpio_get_level(GPIO_NUM_53) == 0) {
            gpio_set_level(GPIO_NUM_53, 1);
            vTaskDelay(pdMS_TO_TICKS(15));
            ESP_LOGI(TAG, "Released GPIO53 RESET=1 for SC101IOT");
        }
        uint8_t reg40 = 0;
        if (sc101iot_read_paged_reg(fd, 0x36U, 0x40U, &reg40)) {
            uint8_t next_val = static_cast<uint8_t>(reg40 & ~0x03U);
            if (sc101iot_write_paged_reg(fd, 0x36U, 0x40U, next_val)) {
                ESP_LOGI(TAG, "SC101IOT PCLK delay set 0x3640=0x%02x (was 0x%02x)",
                         (unsigned)next_val, (unsigned)reg40);
            }
        }
    }
    return sid.pid;
}

static bool init_camera_once(void)
{
    if (s_vis.fd >= 0 && s_vis.streaming) {
        return true;
    }

    s_vis.last_err[0] = '\0';

    if (!s_vis.video_inited) {
        force_camera_flash_off();

        /* Release USB Serial/JTAG pad on GPIO33 (DVP D2) and reset GPIO14 (DVP D4). */
        usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
        usb_serial_jtag_ll_phy_enable_pad(false);
        usb_serial_jtag_ll_enable_bus_clock(false);
        (void)gpio_reset_pin(GPIO_NUM_33);
        (void)gpio_reset_pin(GPIO_NUM_14);

        uint16_t hw_ver = 0x0100U;
        i2c_master_bus_handle_t i2c_bus = get_subboard_i2c_bus(&hw_ver);
        if (!i2c_bus) {
            return false;
        }

        /* Probe subboard slot EEPROMs (0x50=LEFT when GPIO14=0, 0x51=RIGHT when GPIO39=1) & sensor addrs */
        {
            gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT);
            gpio_set_level(GPIO_NUM_14, 0);
            gpio_set_direction(GPIO_NUM_39, GPIO_MODE_OUTPUT);
            gpio_set_level(GPIO_NUM_39, 1);
            vTaskDelay(pdMS_TO_TICKS(5));
            bool ack50 = (i2c_master_probe(i2c_bus, 0x50, 30) == ESP_OK);
            bool ack51 = (i2c_master_probe(i2c_bus, 0x51, 30) == ESP_OK);
            bool ack68 = (i2c_master_probe(i2c_bus, 0x68, 30) == ESP_OK);
            bool ack3c = (i2c_master_probe(i2c_bus, 0x3C, 30) == ESP_OK);
            ESP_LOGI(TAG, "I2C1 probe: 0x50(L_EEP)=%d 0x51(R_EEP)=%d 0x68(SC101)=%d 0x3C(OV3640)=%d",
                     ack50, ack51, ack68, ack3c);
            (void)gpio_reset_pin(GPIO_NUM_14);

            /* On software reset (e.g. OTA/Vibe Mode reboot), VCC_3V3 stays ON so SC101IOT
             * never gets a POR. Pulse RST(GPIO53) + PWDN(GPIO48) 0->1 and issue SC101IOT
             * software reset (0x3103=0x01) so the sensor starts cleanly before format init. */
            if (ack68) {
                gpio_config_t pcfg = {};
                pcfg.pin_bit_mask = BIT64(GPIO_NUM_48) | BIT64(GPIO_NUM_53);
                pcfg.mode = GPIO_MODE_OUTPUT;
                (void)gpio_config(&pcfg);
                (void)gpio_set_level(GPIO_NUM_48, 0);
                (void)gpio_set_level(GPIO_NUM_53, 0);
                vTaskDelay(pdMS_TO_TICKS(30));
                (void)gpio_set_level(GPIO_NUM_48, 1);
                (void)gpio_set_level(GPIO_NUM_53, 1);
                vTaskDelay(pdMS_TO_TICKS(35));

                i2c_device_config_t sc_cfg = {};
                sc_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
                sc_cfg.device_address = 0x68;
                sc_cfg.scl_speed_hz = 100000;
                i2c_master_dev_handle_t sc_dev = nullptr;
                if (i2c_master_bus_add_device(i2c_bus, &sc_cfg, &sc_dev) == ESP_OK && sc_dev) {
                    const uint8_t page31[2] = {0xF0, 0x31};
                    const uint8_t swrst[2]  = {0x03, 0x01};
                    esp_err_t r1 = i2c_master_transmit(sc_dev, page31, sizeof(page31), 50);
                    esp_err_t r2 = i2c_master_transmit(sc_dev, swrst, sizeof(swrst), 50);
                    ESP_LOGI(TAG, "SC101IOT pre-init PWDN 0->1 + sw_reset (0x3103=1): r1=%s r2=%s",
                             esp_err_to_name(r1), esp_err_to_name(r2));
                    (void)i2c_master_bus_rm_device(sc_dev);
                    vTaskDelay(pdMS_TO_TICKS(25));
                }
            }
        }

        /* Allow camera subboard on-module XCLK oscillator to settle before SCCB probe. */
        vTaskDelay(pdMS_TO_TICKS(25));

        esp_cam_ctlr_dvp_pin_config_t dvp_pins = {};
        dvp_pins.data_width = CAM_CTLR_DATA_WIDTH_8;
        dvp_pins.data_io[0] = GPIO_NUM_16;
        dvp_pins.data_io[1] = GPIO_NUM_15;
        dvp_pins.data_io[2] = GPIO_NUM_33;
        dvp_pins.data_io[3] = GPIO_NUM_4;
        dvp_pins.data_io[4] = GPIO_NUM_14;
        dvp_pins.data_io[5] = GPIO_NUM_12;
        dvp_pins.data_io[6] = GPIO_NUM_18;
        dvp_pins.data_io[7] = GPIO_NUM_13;
        dvp_pins.vsync_io = GPIO_NUM_55;
        dvp_pins.de_io = GPIO_NUM_19;
        dvp_pins.pclk_io = GPIO_NUM_17;
        dvp_pins.xclk_io = GPIO_NUM_NC;

        esp_video_init_dvp_config_t dvp_cfg = {};
        dvp_cfg.sccb_config.init_sccb = false;
        dvp_cfg.sccb_config.i2c_handle = i2c_bus;
        dvp_cfg.sccb_config.freq = 100000;
        dvp_cfg.reset_pin = GPIO_NUM_53;
        dvp_cfg.pwdn_pin = GPIO_NUM_48;
        dvp_cfg.dvp_pin = dvp_pins;
        dvp_cfg.xclk_freq = 0;

        esp_video_init_config_t vcfg = {};
        vcfg.dvp = &dvp_cfg;

        esp_err_t vret = esp_video_init_with_flags(&vcfg, ESP_VIDEO_INIT_FLAGS_DVP);
        if (vret != ESP_OK) {
            ESP_LOGW(TAG, "No DVP camera detected on left slot (v%u.%u): %s",
                     (unsigned)(hw_ver >> 8), (unsigned)(hw_ver & 0xFFU), esp_err_to_name(vret));
            snprintf(s_vis.last_err, sizeof(s_vis.last_err), "NOCAM v%u.%u",
                     (unsigned)(hw_ver >> 8), (unsigned)(hw_ver & 0xFFU));
            return false;
        }
        s_vis.video_inited = true;
    }

    s_vis.fd = open(ESP_VIDEO_DVP_DEVICE_NAME, O_RDWR);
    if (s_vis.fd < 0) {
        ESP_LOGW(TAG, "open %s failed errno=%d", ESP_VIDEO_DVP_DEVICE_NAME, errno);
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "OPEN %d", errno);
        return false;
    }

    /* Check sensor ID & release GPIO53=1 BEFORE VIDIOC_S_FMT in case ov3640_power_off() pulled it LOW */
    uint16_t sensor_pid = query_and_tune_sensor(s_vis.fd);

    struct v4l2_format fmt = {};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_vis.fd, VIDIOC_G_FMT, &fmt) != 0) {
        ESP_LOGW(TAG, "VIDIOC_G_FMT failed errno=%d", errno);
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "GFMT %d", errno);
        close_camera_device();
        return false;
    }
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_UYVY;
    if (ioctl(s_vis.fd, VIDIOC_S_FMT, &fmt) != 0) {
        ESP_LOGW(TAG, "VIDIOC_S_FMT UYVY failed errno=%d", errno);
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "SFMT %d", errno);
        close_camera_device();
        return false;
    }
    if (sensor_pid == 0xDA4AU) {
        uint8_t reg40 = 0;
        if (sc101iot_read_paged_reg(s_vis.fd, 0x36U, 0x40U, &reg40)) {
            uint8_t next_val = static_cast<uint8_t>(reg40 & ~0x03U);
            if (sc101iot_write_paged_reg(s_vis.fd, 0x36U, 0x40U, next_val)) {
                ESP_LOGI(TAG, "SC101IOT post-SFMT PCLK delay 0x3640=0x%02x (was 0x%02x)",
                         (unsigned)next_val, (unsigned)reg40);
            }
        }
    }
    s_vis.cam_w = fmt.fmt.pix.width;
    s_vis.cam_h = fmt.fmt.pix.height;
    s_vis.cam_stride = fmt.fmt.pix.bytesperline ? fmt.fmt.pix.bytesperline : (s_vis.cam_w * 2U);

    struct timeval dq_timeout = {};
    dq_timeout.tv_sec = 1;
    dq_timeout.tv_usec = 0;
    if (ioctl(s_vis.fd, VIDIOC_S_DQBUF_TIMEOUT, &dq_timeout) != 0) {
        ESP_LOGW(TAG, "VIDIOC_S_DQBUF_TIMEOUT failed errno=%d", errno);
    }

    struct v4l2_requestbuffers req = {};
    req.count = V4L2_BUF_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(s_vis.fd, VIDIOC_REQBUFS, &req) != 0 || req.count < 1U) {
        ESP_LOGW(TAG, "VIDIOC_REQBUFS failed errno=%d", errno);
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "REQB %d", errno);
        close_camera_device();
        return false;
    }

    for (uint32_t i = 0; i < V4L2_BUF_COUNT; ++i) {
        struct v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (ioctl(s_vis.fd, VIDIOC_QUERYBUF, &buf) != 0) {
            snprintf(s_vis.last_err, sizeof(s_vis.last_err), "QRYB %d", errno);
            close_camera_device();
            return false;
        }
        s_vis.v4l2_lens[i] = buf.length;
        s_vis.v4l2_bufs[i] = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, s_vis.fd, buf.m.offset);
        if (s_vis.v4l2_bufs[i] == MAP_FAILED) {
            s_vis.v4l2_bufs[i] = nullptr;
            snprintf(s_vis.last_err, sizeof(s_vis.last_err), "MMAP %d", errno);
            close_camera_device();
            return false;
        }
        if (ioctl(s_vis.fd, VIDIOC_QBUF, &buf) != 0) {
            snprintf(s_vis.last_err, sizeof(s_vis.last_err), "QBUF %d", errno);
            close_camera_device();
            return false;
        }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_vis.fd, VIDIOC_STREAMON, &type) != 0) {
        ESP_LOGW(TAG, "VIDIOC_STREAMON failed errno=%d", errno);
        snprintf(s_vis.last_err, sizeof(s_vis.last_err), "STRM %d", errno);
        close_camera_device();
        return false;
    }
    if (sensor_pid == 0xDA4AU) {
        uint8_t sleep_reg = 0xFFU;
        if (sc101iot_read_paged_reg(s_vis.fd, 0x31U, 0x00U, &sleep_reg)) {
            ESP_LOGI(TAG, "SC101IOT post-STREAMON 0x3100=0x%02x", (unsigned)sleep_reg);
            if ((sleep_reg & 0x01U) == 0U) {
                sc101iot_write_paged_reg(s_vis.fd, 0x31U, 0x00U, static_cast<uint8_t>(sleep_reg | 0x01U));
                ESP_LOGW(TAG, "Forced SC101IOT 0x3100 wake bit=1");
            }
        }
    }
    s_vis.streaming = true;
    ESP_LOGI(TAG, "DVP camera streaming %" PRIu32 "x%" PRIu32 " UYVY stride=%" PRIu32,
             s_vis.cam_w, s_vis.cam_h, s_vis.cam_stride);
    return true;
}

static inline void ensure_pie_force_align(void)
{
#if CONFIG_IDF_TARGET_ESP32P4 || CONFIG_IDF_TARGET_ESP32S31
    /* ESP32-S31 boots with PIE_CFG=0x3 (HW_MISALIGN=1), which breaks esp-dl's
     * esp.ld.128.usar.ip + esp.src.q unaligned loads and dl_esp32p4_memcpy.
     * Force FORCE_ALIGN before model loading and before every inference! */
    dl_esp32p4_cfg_misalign(FORCE_ALIGN, FORCE_ALIGN);
    dl_esp32p4_cfg_round(ROUND_MODE_HALF_EVEN);
#endif
}

static bool init_ppa_and_models(void)
{
    ensure_pie_force_align();
    if (!s_vis.ppa) {
        ppa_client_config_t pcfg = {};
        pcfg.oper_type = PPA_OPERATION_SRM;
        pcfg.max_pending_trans_num = 1;
        if (ppa_register_client(&pcfg, &s_vis.ppa) != ESP_OK) {
            ESP_LOGE(TAG, "PPA register failed");
            return false;
        }
    }
    const uint32_t dma_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    if (!s_vis.ppa_preview_buf) {
        s_vis.ppa_preview_bytes = align_up(CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * sizeof(uint16_t), DMA_ALIGN);
        s_vis.ppa_preview_buf = static_cast<uint16_t *>(
            heap_caps_aligned_calloc(DMA_ALIGN, 1, s_vis.ppa_preview_bytes, dma_caps));
    }
    if (!s_vis.ai_rgb_buf) {
        s_vis.ai_rgb_bytes = align_up(CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * 3U, DMA_ALIGN);
        s_vis.ai_rgb_buf = static_cast<uint8_t *>(
            heap_caps_aligned_calloc(DMA_ALIGN, 1, s_vis.ai_rgb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!s_vis.ai_zoomout_buf) {
        s_vis.ai_zoomout_buf = static_cast<uint8_t *>(
            heap_caps_aligned_calloc(DMA_ALIGN, 1, s_vis.ai_rgb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!s_vis.ppa_preview_buf || !s_vis.ai_rgb_buf || !s_vis.ai_zoomout_buf) {
        ESP_LOGE(TAG, "Failed to allocate preview/AI buffers");
        return false;
    }

    if (!s_vis.detector) {
        ESP_LOGI(TAG, "Loading ESP-DL HandDetect (thr=%.2f) + HandGestureCls (top-5)...", HAND_DETECT_MIN_SCORE);
        s_vis.detector = new HandDetect(HandDetect::ESPDET_PICO_224_224_HAND, false);
        if (s_vis.detector) {
            s_vis.detector->set_score_thr(HAND_DETECT_ZOOMOUT_MIN_SCORE, 0);
        }
    }
    if (!s_vis.classifier) {
        /* Instantiate MobileNetV2 directly with topk=5 (avoids ClsWrapper::set_topk bug in esp-dl). */
        s_vis.classifier = new hand_gesture_recognition::MobileNetV2(
            "mobilenetv2_0_5_128_128_gesture.espdl", 5, -1e9f);
    }
    return (s_vis.detector != nullptr && s_vis.classifier != nullptr);
}

static void process_one_frame(void)
{
    if (!s_vis.first_frame_logged && s_vis.dq_err_counter == 0U) {
        ESP_LOGI(TAG, "Waiting for first DVP frame (VIDIOC_DQBUF)...");
    }
    struct v4l2_buffer buf = {};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (ioctl(s_vis.fd, VIDIOC_DQBUF, &buf) != 0) {
        int err = errno;
        if ((s_vis.dq_err_counter % 5U) == 0U) {
            int prev_v = gpio_get_level(GPIO_NUM_55);
            int prev_d = gpio_get_level(GPIO_NUM_19);
            int prev_p = gpio_get_level(GPIO_NUM_17);
            uint32_t ev = 0, ed = 0, ep = 0;
            for (int k = 0; k < 5000; ++k) {
                int v = gpio_get_level(GPIO_NUM_55);
                int d = gpio_get_level(GPIO_NUM_19);
                int p = gpio_get_level(GPIO_NUM_17);
                if (v != prev_v) { ++ev; prev_v = v; }
                if (d != prev_d) { ++ed; prev_d = d; }
                if (p != prev_p) { ++ep; prev_p = p; }
            }
            ESP_LOGW(TAG, "DQBUF #%u err=%d | st=%" PRIu32 " eof=%" PRIu32 " dma=%" PRIu32
                          " | V55=%u(%d) D19=%u(%d) P17=%u(%d)",
                     (unsigned)s_vis.dq_err_counter, err,
                     g_dvp_diag_start_count, g_dvp_diag_eof_count, g_dvp_diag_last_dma_bytes,
                     (unsigned)ev, prev_v, (unsigned)ed, prev_d, (unsigned)ep, prev_p);
            if (!s_vis.first_frame_logged && s_vis.mutex &&
                xSemaphoreTake(s_vis.mutex, pdMS_TO_TICKS(5)) == pdTRUE) {
                snprintf(s_vis.reading.raw_label, sizeof(s_vis.reading.raw_label),
                         "E%" PRIu32 " P%u V%u", g_dvp_diag_eof_count,
                         (unsigned)(ep > 999 ? 999 : ep), (unsigned)(ev > 99 ? 99 : ev));
                xSemaphoreGive(s_vis.mutex);
            }
        }
        ++s_vis.dq_err_counter;
        vTaskDelay(pdMS_TO_TICKS(20));
        return;
    }

    if (!s_vis.first_frame_logged) {
        ESP_LOGI(TAG, "First DVP frame received! idx=%" PRIu32 " bytesused=%" PRIu32 " flags=0x%" PRIx32 " len=%u",
                 buf.index, buf.bytesused, buf.flags, (unsigned)s_vis.v4l2_lens[buf.index]);
    }

    void *raw_data = s_vis.v4l2_bufs[buf.index];
    size_t raw_len = s_vis.v4l2_lens[buf.index];

    /* Exact 640x640 crop * 0.25 (4/16 PPA step) = 160x160 full-bleed with ZERO black margins! */
    uint32_t min_dim = s_vis.cam_w < s_vis.cam_h ? s_vis.cam_w : s_vis.cam_h;
    uint32_t crop = (min_dim >= 640U) ? 640U : (min_dim & ~15U);
    float exact_scale = (float)CAM_RPS_PREVIEW_W / (float)crop;
    uint32_t off_x = align_down_even((s_vis.cam_w - crop) / 2U);
    uint32_t off_y = align_down_even((s_vis.cam_h - crop) / 2U);

    esp_err_t ret = esp_cache_msync(raw_data, raw_len,
                                    ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "cache_msync raw failed: %s (ptr=%p len=%u)", esp_err_to_name(ret), raw_data, (unsigned)raw_len);
    }
    if (ret == ESP_OK) {
        ret = esp_cache_msync(s_vis.ppa_preview_buf, s_vis.ppa_preview_bytes,
                              ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "cache_msync ppa C2M failed: %s", esp_err_to_name(ret));
        }
    }

    /* Single exact PPA pass: UYVY 640x640 -> upright mirrored RGB565 160x160 */
    if (ret == ESP_OK) {
        ppa_srm_oper_config_t op = {};
        op.in.buffer = raw_data;
        op.in.pic_w = s_vis.cam_stride / 2U;
        op.in.pic_h = s_vis.cam_h;
        op.in.block_w = crop;
        op.in.block_h = crop;
        op.in.block_offset_x = off_x;
        op.in.block_offset_y = off_y;
        op.in.srm_cm = PPA_SRM_COLOR_MODE_YUV422_UYVY;
        op.in.yuv_range = PPA_COLOR_RANGE_LIMIT;
        op.in.yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601;
        op.out.buffer = s_vis.ppa_preview_buf;
        op.out.buffer_size = s_vis.ppa_preview_bytes;
        op.out.pic_w = CAM_RPS_PREVIEW_W;
        op.out.pic_h = CAM_RPS_PREVIEW_H;
        op.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
        op.rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
        op.scale_x = exact_scale;
        op.scale_y = exact_scale;
        op.mirror_y = true;
        op.mode = PPA_TRANS_MODE_BLOCKING;
        ret = ppa_do_scale_rotate_mirror(s_vis.ppa, &op);
        if (ret == ESP_OK) {
            ret = esp_cache_msync(s_vis.ppa_preview_buf, s_vis.ppa_preview_bytes,
                                  ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
            if (ret != ESP_OK) {
                ESP_LOGW(TAG, "cache_msync ppa M2C failed: %s", esp_err_to_name(ret));
            }
        } else {
            ESP_LOGW(TAG, "PPA preview failed: %s (crop=%" PRIu32 " scale=%.4f)",
                     esp_err_to_name(ret), crop, exact_scale);
        }
    }

    /* Return V4L2 buffer immediately before running CPU/SIMD neural net inference! */
    (void)ioctl(s_vis.fd, VIDIOC_QBUF, &buf);

    /* Publish live preview immediately so viewfinder is responsive even during AI inference! */
    if (ret == ESP_OK && s_vis.mutex && xSemaphoreTake(s_vis.mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        if (s_vis.shared_preview) {
            memcpy(s_vis.shared_preview, s_vis.ppa_preview_buf,
                   CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * sizeof(uint16_t));
            s_vis.has_preview_frame = true;
        }
        xSemaphoreGive(s_vis.mutex);
    }

    cam_vision_reading_t next = {};
    next.cam_status = APP_CAM_STATUS_READY;

    if (ret == ESP_OK && s_vis.detector && s_vis.classifier) {
        ensure_pie_force_align();
        /* Convert EXACT upright preview image to RGB888 (guaranteed identical orientation & colors!) */
        next.luma_avg = rgb565_to_ai_rgb888(
            s_vis.ppa_preview_buf, s_vis.ai_rgb_buf, CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H);
        if (!s_vis.first_frame_logged) {
            ESP_LOGI(TAG, "PPA ok! luma=%u, running HandDetect...", (unsigned)next.luma_avg);
        }

        dl::image::img_t img = {
            .data = s_vis.ai_rgb_buf,
            .width = static_cast<uint16_t>(CAM_RPS_PREVIEW_W),
            .height = static_cast<uint16_t>(CAM_RPS_PREVIEW_H),
            .pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB888,
        };

        auto &detect_res = s_vis.detector->run(img);
        bool has_box = false;
        int bx1 = 0, by1 = 0, bx2 = 0, by2 = 0;
        float best_score = 0.0f;
        float max_det = 0.0f;
        for (const auto &h : detect_res) {
            if (h.score > max_det) {
                max_det = h.score;
            }
            if (h.score >= HAND_DETECT_MIN_SCORE && h.score > best_score) {
                best_score = h.score;
                bx1 = h.box[0];
                by1 = h.box[1];
                bx2 = h.box[2];
                by2 = h.box[3];
                has_box = true;
            }
        }
        float raw_max_det = (max_det > 0.0f) ? max_det : read_espdet_raw_max_score(s_vis.detector);

        /* Pass 2: Close-up zoom-out HandDetect! When the player holds their hand close
         * (10-25cm), it fills 70-90% of the 160x160 viewfinder, exceeding ESPDet's
         * trained scale. Shrinking to 96x96 centered on neutral-114 padding restores
         * ESPDet's sweet spot and returns the exact tight crop for MobileNetV2! */
        bool used_zoomout = false;
        if (!has_box && s_vis.ai_zoomout_buf && next.luma_avg >= 18U) {
            constexpr int ZW = 96;
            constexpr int ZOFF = (CAM_RPS_PREVIEW_W - ZW) / 2; /* 32 */
            memset(s_vis.ai_zoomout_buf, 114, CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * 3U);
            for (int y = 0; y < ZW; ++y) {
                int sy = (y * CAM_RPS_PREVIEW_H) / ZW;
                const uint8_t *srow = s_vis.ai_rgb_buf + sy * CAM_RPS_PREVIEW_W * 3;
                uint8_t *drow = s_vis.ai_zoomout_buf + ((y + ZOFF) * CAM_RPS_PREVIEW_W + ZOFF) * 3;
                for (int x = 0; x < ZW; ++x) {
                    int sx = (x * CAM_RPS_PREVIEW_W) / ZW;
                    const uint8_t *sp = srow + sx * 3;
                    drow[x * 3 + 0] = sp[0];
                    drow[x * 3 + 1] = sp[1];
                    drow[x * 3 + 2] = sp[2];
                }
            }
            dl::image::img_t zimg = {
                .data = s_vis.ai_zoomout_buf,
                .width = static_cast<uint16_t>(CAM_RPS_PREVIEW_W),
                .height = static_cast<uint16_t>(CAM_RPS_PREVIEW_H),
                .pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB888,
            };
            auto &zres = s_vis.detector->run(zimg);
            float zmax = 0.0f;
            for (const auto &h : zres) {
                if (h.score > zmax) zmax = h.score;
                if (h.score >= HAND_DETECT_ZOOMOUT_MIN_SCORE && h.score > best_score) {
                    best_score = h.score;
                    bx1 = (h.box[0] - ZOFF) * CAM_RPS_PREVIEW_W / ZW;
                    by1 = (h.box[1] - ZOFF) * CAM_RPS_PREVIEW_H / ZW;
                    bx2 = (h.box[2] - ZOFF) * CAM_RPS_PREVIEW_W / ZW;
                    by2 = (h.box[3] - ZOFF) * CAM_RPS_PREVIEW_H / ZW;
                    if (bx1 < 0) bx1 = 0;
                    if (by1 < 0) by1 = 0;
                    if (bx2 > CAM_RPS_PREVIEW_W) bx2 = CAM_RPS_PREVIEW_W;
                    if (by2 > CAM_RPS_PREVIEW_H) by2 = CAM_RPS_PREVIEW_H;
                    has_box = (bx2 - bx1 >= 12 && by2 - by1 >= 12);
                    used_zoomout = has_box;
                }
            }
            float zraw = (zmax > 0.0f) ? zmax : read_espdet_raw_max_score(s_vis.detector);
            if (zraw > raw_max_det) {
                raw_max_det = zraw;
            }
        }

        next.det_score_pct = static_cast<uint8_t>(raw_max_det > 1.0f ? 100.0f : (raw_max_det * 100.0f));

        bool used_fallback_crop = false;
        std::vector<dl::cls::result_t> cls_res;

        if (has_box) {
            int bw = bx2 - bx1;
            int bh = by2 - by1;

            /* Build a square aspect-ratio-preserving crop (+18% margin) because MobileNetV2
             * resizes directly to 128x128 without letterbox; squaring prevents stretching
             * tall peace-sign or slanted palm crops into blobs that look like no_gesture! */
            int side = (bw > bh ? bw : bh) * 118 / 100;
            if (side < 24) side = 24;
            if (side > CAM_RPS_PREVIEW_W) side = CAM_RPS_PREVIEW_W;
            int mid_x = (bx1 + bx2) / 2;
            int mid_y = (by1 + by2) / 2;
            int cx1 = mid_x - side / 2;
            int cy1 = mid_y - side / 2;
            if (cx1 < 0) cx1 = 0;
            if (cy1 < 0) cy1 = 0;
            int cx2 = cx1 + side;
            int cy2 = cy1 + side;
            if (cx2 > CAM_RPS_PREVIEW_W) {
                cx2 = CAM_RPS_PREVIEW_W;
                cx1 = cx2 - side;
                if (cx1 < 0) cx1 = 0;
            }
            if (cy2 > CAM_RPS_PREVIEW_H) {
                cy2 = CAM_RPS_PREVIEW_H;
                cy1 = cy2 - side;
                if (cy1 < 0) cy1 = 0;
            }

            if (cx2 - cx1 >= 8 && cy2 - cy1 >= 8) {
                std::vector<int> crop_area = {cx1, cy1, cx2, cy2};
                cls_res = s_vis.classifier->run_crop(img, crop_area);
                uint8_t conf_pct = 0U;
                app_rps_choice_t g = classify_rps_topk(
                    cls_res, best_score, &conf_pct, next.raw_label, sizeof(next.raw_label));

                if (g != APP_RPS_NONE) {
                    next.hand_detected = true;
                    next.gesture = g;
                    next.confidence_pct = conf_pct;
                }

                int rx1 = bx1 < 0 ? 0 : bx1;
                int ry1 = by1 < 0 ? 0 : by1;
                int rx2 = bx2 > CAM_RPS_PREVIEW_W ? CAM_RPS_PREVIEW_W : bx2;
                int ry2 = by2 > CAM_RPS_PREVIEW_H ? CAM_RPS_PREVIEW_H : by2;
                next.box_x1 = static_cast<uint16_t>((uint32_t)rx1 * 1000U / CAM_RPS_PREVIEW_W);
                next.box_y1 = static_cast<uint16_t>((uint32_t)ry1 * 1000U / CAM_RPS_PREVIEW_H);
                next.box_x2 = static_cast<uint16_t>((uint32_t)rx2 * 1000U / CAM_RPS_PREVIEW_W);
                next.box_y2 = static_cast<uint16_t>((uint32_t)ry2 * 1000U / CAM_RPS_PREVIEW_H);
            }
        } else if (next.luma_avg >= 18U) {
            /* Pass 3: Ultra close-up direct MobileNetV2 fallback with strict no_hand gate. */
            used_fallback_crop = true;
            std::vector<int> crop_area = {10, 10, CAM_RPS_PREVIEW_W - 10, CAM_RPS_PREVIEW_H - 10};
            cls_res = s_vis.classifier->run_crop(img, crop_area);
            float no_hand_sc = 0.0f;
            for (const auto &r : cls_res) {
                if (r.cat_name && strcmp(r.cat_name, "no_hand") == 0) {
                    no_hand_sc = r.score;
                }
            }
            uint8_t conf_pct = 0U;
            app_rps_choice_t g = classify_rps_topk(
                cls_res, raw_max_det, &conf_pct, next.raw_label, sizeof(next.raw_label));
            const bool top_is_no_hand = !cls_res.empty() && cls_res[0].cat_name &&
                                        strcmp(cls_res[0].cat_name, "no_hand") == 0;
            /* Pass 3 (no HandDetect box at either scale): NEVER accept ROCK (no_gesture)
             * because skin/face/background can trigger no_gesture with det=0%. Only accept
             * explicit close-up PAPER or SCISSORS when MobileNetV2 is strongly confident. */
            if ((g == APP_RPS_SCISSORS || g == APP_RPS_PAPER) &&
                !top_is_no_hand && no_hand_sc < 0.20f && conf_pct >= 45U) {
                next.hand_detected = true;
                next.gesture = g;
                next.confidence_pct = conf_pct;
                next.box_x1 = 90U;
                next.box_y1 = 90U;
                next.box_x2 = 910U;
                next.box_y2 = 910U;
            }
        }

        if (!s_vis.first_frame_logged || next.hand_detected || (++s_vis.log_counter % 8U) == 0U) {
            s_vis.first_frame_logged = true;
            const char *c0 = (!cls_res.empty() && cls_res[0].cat_name) ? cls_res[0].cat_name : "-";
            int p0 = !cls_res.empty() ? (int)(cls_res[0].score * 100.0f) : 0;
            const char *c1 = (cls_res.size() > 1 && cls_res[1].cat_name) ? cls_res[1].cat_name : "-";
            int p1 = (cls_res.size() > 1) ? (int)(cls_res[1].score * 100.0f) : 0;
            const char *c2 = (cls_res.size() > 2 && cls_res[2].cat_name) ? cls_res[2].cat_name : "-";
            int p2 = (cls_res.size() > 2) ? (int)(cls_res[2].score * 100.0f) : 0;
            ESP_LOGI(TAG, "luma=%u det=%u%%(raw=%.2f%s) fb=%d hand=%d g=%d cls=[%s:%d%% %s:%d%% %s:%d%%] conf=%u%%",
                     (unsigned)next.luma_avg, (unsigned)next.det_score_pct, raw_max_det,
                     used_zoomout ? "Z" : "", used_fallback_crop ? 1 : 0,
                     next.hand_detected ? 1 : 0, (int)next.gesture,
                     c0, p0, c1, p1, c2, p2, (unsigned)next.confidence_pct);
        }
    }

    if (s_vis.mutex && xSemaphoreTake(s_vis.mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        next.frame_seq = s_vis.reading.frame_seq + 1U;
        s_vis.reading = next;
        if (ret == ESP_OK && s_vis.shared_preview) {
            memcpy(s_vis.shared_preview, s_vis.ppa_preview_buf,
                   CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * sizeof(uint16_t));
            s_vis.has_preview_frame = true;
        }
        xSemaphoreGive(s_vis.mutex);
    }
}

static void vision_worker_task(void *arg)
{
    (void)arg;
    ensure_pie_force_align();
    bool models_ready = false;

    while (!s_vis.stop_requested.load()) {
        if (!s_vis.active.load()) {
            if (s_vis.fd >= 0) {
                close_camera_device();
            }
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }

        if (!models_ready) {
            publish_status(APP_CAM_STATUS_INITIALIZING);
            models_ready = init_ppa_and_models();
            if (!models_ready) {
                publish_status(APP_CAM_STATUS_ERROR);
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }

        if (s_vis.fd < 0) {
            publish_status(APP_CAM_STATUS_INITIALIZING);
            if (!init_camera_once()) {
                publish_status(APP_CAM_STATUS_UNAVAILABLE, s_vis.last_err);
                vTaskDelay(pdMS_TO_TICKS(1200));
                continue;
            }
            publish_status(APP_CAM_STATUS_READY);
        }

        process_one_frame();
        vTaskDelay(pdMS_TO_TICKS(18));
    }

    close_camera_device();
    s_vis.task_exited.store(true);
    vTaskDelete(nullptr);
}

extern "C" void cam_vision_init(void)
{
    if (s_vis.task) {
        return;
    }
    s_vis.stop_requested.store(false);
    s_vis.task_exited.store(false);
    s_vis.active.store(false);
    s_vis.mutex = xSemaphoreCreateMutex();
    s_vis.shared_preview = static_cast<uint16_t *>(
        heap_caps_calloc(CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H, sizeof(uint16_t),
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    esp_register_shutdown_handler(shutdown_handler);
    xTaskCreatePinnedToCore(vision_worker_task, "cam_vision", 12288, nullptr, 2, &s_vis.task, 1);
}

extern "C" void cam_vision_shutdown(void)
{
    s_vis.active.store(false);
    s_vis.stop_requested.store(true);
    for (int i = 0; i < 40 && !s_vis.task_exited.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    s_vis.task = nullptr;
}

extern "C" void cam_vision_set_active(bool active)
{
    s_vis.active.store(active);
}

extern "C" bool cam_vision_poll(cam_vision_reading_t *out_reading,
                                uint16_t *preview_dst, size_t preview_pixels)
{
    bool copied_preview = false;
    if (!s_vis.mutex) {
        if (out_reading) {
            memset(out_reading, 0, sizeof(*out_reading));
        }
        return false;
    }
    if (xSemaphoreTake(s_vis.mutex, pdMS_TO_TICKS(2)) == pdTRUE) {
        if (out_reading) {
            *out_reading = s_vis.reading;
        }
        if (s_vis.has_preview_frame && preview_dst && s_vis.shared_preview &&
            preview_pixels >= CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H) {
            memcpy(preview_dst, s_vis.shared_preview,
                   CAM_RPS_PREVIEW_W * CAM_RPS_PREVIEW_H * sizeof(uint16_t));
            copied_preview = true;
        }
        xSemaphoreGive(s_vis.mutex);
    }
    return copied_preview;
}

#else

void cam_vision_init(void) {}
void cam_vision_shutdown(void) {}
void cam_vision_set_active(bool active) { (void)active; }
bool cam_vision_poll(cam_vision_reading_t *out_reading,
                     uint16_t *preview_dst, size_t preview_pixels)
{
    (void)out_reading;
    (void)preview_dst;
    (void)preview_pixels;
    return false;
}

#endif
