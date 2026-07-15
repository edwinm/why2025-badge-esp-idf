/* Camera demo tab: IMX219 → MIPI-CSI → ISP (RAW10→RGB565) → PPA crop/scale →
 * LVGL canvas viewfinder, with a JPEG snapshot (hardware encoder) to SD.
 *
 * The capture pipeline is esp_video's V4L2 interface; the sensor driver is
 * components/cam_imx219. The camera SCCB shares the board I2C bus.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "camera_app.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "board.h"
#include "driver/jpeg_encode.h"
#include "esp_check.h"
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "linux/videodev2.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "camera_app";

#define VIEW_SIZE    640 /* viewfinder square, px */
#define BUFFER_COUNT 2

static lv_obj_t *s_status_label;
static lv_obj_t *s_canvas;
static lv_obj_t *s_snap_btn;
static uint16_t *s_canvas_buf;

static int s_fd = -1;
static uint8_t *s_v4l2_buf[BUFFER_COUNT];
static uint32_t s_frame_w, s_frame_h;
static ppa_client_handle_t s_ppa;
static volatile bool s_snap_request;
static volatile bool s_running;

static void set_cam_status(const char *text)
{
    lv_label_set_text(s_status_label, text);
}

/* runs in the viewfinder task with a freshly dequeued frame */
static void snapshot_save(const uint8_t *frame, uint32_t size)
{
    jpeg_encoder_handle_t enc = NULL;
    jpeg_encode_engine_cfg_t eng_cfg = {
        .timeout_ms = 5000,
    };
    if (jpeg_new_encoder_engine(&eng_cfg, &enc) != ESP_OK) {
        ESP_LOGE(TAG, "jpeg engine alloc failed");
        return;
    }

    uint32_t out_cap = s_frame_w * s_frame_h; /* generous for q80 */
    size_t out_alloc = 0;
    jpeg_encode_memory_alloc_cfg_t mem_cfg = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
    uint8_t *out = jpeg_alloc_encoder_mem(out_cap, &mem_cfg, &out_alloc);
    if (!out) {
        jpeg_del_encoder_engine(enc);
        ESP_LOGE(TAG, "jpeg out buffer alloc failed");
        return;
    }

    jpeg_encode_cfg_t enc_cfg = {
        .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV420,
        .image_quality = 80,
        .width = s_frame_w,
        .height = s_frame_h,
    };
    uint32_t out_size = 0;
    esp_err_t err = jpeg_encoder_process(enc, &enc_cfg, frame, size, out, out_alloc, &out_size);
    jpeg_del_encoder_engine(enc);

    char path[48] = {0};
    if (err == ESP_OK) {
        mkdir("/sd/DCIM", 0775);
        for (int i = 1; i < 10000; i++) {
            snprintf(path, sizeof(path), "/sd/DCIM/IMG_%04d.JPG", i);
            struct stat st;
            if (stat(path, &st) != 0) {
                break;
            }
        }
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(out, 1, out_size, f);
            fclose(f);
            ESP_LOGI(TAG, "snapshot %s (%lu bytes)", path, (unsigned long)out_size);
        } else {
            err = ESP_FAIL;
        }
    }
    free(out);

    lvgl_port_lock(0);
    if (err == ESP_OK) {
        ui_set_status("saved %s", path);
    } else {
        ui_set_status("snapshot failed (SD card mounted?)");
    }
    lvgl_port_unlock();
}

static void viewfinder_task(void *arg)
{
    (void)arg;
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    /* center-square crop of the sensor frame, scaled to the canvas */
    uint32_t crop = s_frame_h < s_frame_w ? s_frame_h : s_frame_w;
    uint32_t crop_x = (s_frame_w - crop) / 2;
    uint32_t crop_y = (s_frame_h - crop) / 2;
    float scale = (float)VIEW_SIZE / crop;

    while (s_running) {
        struct v4l2_buffer buf = {
            .type = type,
            .memory = V4L2_MEMORY_MMAP,
        };
        if (ioctl(s_fd, VIDIOC_DQBUF, &buf) != 0) {
            ESP_LOGE(TAG, "DQBUF failed");
            break;
        }

        if (buf.flags & V4L2_BUF_FLAG_DONE) {
            ppa_srm_oper_config_t srm = {
                .in = {
                    .buffer = s_v4l2_buf[buf.index],
                    .pic_w = s_frame_w,
                    .pic_h = s_frame_h,
                    .block_w = crop,
                    .block_h = crop,
                    .block_offset_x = crop_x,
                    .block_offset_y = crop_y,
                    .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
                },
                .out = {
                    .buffer = s_canvas_buf,
                    .buffer_size = VIEW_SIZE * VIEW_SIZE * 2,
                    .pic_w = VIEW_SIZE,
                    .pic_h = VIEW_SIZE,
                    .block_offset_x = 0,
                    .block_offset_y = 0,
                    .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
                },
                .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
                .scale_x = scale,
                .scale_y = scale,
                .mode = PPA_TRANS_MODE_BLOCKING,
            };
            if (ppa_do_scale_rotate_mirror(s_ppa, &srm) == ESP_OK) {
                if (lvgl_port_lock(50)) {
                    lv_obj_invalidate(s_canvas);
                    lvgl_port_unlock();
                }
            }

            if (s_snap_request) {
                s_snap_request = false;
                snapshot_save(s_v4l2_buf[buf.index], buf.bytesused);
            }
        }

        if (ioctl(s_fd, VIDIOC_QBUF, &buf) != 0) {
            ESP_LOGE(TAG, "QBUF failed");
            break;
        }
    }
    vTaskDelete(NULL);
}

