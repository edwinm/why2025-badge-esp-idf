/* LEDs + vibration demo tab. LED animations run on an lv_timer (cheap
 * enough at 20 Hz for 10 LEDs).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ledvib_app.h"

#include "board.h"
#include "esp_log.h"
#include "lvgl.h"
#include "ui.h"

typedef enum {
    LED_MODE_OFF,
    LED_MODE_RAINBOW,
    LED_MODE_CHASE,
} led_mode_t;

static led_mode_t s_mode = LED_MODE_OFF;
static lv_timer_t *s_timer;
static uint32_t s_tick;
static lv_timer_t *s_vibra_off_timer;

/* simple HSV(h,1,1) → RGB */
static void hue_to_rgb(uint8_t h, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint8_t region = h / 43;
    uint8_t rem = (h - region * 43) * 6;
    uint8_t q = (255 * (255 - rem)) >> 8;
    uint8_t t = (255 * rem) >> 8;
    switch (region) {
        case 0: *r = 255; *g = t; *b = 0; break;
        case 1: *r = q; *g = 255; *b = 0; break;
        case 2: *r = 0; *g = 255; *b = t; break;
        case 3: *r = 0; *g = q; *b = 255; break;
        case 4: *r = t; *g = 0; *b = 255; break;
        default: *r = 255; *g = 0; *b = q; break;
    }
}

static void led_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_tick++;
    switch (s_mode) {
        case LED_MODE_RAINBOW:
            for (int i = 0; i < BOARD_LED_COUNT; i++) {
                uint8_t r, g, b;
                hue_to_rgb((uint8_t)(s_tick * 3 + i * (256 / BOARD_LED_COUNT)), &r, &g, &b);
                /* dimmed: full-white WS2812 x10 is a lot of current */
                board_leds_set(i, r / 8, g / 8, b / 8);
            }
            board_leds_refresh();
            break;
        case LED_MODE_CHASE: {
            uint32_t pos = s_tick % BOARD_LED_COUNT;
            for (int i = 0; i < BOARD_LED_COUNT; i++) {
                board_leds_set(i, 0, i == pos ? 40 : 0, i == pos ? 20 : 0);
            }
            board_leds_refresh();
            break;
        }
        case LED_MODE_OFF:
        default:
            break;
    }
}

static void mode_dropdown_cb(lv_event_t *e)
{
    lv_obj_t *dd = lv_event_get_target(e);
    s_mode = (led_mode_t)lv_dropdown_get_selected(dd);
    if (s_mode == LED_MODE_OFF) {
        board_leds_clear();
        ui_set_status("LEDs off");
    } else {
        ui_set_status("LED animation running");
    }
}

static void vibra_off_cb(lv_timer_t *timer)
{
    (void)timer;
    board_vibra_set(0);
    s_vibra_off_timer = NULL;
}

static void pulse_btn_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_user_data(e);
    uint8_t strength = (uint8_t)lv_slider_get_value(slider);
    board_vibra_set(strength);
    ui_set_status("bzzz (%u%%)", strength);
    if (s_vibra_off_timer) {
        lv_timer_delete(s_vibra_off_timer);
    }
    s_vibra_off_timer = lv_timer_create(vibra_off_cb, 300, NULL);
    lv_timer_set_repeat_count(s_vibra_off_timer, 1);
}

void ledvib_app_create_tab(void)
{
    esp_err_t led_err = board_leds_init();
    esp_err_t vib_err = board_vibra_init();

    lv_obj_t *parent = ui_add_tab("LED+Vib");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "WS2812 LEDs (6 around the badge + 4 front panel):");

    lv_obj_t *dd = lv_dropdown_create(parent);
    lv_dropdown_set_options(dd, "Off\nRainbow\nChase");
    lv_obj_add_event_cb(dd, mode_dropdown_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_group_add_obj(ui_group(), dd);
    if (led_err != ESP_OK) {
        lv_obj_add_state(dd, LV_STATE_DISABLED);
    }

    l = lv_label_create(parent);
    lv_label_set_text(l, "\nVibration motor:");

    lv_obj_t *slider = lv_slider_create(parent);
    lv_obj_set_width(slider, LV_PCT(80));
    lv_slider_set_range(slider, 20, 100);
    lv_slider_set_value(slider, 60, LV_ANIM_OFF);
    lv_group_add_obj(ui_group(), slider);

    lv_obj_t *btn = lv_button_create(parent);
    l = lv_label_create(btn);
    lv_label_set_text(l, "Pulse (300 ms)");
    lv_obj_add_event_cb(btn, pulse_btn_cb, LV_EVENT_CLICKED, slider);
    lv_group_add_obj(ui_group(), btn);
    if (vib_err != ESP_OK) {
        lv_obj_add_state(btn, LV_STATE_DISABLED);
    }

    s_timer = lv_timer_create(led_timer_cb, 50, NULL);
}
