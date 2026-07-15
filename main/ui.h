/* LVGL demo UI: one tab per hardware block.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Build the tabview UI. Call from the LVGL task context (lvgl_port_lock held
 * by the caller). The keypad indev group must exist first. */
void ui_init(lv_indev_t *keypad_indev);

/* The group widgets get added to; feature tabs use it for focusables. */
lv_group_t *ui_group(void);

/* Append a tab to the tabview and return its content object. Feature
 * modules build their UI inside it. LVGL task context only. */
lv_obj_t *ui_add_tab(const char *name);

/* Log-style status line at the bottom of the screen. Safe to call from the
 * LVGL task only. */
void ui_set_status(const char *fmt, ...);

#ifdef __cplusplus
}
#endif
