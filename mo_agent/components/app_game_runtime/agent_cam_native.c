// SPDX-License-Identifier: Apache-2.0
#include "private/agent_cam.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/jpeg_encode.h"
#include "esp_cache.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_sensor_types.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "hal/usb_serial_jtag_ll.h"
#include "linux/videodev2.h"

#define TAG "mo_cam"

/* ESP-Mosaico v1.2 Left-slot DVP Camera Module wiring (from esp-mosaico-bsp/mosaico_camera.c) */
#define CAM_SUBBOARD_I2C_PORT  I2C_NUM_1
#define CAM_SUBBOARD_I2C_SDA   GPIO_NUM_0
#define CAM_SUBBOARD_I2C_SCL   GPIO_NUM_1
#define CAM_SCCB_FREQ_HZ       100000U

#define CAM_D0_GPIO            GPIO_NUM_16
#define CAM_D1_GPIO            GPIO_NUM_15
#define CAM_D2_GPIO            GPIO_NUM_33 /* shared with disabled USJ D- pad */
#define CAM_D3_GPIO            GPIO_NUM_4
#define CAM_D4_GPIO            GPIO_NUM_14
#define CAM_D5_GPIO            GPIO_NUM_12
#define CAM_D6_GPIO            GPIO_NUM_18
#define CAM_D7_GPIO            GPIO_NUM_13
#define CAM_VSYNC_GPIO         GPIO_NUM_55
#define CAM_DE_GPIO            GPIO_NUM_19
#define CAM_PCLK_GPIO          GPIO_NUM_17
#define CAM_RESET_GPIO         GPIO_NUM_53
#define CAM_PWDN_GPIO          GPIO_NUM_48
#define CAM_FLASH_GPIO         GPIO_NUM_34

#define CAM_BUF_COUNT          3U
#define CAM_WARMUP_FRAMES      5U
#define CAM_MAX_DQBUF_ATTEMPTS 12U
#define CAM_JPEG_QUALITY       72
#define SC101IOT_PID           0xDA4AU

static i2c_master_bus_handle_t s_subboard_i2c = NULL;

static void set_err_msg(char *dst, size_t cap, const char *msg)
{
    if (!dst || cap == 0U) return;
    if (!msg) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(msg);
    if (n >= cap) n = cap - 1U;
    memcpy(dst, msg, n);
    dst[n] = '\0';
}

static void flash_force_off(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = BIT64(CAM_FLASH_GPIO),
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_set_level(CAM_FLASH_GPIO, 1);
    (void)gpio_config(&cfg);
    (void)gpio_sleep_sel_dis(CAM_FLASH_GPIO);
}

static bool probe_subboard_i2c_devices(bool log_each)
{
    if (!s_subboard_i2c) return false;
    static const uint16_t probe_addrs[] = {0x30, 0x3C, 0x21, 0x68, 0x50, 0x51, 0x52, 0x53};
    bool found_sensor = false;
    bool found_any = false;
    for (size_t i = 0; i < sizeof(probe_addrs) / sizeof(probe_addrs[0]); ++i) {
        if (i2c_master_probe(s_subboard_i2c, probe_addrs[i], 30) == ESP_OK) {
            found_any = true;
            if (probe_addrs[i] == 0x3C || probe_addrs[i] == 0x68 || probe_addrs[i] == 0x30) {
                found_sensor = true;
            }
            if (log_each) {
                ESP_LOGI(TAG, "Subboard I2C1 ACK at 0x%02X", (unsigned)probe_addrs[i]);
            }
        }
    }
    if (log_each && !found_any) {
        ESP_LOGW(TAG, "Subboard I2C1 probe: no devices ACKed (left slot empty or not seated)");
    }
    return found_sensor || found_any;
}

