/* Audio demo tab: tone generator through the MAX98357A.
 * Playback runs in its own task so the LVGL task never blocks on I2S.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "audio_app.h"

#include <math.h>

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "audio_app";

#define SAMPLE_RATE 22050

typedef struct {
    uint16_t freq_hz;    /* 0 = play a little melody */
    uint16_t duration_ms;
} tone_cmd_t;

static QueueHandle_t s_cmd_queue;
static volatile uint8_t s_volume = 40; /* percent */

static void play_tone(uint16_t freq_hz, uint16_t duration_ms)
{
    enum { CHUNK = 512 };
    static int16_t samples[CHUNK];
    uint32_t total = (uint32_t)SAMPLE_RATE * duration_ms / 1000;
    float amp = 32767.0f * s_volume / 100.0f;
    static float phase;

    while (total > 0) {
        uint32_t n = total > CHUNK ? CHUNK : total;
        for (uint32_t i = 0; i < n; i++) {
            samples[i] = (int16_t)(amp * sinf(phase));
            phase += 2.0f * (float)M_PI * freq_hz / SAMPLE_RATE;
            if (phase > 2.0f * (float)M_PI) {
                phase -= 2.0f * (float)M_PI;
            }
        }
        /* fade edges of the last chunk to avoid clicks */
        if (n == total) {
            for (uint32_t i = 0; i < n && i < 128; i++) {
                samples[n - 1 - i] = samples[n - 1 - i] * i / 128;
            }
        }
        board_audio_write(samples, n);
        total -= n;
    }
}

static void audio_task(void *arg)
{
    (void)arg;
    for (;;) {
        tone_cmd_t cmd;
        if (xQueueReceive(s_cmd_queue, &cmd, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        board_audio_set_enabled(true);
        if (cmd.freq_hz == 0) {
            /* short melody: C5 E5 G5 C6 */
            static const uint16_t notes[] = {523, 659, 784, 1047};
            for (size_t i = 0; i < sizeof(notes) / sizeof(notes[0]); i++) {
                play_tone(notes[i], 180);
            }
        } else {
            play_tone(cmd.freq_hz, cmd.duration_ms);
        }
        board_audio_set_enabled(false);
    }
}

static void beep_btn_cb(lv_event_t *e)
{
    tone_cmd_t cmd = {.freq_hz = (uint16_t)(uintptr_t)lv_event_get_user_data(e), .duration_ms = 400};
    xQueueSend(s_cmd_queue, &cmd, 0);
    ui_set_status(cmd.freq_hz ? "playing %u Hz tone" : "playing melody", cmd.freq_hz);
}

static void volume_slider_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    s_volume = (uint8_t)lv_slider_get_value(slider);
}

void audio_app_create_tab(void)
{
    esp_err_t err = board_audio_init(SAMPLE_RATE);
    lv_obj_t *parent = ui_add_tab("Audio");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    if (err != ESP_OK) {
        lv_obj_t *l = lv_label_create(parent);
        lv_label_set_text_fmt(l, "I2S init failed: %s", esp_err_to_name(err));
        return;
    }

    s_cmd_queue = xQueueCreate(4, sizeof(tone_cmd_t));
    xTaskCreate(audio_task, "audio", 4096, NULL, 5, NULL);

    lv_obj_t *hint = lv_label_create(parent);
    lv_label_set_text(hint, "Tones through the MAX98357A speaker:");

    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);

    static const struct {
        const char *label;
        uint16_t freq;
    } buttons[] = {{"440 Hz", 440}, {"1 kHz", 1000}, {"Melody", 0}};
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
        lv_obj_t *btn = lv_button_create(row);
        lv_obj_t *l = lv_label_create(btn);
        lv_label_set_text(l, buttons[i].label);
        lv_obj_add_event_cb(btn, beep_btn_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)buttons[i].freq);
        lv_group_add_obj(ui_group(), btn);
    }

    lv_obj_t *vol_label = lv_label_create(parent);
    lv_label_set_text(vol_label, "Volume:");

    lv_obj_t *slider = lv_slider_create(parent);
    lv_obj_set_width(slider, LV_PCT(80));
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, s_volume, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, volume_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_group_add_obj(ui_group(), slider);

    ESP_LOGI(TAG, "audio tab ready");
}
