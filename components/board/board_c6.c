/* ESP32-C6 co-processor reset.
 *
 * GPIO12 drives the C6's EN/CHIP_PU (note: shared with the TCA8418 keyboard
 * reset, so the keyboard must be (re)initialized after calling this).
 * GPIO13 is the C6's GPIO9 boot strap and must be high during reset for a
 * normal boot — it is NOT a reset line, even though the esp-hosted config
 * inherited from BadgeVMS names it "reset slave".
 *
 * A hard C6 reset before esp_wifi_init() makes the esp-hosted SDIO handshake
 * deterministic: without it the slave can be left in a stale session from a
 * previous host boot and never answers the INIT request. (BadgeVMS resets
 * the C6 the same way, via its C6-firmware-update path.) The C6 also enables
 * the display + keyboard backlights at its own boot.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board_c6";

#define C6_EN_GPIO   12
#define C6_BOOT_GPIO 13

esp_err_t board_c6_reset(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << C6_EN_GPIO) | (1ULL << C6_BOOT_GPIO),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "gpio");

    gpio_set_level(C6_BOOT_GPIO, 1); /* normal boot */
    gpio_set_level(C6_EN_GPIO, 0);   /* also resets the TCA8418 */
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_level(C6_EN_GPIO, 1);
    /* give the C6 time to boot its esp-hosted slave (and the backlights) */
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGI(TAG, "C6 hard reset done");
    return ESP_OK;
}