static bool ensure_subboard_i2c(void)
{
    if (s_subboard_i2c) return true;

    const i2c_master_bus_config_t cfg = {
        .i2c_port = CAM_SUBBOARD_I2C_PORT,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = CAM_SUBBOARD_I2C_SDA,
        .scl_io_num = CAM_SUBBOARD_I2C_SCL,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_subboard_i2c);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Subboard I2C1 init failed: %s", esp_err_to_name(err));
        s_subboard_i2c = NULL;
        return false;
    }
    ESP_LOGI(TAG, "Subboard I2C1 initialized (SDA=%d SCL=%d)", CAM_SUBBOARD_I2C_SDA, CAM_SUBBOARD_I2C_SCL);
    return true;
}

bool agent_cam_probe_i2c(void)
{
    if (!ensure_subboard_i2c()) return false;
    return probe_subboard_i2c_devices(true);
}

/* Match BSP patch esp-cam-sensor-sc101iot-pclk-delay.patch:
 * set SC101IOT register 0x3640 bits [1:0] = 0 (0 ns PCLK delay) for clean DVP sampling. */
static void apply_sc101iot_pclk_fix(int fd)
{
    esp_cam_sensor_id_t sid = {0};
    struct v4l2_ext_control id_ctrl = {
        .id = ESP_CAM_SENSOR_IOC_G_CHIP_ID,
        .size = sizeof(sid),
        .p_u8 = (uint8_t *)&sid,
    };
    struct v4l2_ext_controls ctrls = {
        .ctrl_class = V4L2_CTRL_CLASS_ESP_CAM_IOCTL,
        .count = 1,
        .controls = &id_ctrl,
    };
    if (ioctl(fd, VIDIOC_G_EXT_CTRLS, &ctrls) != 0) {
        return;
    }
    if (sid.pid != SC101IOT_PID) {
        return;
    }

    esp_cam_sensor_reg_val_t reg = { .regaddr = 0xF0, .value = 0x36 };
    struct v4l2_ext_control reg_ctrl = {
        .id = ESP_CAM_SENSOR_IOC_S_REG,
        .size = sizeof(reg),
        .p_u8 = (uint8_t *)&reg,
    };
    ctrls.controls = &reg_ctrl;
    if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &ctrls) != 0) return;

    reg.regaddr = 0x40;
    reg.value = 0;
    reg_ctrl.id = ESP_CAM_SENSOR_IOC_G_REG;
    if (ioctl(fd, VIDIOC_G_EXT_CTRLS, &ctrls) != 0) return;

    uint8_t next_val = (uint8_t)(reg.value & ~0x03U);
    if (next_val != reg.value) {
        reg.value = next_val;
        reg_ctrl.id = ESP_CAM_SENSOR_IOC_S_REG;
        if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &ctrls) == 0) {
            ESP_LOGI(TAG, "SC101IOT PCLK delay set to 0 ns (reg 0x3640=0x%02X)", (unsigned)next_val);
        }
    }
}

static bool encode_uyvy_to_jpeg(const void *uyvy, size_t uyvy_len, uint32_t w, uint32_t h,
                                uint8_t **out_jpeg, size_t *out_len)
{
    jpeg_encoder_handle_t enc = NULL;
    const jpeg_encode_engine_cfg_t eng_cfg = { .timeout_ms = 1500 };
    esp_err_t err = jpeg_new_encoder_engine(&eng_cfg, &enc);
    if (err != ESP_OK || !enc) {
        ESP_LOGE(TAG, "jpeg_new_encoder_engine failed: %s", esp_err_to_name(err));
        return false;
    }

    const jpeg_encode_memory_alloc_cfg_t mem_cfg = {
        .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER,
    };
    size_t enc_cap = 0;
    size_t alloc_req = (uyvy_len > 262144U) ? 262144U : uyvy_len;
    uint8_t *enc_buf = jpeg_alloc_encoder_mem(alloc_req, &mem_cfg, &enc_cap);
    if (!enc_buf) {
        jpeg_del_encoder_engine(enc);
        ESP_LOGE(TAG, "jpeg_alloc_encoder_mem failed");
        return false;
    }

    const jpeg_encode_cfg_t cfg = {
        .width = w,
        .height = h,
        .src_type = JPEG_ENCODE_IN_FORMAT_YUV422,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV422,
        .image_quality = CAM_JPEG_QUALITY,
    };
    uint32_t jpg_size = 0;
    err = jpeg_encoder_process(enc, &cfg, uyvy, uyvy_len, enc_buf, enc_cap, &jpg_size);
    jpeg_del_encoder_engine(enc);

    if (err != ESP_OK || jpg_size < 128U) {
        ESP_LOGE(TAG, "jpeg_encoder_process failed: %s (size=%lu)",
                 esp_err_to_name(err), (unsigned long)jpg_size);
        free(enc_buf);
        return false;
    }

    /* Copy exact JPEG bytes into PSRAM so the larger DMA output buffer is freed immediately */
    uint8_t *copy = heap_caps_malloc(jpg_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!copy) copy = malloc(jpg_size);
    if (!copy) {
        free(enc_buf);
        return false;
    }
    memcpy(copy, enc_buf, jpg_size);
    free(enc_buf);

    *out_jpeg = copy;
    *out_len = (size_t)jpg_size;
    return true;
}

