/* Sony IMX219 (Raspberry Pi Camera v2 class module) esp_cam_sensor driver.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "esp_cam_sensor.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IMX219_SCCB_ADDR 0x10

esp_cam_sensor_device_t *imx219_detect(esp_cam_sensor_config_t *config);

#ifdef __cplusplus
}
#endif
