/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

void ble_app_create_tab(void);
/* Start the NimBLE host; call after wifi_app_start() (needs esp-hosted). */
void ble_app_start(void);