static inline int clamp_u8(int v)
{
    return (v < 0) ? 0 : ((v > 255) ? 255 : v);
}

/* Extract an upright square RGB565 thumbnail directly from the UYVY DVP frame. */
static bool extract_uyvy_thumb_rgb565(const void *uyvy, size_t uyvy_len,
                                      uint32_t w, uint32_t h, uint32_t bpl,
                                      uint16_t *dst_rgb565)
{
    if (!uyvy || !dst_rgb565 || w < 16U || h < 16U) return false;
    if (bpl < w * 2U) bpl = w * 2U;
    if ((size_t)bpl * (size_t)h > uyvy_len) return false;

    /* Invalidate cache so CPU reads fresh DMA-written camera pixels */
    (void)esp_cache_msync((void *)uyvy, uyvy_len,
                          ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                              ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                              ESP_CACHE_MSYNC_FLAG_UNALIGNED);

    const uint8_t *src = (const uint8_t *)uyvy;
    uint32_t crop = (w < h) ? w : h;
    uint32_t ox = (w - crop) / 2U;
    uint32_t oy = (h - crop) / 2U;

    for (uint32_t dy = 0; dy < AGENT_CAM_THUMB_H; ++dy) {
        /* Matches ESP-Mosaico CameraBoard orientation (PPA_SRM_ROTATION_ANGLE_270 + mirror_y) */
        uint32_t sx = ox + (crop - 1U) - (dy * crop) / AGENT_CAM_THUMB_H;
        for (uint32_t dx = 0; dx < AGENT_CAM_THUMB_W; ++dx) {
            uint32_t sy = oy + (crop - 1U) - (dx * crop) / AGENT_CAM_THUMB_W;
            size_t off = (size_t)sy * (size_t)bpl + (size_t)(sx & ~1U) * 2U;
            int u = (int)src[off + 0] - 128;
            int v = (int)src[off + 2] - 128;
            int y = (int)src[off + ((sx & 1U) ? 3U : 1U)] - 16;
            if (y < 0) y = 0;

            int r = clamp_u8((298 * y + 409 * v + 128) >> 8);
            int g = clamp_u8((298 * y - 100 * u - 208 * v + 128) >> 8);
            int b = clamp_u8((298 * y + 516 * u + 128) >> 8);

            dst_rgb565[dy * AGENT_CAM_THUMB_W + dx] =
                (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }
    return true;
}

bool agent_cam_capture_jpeg(uint8_t **out_jpeg, size_t *out_len,
                            uint16_t *out_thumb_rgb565, bool *out_has_thumb,
                            char *out_err, size_t out_err_cap, bool is_en)
{
    if (!out_jpeg || !out_len) return false;
    *out_jpeg = NULL;
    *out_len = 0;
    if (out_has_thumb) *out_has_thumb = false;
    set_err_msg(out_err, out_err_cap, "");

    if (!ensure_subboard_i2c()) {
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Camera I2C bus init failed."
                          : "카메라 I2C 버스 초기화에 실패했습니다.");
        return false;
    }

    /* Ensure flash LED stays OFF and release shared USJ pad for camera D2 (GPIO33) */
    flash_force_off();
    bool usj_pad_was = usb_serial_jtag_ll_phy_is_pad_enabled();
    bool usj_clk_was = usb_serial_jtag_ll_module_is_enabled();
    uint32_t usj_intr_was = usj_clk_was ? usb_serial_jtag_ll_get_intr_ena_status() : 0U;
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
    usb_serial_jtag_ll_phy_enable_pad(false);
    usb_serial_jtag_ll_enable_bus_clock(false);

    /* Brief settle time for camera module onboard oscillator */
    vTaskDelay(pdMS_TO_TICKS(30));

    esp_cam_ctlr_dvp_pin_config_t pins = {
        .data_width = CAM_CTLR_DATA_WIDTH_8,
        .data_io = {
            CAM_D0_GPIO, CAM_D1_GPIO, CAM_D2_GPIO, CAM_D3_GPIO,
            CAM_D4_GPIO, CAM_D5_GPIO, CAM_D6_GPIO, CAM_D7_GPIO,
        },
        .vsync_io = CAM_VSYNC_GPIO,
        .de_io = CAM_DE_GPIO,
        .pclk_io = CAM_PCLK_GPIO,
        .xclk_io = GPIO_NUM_NC,
    };
    esp_video_init_dvp_config_t dvp_cfg = {
        .sccb_config = {
            .init_sccb = false,
            .i2c_handle = s_subboard_i2c,
            .freq = CAM_SCCB_FREQ_HZ,
        },
        .reset_pin = CAM_RESET_GPIO,
        .pwdn_pin = CAM_PWDN_GPIO,
        .dvp_pin = pins,
        .xclk_freq = 0,
    };
    const esp_video_init_config_t video_cfg = { .dvp = &dvp_cfg };

    bool video_inited = false;
    bool streaming = false;
    int fd = -1;
    void *mapped[CAM_BUF_COUNT] = {NULL};
    size_t mapped_len[CAM_BUF_COUNT] = {0};
    uint32_t req_count = 0;
    bool ok = false;

    /* Retry video init + open once in case sensor needed extra wake time after previous reset */
    for (int init_try = 0; init_try < 2; ++init_try) {
        esp_err_t err = esp_video_init_with_flags(&video_cfg, ESP_VIDEO_INIT_FLAGS_DVP);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_video_init_with_flags failed (try %d/2): %s",
                     init_try + 1, esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }
        video_inited = true;
        flash_force_off();

        fd = open(ESP_VIDEO_DVP_DEVICE_NAME, O_RDWR);
        if (fd >= 0) {
            break;
        }
        ESP_LOGW(TAG, "open(%s) failed (try %d/2): errno=%d",
                 ESP_VIDEO_DVP_DEVICE_NAME, init_try + 1, errno);
        (void)esp_video_deinit_with_flags(ESP_VIDEO_INIT_FLAGS_DVP);
        video_inited = false;
        vTaskDelay(pdMS_TO_TICKS(40));
    }

    if (fd < 0) {
        (void)probe_subboard_i2c_devices(true);
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Camera not detected on left slot. Please check the camera module."
                          : "카메라 모듈이 감지되지 않았습니다. 왼쪽 슬롯에 카메라 모듈을 장착해 주세요.");
        goto cleanup;
    }

    struct v4l2_format fmt = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    if (ioctl(fd, VIDIOC_G_FMT, &fmt) != 0) {
        ESP_LOGW(TAG, "VIDIOC_G_FMT failed: errno=%d", errno);
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Failed to read camera format."
                          : "카메라 포맷 조회에 실패했습니다.");
        goto cleanup;
    }
    ESP_LOGI(TAG, "Camera G_FMT default: %lux%lu fourcc=0x%08" PRIx32 " bpl=%lu size=%lu",
             (unsigned long)fmt.fmt.pix.width, (unsigned long)fmt.fmt.pix.height,
             fmt.fmt.pix.pixelformat, (unsigned long)fmt.fmt.pix.bytesperline,
             (unsigned long)fmt.fmt.pix.sizeimage);
    /* Prefer UYVY for HW JPEG encoder (OV3640 / SC101IOT default profile) */
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_UYVY;
    if (ioctl(fd, VIDIOC_S_FMT, &fmt) != 0) {
        ESP_LOGW(TAG, "VIDIOC_S_FMT(UYVY) failed (errno=%d), retrying current default format", errno);
        if (ioctl(fd, VIDIOC_G_FMT, &fmt) != 0) {
            set_err_msg(out_err, out_err_cap,
                        is_en ? "Failed to configure camera format."
                              : "카메라 포맷 설정에 실패했습니다.");
            goto cleanup;
        }
    }
    apply_sc101iot_pclk_fix(fd);
    ESP_LOGI(TAG, "Camera active fmt: %lux%lu fourcc=0x%08" PRIx32 " bpl=%lu size=%lu",
             (unsigned long)fmt.fmt.pix.width, (unsigned long)fmt.fmt.pix.height,
             fmt.fmt.pix.pixelformat, (unsigned long)fmt.fmt.pix.bytesperline,
             (unsigned long)fmt.fmt.pix.sizeimage);
    flash_force_off();

    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    (void)ioctl(fd, VIDIOC_S_DQBUF_TIMEOUT, &tv);

    struct v4l2_requestbuffers req = {
        .count = CAM_BUF_COUNT,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_MMAP,
    };
    if (ioctl(fd, VIDIOC_REQBUFS, &req) != 0 || req.count == 0 || req.count > CAM_BUF_COUNT) {
        ESP_LOGW(TAG, "VIDIOC_REQBUFS failed: errno=%d count=%lu", errno, (unsigned long)req.count);
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Camera frame buffer allocation failed."
                          : "카메라 프레임 버퍼 할당에 실패했습니다.");
        goto cleanup;
    }
    req_count = req.count;

    for (uint32_t i = 0; i < req_count; ++i) {
        struct v4l2_buffer b = {
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
            .memory = V4L2_MEMORY_MMAP,
            .index = i,
        };
        if (ioctl(fd, VIDIOC_QUERYBUF, &b) != 0) goto cleanup;
        mapped[i] = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (mapped[i] == MAP_FAILED) {
            mapped[i] = NULL;
            goto cleanup;
        }
        mapped_len[i] = b.length;
        if (ioctl(fd, VIDIOC_QBUF, &b) != 0) goto cleanup;
    }

    int stream_type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_STREAMON, &stream_type) != 0) {
        ESP_LOGW(TAG, "VIDIOC_STREAMON failed: errno=%d", errno);
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Failed to start camera stream."
                          : "카메라 스트림 시작에 실패했습니다.");
        goto cleanup;
    }
    streaming = true;

    /* Discard initial frames so AEC/AWB stabilizes; skip error/empty frames safely */
    uint32_t good_frames = 0;
    uint32_t timeout_retries = 0;
    for (uint32_t attempt = 0; attempt < CAM_MAX_DQBUF_ATTEMPTS && !ok; ++attempt) {
        struct v4l2_buffer b = {
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
            .memory = V4L2_MEMORY_MMAP,
        };
        if (ioctl(fd, VIDIOC_DQBUF, &b) != 0) {
            int e = errno;
            ESP_LOGW(TAG, "VIDIOC_DQBUF failed on attempt %lu (errno=%d)", (unsigned long)attempt, e);
            if ((e == EPERM || e == ETIMEDOUT || e == EAGAIN) && timeout_retries < 2U) {
                ++timeout_retries;
                continue;
            }
            set_err_msg(out_err, out_err_cap,
                        is_en ? "Camera frame timed out. Re-seat the left camera module."
                              : "카메라 프레임 수신 시간이 초과되었습니다. 왼쪽 카메라 모듈 연결을 확인해 주세요.");
            goto cleanup;
        }
        if (b.index >= req_count || !mapped[b.index]) {
            ESP_LOGE(TAG, "Invalid dequeued buffer index=%lu (req_count=%lu)",
                     (unsigned long)b.index, (unsigned long)req_count);
            goto cleanup;
        }

        bool frame_bad = ((b.flags & V4L2_BUF_FLAG_ERROR) != 0U) || (b.bytesused == 0U);
        if (!frame_bad) {
            ++good_frames;
        } else {
            ESP_LOGW(TAG, "Skipping bad DVP frame (flags=0x%08" PRIx32 " bytes=%lu)",
                     b.flags, (unsigned long)b.bytesused);
        }

        if (!frame_bad && good_frames > CAM_WARMUP_FRAMES) {
            const void *frame_ptr = mapped[b.index];
            size_t frame_bytes = b.bytesused;
            if (frame_bytes > mapped_len[b.index]) {
                frame_bytes = mapped_len[b.index];
            }
            if (fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_JPEG && frame_bytes > 128U) {
                uint8_t *copy = heap_caps_malloc(frame_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (!copy) copy = malloc(frame_bytes);
                if (copy) {
                    memcpy(copy, frame_ptr, frame_bytes);
                    *out_jpeg = copy;
                    *out_len = frame_bytes;
                    ok = true;
                }
            } else if (fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_UYVY && frame_bytes > 0U) {
                if (out_thumb_rgb565) {
                    bool thumb_ok = extract_uyvy_thumb_rgb565(
                        frame_ptr, frame_bytes,
                        fmt.fmt.pix.width, fmt.fmt.pix.height, fmt.fmt.pix.bytesperline,
                        out_thumb_rgb565);
                    if (out_has_thumb) *out_has_thumb = thumb_ok;
                }
                ok = encode_uyvy_to_jpeg(frame_ptr, frame_bytes,
                                         fmt.fmt.pix.width, fmt.fmt.pix.height,
                                         out_jpeg, out_len);
                if (!ok) {
                    set_err_msg(out_err, out_err_cap,
                                is_en ? "Camera JPEG encoding failed."
                                      : "카메라 JPEG 인코딩에 실패했습니다.");
                }
            } else {
                ESP_LOGW(TAG, "Unsupported pixel format: 0x%08" PRIx32, fmt.fmt.pix.pixelformat);
            }
        }
        (void)ioctl(fd, VIDIOC_QBUF, &b);
    }

    if (ok) {
        ESP_LOGI(TAG, "Captured JPEG snapshot: %lux%lu -> %u bytes",
                 (unsigned long)fmt.fmt.pix.width, (unsigned long)fmt.fmt.pix.height,
                 (unsigned)*out_len);
    } else if (out_err && !out_err[0]) {
        set_err_msg(out_err, out_err_cap,
                    is_en ? "Camera capture failed."
                          : "카메라 촬영에 실패했습니다.");
    }

cleanup:
    if (streaming && fd >= 0) {
        int st = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        (void)ioctl(fd, VIDIOC_STREAMOFF, &st);
    }
    for (uint32_t i = 0; i < req_count; ++i) {
        if (mapped[i]) {
            munmap(mapped[i], mapped_len[i]);
        }
    }
    if (fd >= 0) {
        if (req_count > 0U) {
            struct v4l2_requestbuffers rel = {
                .count = 0,
                .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
                .memory = V4L2_MEMORY_MMAP,
            };
            (void)ioctl(fd, VIDIOC_REQBUFS, &rel);
        }
        close(fd);
    }
    if (video_inited) {
        (void)esp_video_deinit_with_flags(ESP_VIDEO_INIT_FLAGS_DVP);
    }
    if (usj_clk_was) usb_serial_jtag_ll_enable_bus_clock(true);
    usb_serial_jtag_ll_phy_enable_pad(usj_pad_was);
    if (usj_clk_was && usj_intr_was) usb_serial_jtag_ll_ena_intr_mask(usj_intr_was);

    return ok;
}

void agent_cam_free_jpeg(uint8_t *jpeg)
{
    if (jpeg) free(jpeg);
}
