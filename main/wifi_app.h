/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Build the WiFi tab (LVGL task context). */
void wifi_app_create_tab(void);
/* Bring up netif/event loop + esp_wifi_remote; call after the UI exists
 * (runs the esp-hosted handshake, can take a moment). */
void wifi_app_start(void);
