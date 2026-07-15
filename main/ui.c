/* LVGL demo UI shell: tabview + status bar + About and Keyboard tabs.
 * Feature modules add their own tabs via ui_add_tab().
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ui.h"

#include <stdarg.h>
#include <stdio.h>

#include "board.h"
#include "esp_idf_version.h"
#include "keyboard_input.h"
#include "lvgl.h"

#define UI_MAX_TABS 12

static lv_obj_t *s_tabview;
static lv_obj_t *s_status_label;
static lv_indev_t *s_keypad;

/* One focus group per tab, so the keypad can only reach what is on screen. */
typedef struct {
    lv_obj_t *page;
    lv_group_t *group;
} ui_tab_t;
static ui_tab_t s_tabs[UI_MAX_TABS];
static uint32_t s_tab_count;
static lv_group_t *s_build_group; /* group of the tab currently being built */

/* --- keyboard test tab state --- */
static lv_obj_t *s_kbd_log_label;
static lv_obj_t *s_kbd_textarea;
static lv_obj_t *s_badge_key_leds[6];
static char s_kbd_log[128];

lv_group_t *ui_group(void)
{
    return s_build_group;
}

/* Point the keypad at the visible tab's group and focus its first widget, so
 * "which tab am I on" and "what does enter press" never disagree. */
static void focus_active_tab(void)
{
    uint32_t active = lv_tabview_get_tab_active(s_tabview);
    if (active >= s_tab_count) {
        return;
    }
    lv_group_t *g = s_tabs[active].group;
    lv_group_set_default(g);
    if (s_keypad) {
        lv_indev_set_group(s_keypad, g);
    }
    if (lv_group_get_obj_count(g) > 0) {
        lv_group_focus_obj(lv_group_get_obj_by_index(g, 0));
    }
}

static void tab_changed_cb(lv_event_t *e)
{
    (void)e;
    focus_active_tab();
}

lv_obj_t *ui_add_tab(const char *name)
{
    lv_obj_t *page = lv_tabview_add_tab(s_tabview, name);
    if (s_tab_count >= UI_MAX_TABS) {
        LV_LOG_WARN("UI_MAX_TABS reached, '%s' gets no focus group", name);
        return page;
    }
    s_tabs[s_tab_count].page = page;
    s_tabs[s_tab_count].group = lv_group_create();
    s_build_group = s_tabs[s_tab_count].group;
    s_tab_count++;
    focus_active_tab(); /* new tab does not steal focus from the visible one */
    return page;
}

void ui_set_status(const char *fmt, ...)
{
    static char buf[160];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (s_status_label) {
        lv_label_set_text(s_status_label, buf);
    }
}

static void badge_key_cb(keyboard_badge_key_t key)
{
    uint32_t count = lv_tabview_get_tab_count(s_tabview);
    uint32_t active = lv_tabview_get_tab_active(s_tabview);
    if (key == BADGE_KEY_CIRCLE) {
        lv_tabview_set_active(s_tabview, (active + 1) % count, LV_ANIM_ON);
    } else if (key == BADGE_KEY_SQUARE) {
        lv_tabview_set_active(s_tabview, (active + count - 1) % count, LV_ANIM_ON);
    } else {
        return;
    }
    /* lv_tabview_set_active() does not send LV_EVENT_VALUE_CHANGED (only tab-bar
     * clicks and swipes do), so move the focus across ourselves. */
    focus_active_tab();
}

static void kbd_activity_cb(uint8_t keynum, uint8_t cap, bool pressed)
{
    if (!s_kbd_log_label) {
        return;
    }
    if (cap >= 0x10 && cap <= 0x15) { /* badge symbol keys */
        lv_obj_t *led = s_badge_key_leds[cap - 0x10];
        lv_obj_set_style_bg_opa(led, pressed ? LV_OPA_COVER : LV_OPA_30, 0);
    }
    if (cap >= 0x20 && cap < 0x7F) {
        snprintf(s_kbd_log, sizeof(s_kbd_log), "key #%u '%c' %s", keynum, cap,
                 pressed ? "down" : "up");
    } else {
        snprintf(s_kbd_log, sizeof(s_kbd_log), "key #%u (0x%02x) %s", keynum, cap,
                 pressed ? "down" : "up");
    }
    lv_label_set_text(s_kbd_log_label, s_kbd_log);
}

