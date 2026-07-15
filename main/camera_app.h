/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

void camera_app_create_tab(void);
/* Bring up esp_video + V4L2 pipeline; degrades gracefully if no camera. */
void camera_app_start(void);
