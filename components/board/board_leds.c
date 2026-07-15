/* WS2812B chain (6 carrier + 4 front panel LEDs) via RMT on GPIO10.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "esp_check.h"
#include "esp_log.h"
#include "led_strip.h"

static const char *TAG = "board_leds";

static led_strip_handle_t s_strip;

esp_err_t board_leds_init(void)
{
    if (s_strip) {
        return ESP_OK;
    }
    led_strip_config_t strip_config = {
        .strip_gpio_num = BOARD_LED_GPIO,
        .max_leds = BOARD_LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000,
    };
    ESP_RETURN_ON_ERROR(led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip), TAG, "rmt");
    led_strip_clear(s_strip);
    ESP_LOGI(TAG, "%d WS2812 LEDs up on GPIO%d", BOARD_LED_COUNT, BOARD_LED_GPIO);
    return ESP_OK;
}

esp_err_t board_leds_set(uint32_t index, uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_strip) {
        return ESP_ERR_INVALID_STATE;
    }
    return led_strip_set_pixel(s_strip, index, r, g, b);
}

esp_err_t board_leds_refresh(void)
{
    if (!s_strip) {
        return ESP_ERR_INVALID_STATE;
    }
    return led_strip_refresh(s_strip);
}

esp_err_t board_leds_clear(void)
{
    if (!s_strip) {
        return ESP_ERR_INVALID_STATE;
    }
    return led_strip_clear(s_strip);
}