static void create_about_tab(lv_obj_t *parent)
{
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, "WHY2025 badge demo");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);

    lv_obj_t *info = lv_label_create(parent);
    lv_label_set_text_fmt(info,
        "ESP32-P4 @ ESP-IDF %s, LVGL %d.%d\n\n"
        "Hardware exercised by this demo:\n"
        "  - 720x720 ST7703 MIPI-DSI display\n"
        "  - TCA8418 keyboard matrix\n"
        "  - WiFi + BLE via ESP32-C6 (esp-hosted/SDIO)\n"
        "  - IMX219 camera (MIPI-CSI)\n"
        "  - microSD (SDMMC)\n"
        "  - MAX98357A speaker (I2S)\n"
        "  - BMI270 IMU + BME690 environmental sensor\n"
        "  - 10x WS2812 RGB LEDs\n"
        "  - vibration motor\n\n"
        "Navigation: circle = next tab, square = previous tab,\n"
        "tab/arrows move focus, enter activates.",
        esp_get_idf_version(), lv_version_major(), lv_version_minor());

    lv_obj_t *note = lv_label_create(parent);
    lv_label_set_text(note,
        "Not reachable from the P4 (see README):\n"
        "LoRa radio and display backlight brightness (both owned by the C6).");
    lv_obj_set_style_text_color(note, lv_palette_main(LV_PALETTE_GREY), 0);
}

static void create_keyboard_tab(lv_obj_t *parent)
{
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *hint = lv_label_create(parent);
    lv_label_set_text(hint, "Type below. Badge symbol keys light up:");

    /* badge symbol key indicators */
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), 64);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    static const char *badge_names[6] = {"sq", "tri", "x", "o", "cloud", "dia"};
    for (int i = 0; i < 6; i++) {
        lv_obj_t *led = lv_obj_create(row);
        lv_obj_set_size(led, 72, 40);
        lv_obj_set_style_bg_color(led, lv_palette_main(LV_PALETTE_ORANGE), 0);
        lv_obj_set_style_bg_opa(led, LV_OPA_30, 0);
        lv_obj_t *l = lv_label_create(led);
        lv_label_set_text(l, badge_names[i]);
        lv_obj_center(l);
        s_badge_key_leds[i] = led;
    }

    s_kbd_textarea = lv_textarea_create(parent);
    lv_obj_set_size(s_kbd_textarea, LV_PCT(100), 200);
    lv_textarea_set_placeholder_text(s_kbd_textarea, "focus me and type on the badge keyboard");
    lv_group_add_obj(ui_group(), s_kbd_textarea);

    s_kbd_log_label = lv_label_create(parent);
    lv_label_set_text(s_kbd_log_label, "last key: none");

    keyboard_input_set_activity_cb(kbd_activity_cb);
}

void ui_init(lv_indev_t *keypad_indev)
{
    s_keypad = keypad_indev;
    if (keypad_indev) {
        keyboard_input_set_badge_key_cb(badge_key_cb);
    }

    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_pad_all(screen, 0, 0);

    s_tabview = lv_tabview_create(screen);
    lv_tabview_set_tab_bar_size(s_tabview, 56);
    lv_obj_set_size(s_tabview, LV_PCT(100), BOARD_LCD_V_RES - 36);
    lv_obj_add_event_cb(s_tabview, tab_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_status_label = lv_label_create(screen);
    lv_obj_align(s_status_label, LV_ALIGN_BOTTOM_LEFT, 8, -6);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_status_label, BOARD_LCD_H_RES - 16);
    lv_label_set_text(s_status_label, "booting...");

    create_about_tab(ui_add_tab("About"));
    create_keyboard_tab(ui_add_tab("Keys"));
}
