/* Sensors demo tab: BMI270 accel/gyro (with a bubble level) + BME690
 * temperature/humidity/pressure/gas. A dedicated task does the I2C reads
 * (the BME690 forced-mode measurement blocks ~250 ms); an lv_timer only
 * renders the latest values.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensors_app.h"

#include <math.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "sensors_app";

typedef struct {
    float accel[3];
    float gyro[3];
    float temp_c, hum_pct, press_hpa, gas_kohm;
    bool imu_valid;
    bool env_valid;
} sensor_state_t;

static sensor_state_t s_state;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static lv_obj_t *s_imu_label;
static lv_obj_t *s_env_label;
static lv_obj_t *s_bubble;
static lv_obj_t *s_level_area;

static void sensor_task(void *arg)
{
    (void)arg;
    uint32_t iter = 0;
    for (;;) {
        float a[3], g[3];
        bool imu_ok = board_imu_read(a, g) == ESP_OK;

        float t = 0, h = 0, p = 0, gas = 0;
        bool env_ok = false;
        if (iter % 30 == 0) { /* env every ~3 s, blocks ~250 ms */
            env_ok = board_env_read(&t, &h, &p, &gas) == ESP_OK;
        }

        portENTER_CRITICAL(&s_lock);
        if (imu_ok) {
            memcpy(s_state.accel, a, sizeof(a));
            memcpy(s_state.gyro, g, sizeof(g));
            s_state.imu_valid = true;
        }
        if (env_ok) {
            s_state.temp_c = t;
            s_state.hum_pct = h;
            s_state.press_hpa = p;
            s_state.gas_kohm = gas;
            s_state.env_valid = true;
        }
        portEXIT_CRITICAL(&s_lock);

        iter++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void render_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    portENTER_CRITICAL(&s_lock);
    sensor_state_t st = s_state;
    portEXIT_CRITICAL(&s_lock);

    if (st.imu_valid) {
        lv_label_set_text_fmt(s_imu_label,
                              "accel  x %+.2f  y %+.2f  z %+.2f g\n"
                              "gyro   x %+.1f  y %+.1f  z %+.1f dps",
                              st.accel[0], st.accel[1], st.accel[2],
                              st.gyro[0], st.gyro[1], st.gyro[2]);

        /* bubble level: tilt moves the bubble, like the air bubble in a vial */
        lv_coord_t area = lv_obj_get_width(s_level_area);
        if (area > 40) {
            float range = (area - 40) / 2.0f;
            float bx = -st.accel[0];
            float by = st.accel[1];
            if (bx > 1.0f) bx = 1.0f;
            if (bx < -1.0f) bx = -1.0f;
            if (by > 1.0f) by = 1.0f;
            if (by < -1.0f) by = -1.0f;
            lv_obj_set_pos(s_bubble, (lv_coord_t)(area / 2 - 20 + bx * range),
                           (lv_coord_t)(area / 2 - 20 + by * range));
        }
    }
    if (st.env_valid) {
        lv_label_set_text_fmt(s_env_label,
                              "temperature  %.1f C\nhumidity     %.1f %%\n"
                              "pressure     %.1f hPa\ngas          %.1f kOhm",
                              st.temp_c, st.hum_pct, st.press_hpa, st.gas_kohm);
    }
}

void sensors_app_create_tab(void)
{
    esp_err_t err = board_sensors_init();

    lv_obj_t *parent = ui_add_tab("Sensors");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_set_size(col, LV_PCT(55), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *l = lv_label_create(col);
    lv_label_set_text(l, "BMI270 IMU:");
    s_imu_label = lv_label_create(col);
    lv_label_set_text(s_imu_label, err == ESP_OK ? "waiting for data..." : "init failed");

    l = lv_label_create(col);
    lv_label_set_text(l, "\nBME690 environmental:");
    s_env_label = lv_label_create(col);
    lv_label_set_text(s_env_label, err == ESP_OK ? "waiting for data..." : "init failed");

    /* bubble level */
    s_level_area = lv_obj_create(parent);
    lv_obj_set_size(s_level_area, 260, 260);
    lv_obj_set_style_radius(s_level_area, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_level_area, 2, 0);
    lv_obj_remove_flag(s_level_area, LV_OBJ_FLAG_SCROLLABLE);

    s_bubble = lv_obj_create(s_level_area);
    lv_obj_set_size(s_bubble, 40, 40);
    lv_obj_set_style_radius(s_bubble, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_bubble, lv_palette_main(LV_PALETTE_GREEN), 0);

    if (err == ESP_OK) {
        xTaskCreate(sensor_task, "sensors", 4096, NULL, 4, NULL);
        lv_timer_create(render_timer_cb, 100, NULL);
    } else {
        ESP_LOGW(TAG, "sensors unavailable");
    }
}
