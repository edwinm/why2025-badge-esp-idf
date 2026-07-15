/* WHY2025 badge full-hardware demo — entry point.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "audio_app.h"
#include "ble_app.h"
#include "board.h"
#include "camera_app.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "keyboard_input.h"
#include "ledvib_app.h"
#include "nvs_flash.h"
#include "sd_app.h"
#include "sensors_app.h"
#include "ui.h"
#include "wifi_app.h"

static const char *TAG = "app_main";

static void i2c_scan_log(void)
{
    static const struct {
        uint8_t addr;
        const char *name;
    } devices[] = {
        {BOARD_I2C_ADDR_IMX219, "IMX219 camera"},
        {BOARD_I2C_ADDR_TCA8418, "TCA8418 keyboard"},
        {BOARD_I2C_ADDR_BMI270, "BMI270 IMU"},
        {BOARD_I2C_ADDR_BME690, "BME690 env sensor"},
    };
    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
        ESP_LOGI(TAG, "I2C 0x%02x (%s): %s", devices[i].addr, devices[i].name,
                 board_i2c_probe(devices[i].addr) ? "found" : "MISSING");
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    /* Hard-reset the C6 first: deterministic esp-hosted handshake, and it
     * shares its reset line with the TCA8418 (keyboard init comes later). */
    board_c6_reset();

    ESP_ERROR_CHECK(board_i2c_init());
    i2c_scan_log();

    /* Display + LVGL */
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;
    ESP_ERROR_CHECK(board_display_init(&io, &panel));


    const lvgl_port_cfg_t lvgl_cfg = {
        .task_priority = 4,
        .task_stack = 8192,
        .task_affinity = -1,
        .task_max_sleep_ms = 500,
        .timer_period_ms = 5,
    };
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    /* The panel's scan orientation is 90 deg off from the badge's "up" and it
     * ignores MADCTL in video mode (see board_display.c), so the image is
     * rotated by the PPA hardware accelerator (CONFIG_LVGL_PORT_ENABLE_PPA ->
     * sw_rotate uses PPA, not the CPU). Rotation rules out
     * direct_mode/avoid_tearing, which bind LVGL to the panel's own
     * framebuffers and cannot be rotated, so we use partial draw buffers in
     * PSRAM instead. */
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_H_RES * BOARD_LCD_V_RES / 4,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
            .sw_rotate = true, /* PPA-accelerated when LVGL_PORT_ENABLE_PPA */
        },
    };
    const lvgl_port_display_dsi_cfg_t dsi_cfg = {
        .flags = {
            .avoid_tearing = false,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp_dsi(&disp_cfg, &dsi_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "LVGL display setup failed");
        return;
    }
    lvgl_port_lock(0);
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_90);
    lvgl_port_unlock();

    lvgl_port_lock(0);
    lv_indev_t *keypad = keyboard_input_init();
    if (!keypad) {
        ESP_LOGW(TAG, "keyboard unavailable, UI will be display-only");
    }
    ui_init(keypad);
    wifi_app_create_tab();
    ble_app_create_tab();
    camera_app_create_tab();
    sd_app_create_tab();
    audio_app_create_tab();
    sensors_app_create_tab();
    ledvib_app_create_tab();
    ui_set_status("ready");
    lvgl_port_unlock();

    /* After the UI is on screen: the esp-hosted handshake can take a moment */
    wifi_app_start();
    ble_app_start(); /* needs the esp-hosted transport from wifi_app_start */
    camera_app_start();

    ESP_LOGI(TAG, "demo up");
}
