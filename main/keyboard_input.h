/* Badge keyboard → LVGL keypad input device.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BADGE_KEY_SQUARE,
    BADGE_KEY_TRIANGLE,
    BADGE_KEY_CROSS,
    BADGE_KEY_CIRCLE,
    BADGE_KEY_CLOUD,
    BADGE_KEY_DIAMOND,
} keyboard_badge_key_t;

typedef void (*keyboard_badge_key_cb_t)(keyboard_badge_key_t key);
/* Raw activity tap for the keyboard-test tab: key number, translated cap
 * (printable char or sentinel), press/release. Called from the LVGL task. */
typedef void (*keyboard_activity_cb_t)(uint8_t keynum, uint8_t cap, bool pressed);

/* Init the TCA8418 and register an LVGL keypad indev. Returns NULL on error. */
lv_indev_t *keyboard_input_init(void);
void keyboard_input_set_badge_key_cb(keyboard_badge_key_cb_t cb);
void keyboard_input_set_activity_cb(keyboard_activity_cb_t cb);

#ifdef __cplusplus
}
#endif