static esp_err_t camera_pipeline_start(void)
{
    const esp_video_init_csi_config_t csi_config = {
        .sccb_config = {
            .init_sccb = false,
            .i2c_handle = board_i2c_bus(),
            .freq = BOARD_I2C_FREQ_HZ,
        },
        .reset_pin = BOARD_CAM_GPIO_RESET,
        .pwdn_pin = -1,
    };
    const esp_video_init_config_t cam_config = {
        .csi = &csi_config,
    };
    ESP_RETURN_ON_ERROR(esp_video_init(&cam_config), TAG, "esp_video_init (sensor detected?)");

    s_fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
    ESP_RETURN_ON_FALSE(s_fd >= 0, ESP_FAIL, TAG, "open video device");

    /* keep the sensor's native size, let the ISP output RGB565 */
    struct v4l2_format fmt = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
    };
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_G_FMT, &fmt) == 0, ESP_FAIL, TAG, "G_FMT");
    s_frame_w = fmt.fmt.pix.width;
    s_frame_h = fmt.fmt.pix.height;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_S_FMT, &fmt) == 0, ESP_FAIL, TAG, "S_FMT");
    ESP_LOGI(TAG, "capture %lux%lu RGB565", (unsigned long)s_frame_w, (unsigned long)s_frame_h);

    struct v4l2_requestbuffers req = {
        .count = BUFFER_COUNT,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_MMAP,
    };
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_REQBUFS, &req) == 0, ESP_FAIL, TAG, "REQBUFS");

    for (int i = 0; i < BUFFER_COUNT; i++) {
        struct v4l2_buffer buf = {
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
            .memory = V4L2_MEMORY_MMAP,
            .index = i,
        };
        ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_QUERYBUF, &buf) == 0, ESP_FAIL, TAG, "QUERYBUF");
        s_v4l2_buf[i] = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, s_fd, buf.m.offset);
        ESP_RETURN_ON_FALSE(s_v4l2_buf[i], ESP_FAIL, TAG, "mmap");
        ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_QBUF, &buf) == 0, ESP_FAIL, TAG, "QBUF");
    }

    ppa_client_config_t ppa_cfg = {
        .oper_type = PPA_OPERATION_SRM,
    };
    ESP_RETURN_ON_ERROR(ppa_register_client(&ppa_cfg, &s_ppa), TAG, "ppa");

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_STREAMON, &type) == 0, ESP_FAIL, TAG, "STREAMON");

    s_running = true;
    ESP_RETURN_ON_FALSE(xTaskCreate(viewfinder_task, "viewfinder", 6144, NULL, 4, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}

static void snap_btn_cb(lv_event_t *e)
{
    (void)e;
    s_snap_request = true;
    ui_set_status("taking snapshot...");
}

void camera_app_create_tab(void)
{
    lv_obj_t *parent = ui_add_tab("Camera");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(parent, 4, 0);

    s_status_label = lv_label_create(parent);
    lv_label_set_text(s_status_label, "Starting camera...");

    s_snap_btn = lv_button_create(parent);
    lv_obj_t *l = lv_label_create(s_snap_btn);
    lv_label_set_text(l, LV_SYMBOL_IMAGE " Snapshot to SD");
    lv_obj_add_event_cb(s_snap_btn, snap_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), s_snap_btn);
    lv_obj_add_state(s_snap_btn, LV_STATE_DISABLED);

    s_canvas = lv_canvas_create(parent);
}

void camera_app_start(void)
{
    esp_err_t err = camera_pipeline_start();

    lvgl_port_lock(0);
    if (err == ESP_OK) {
        s_canvas_buf = heap_caps_aligned_calloc(128, 1, VIEW_SIZE * VIEW_SIZE * 2,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_CACHE_ALIGNED);
        if (s_canvas_buf) {
            lv_canvas_set_buffer(s_canvas, s_canvas_buf, VIEW_SIZE, VIEW_SIZE, LV_COLOR_FORMAT_RGB565);
            lv_obj_remove_state(s_snap_btn, LV_STATE_DISABLED);
            set_cam_status("IMX219 live (square crop)");
        } else {
            set_cam_status("canvas alloc failed");
        }
    } else {
        set_cam_status("Camera unavailable — is an IMX219 (RPi Camera v2)\n"
                       "module connected? See monitor log for details.");
        ESP_LOGW(TAG, "camera pipeline failed: %s", esp_err_to_name(err));
    }
    lvgl_port_unlock();
}
