/* Vibration motor (transistor-driven) with LEDC PWM on GPIO8.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "board_vibra";

#define VIBRA_TIMER      LEDC_TIMER_1
#define VIBRA_CHANNEL    LEDC_CHANNEL_1
#define VIBRA_FREQ_HZ    20000
#define VIBRA_RESOLUTION LEDC_TIMER_10_BIT

static bool s_init;

esp_err_t board_vibra_init(void)
{
    if (s_init) {
        return ESP_OK;
    }
    ledc_timer_config_t timer_cfg = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = VIBRA_RESOLUTION,
        .timer_num = VIBRA_TIMER,
        .freq_hz = VIBRA_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "timer");

    ledc_channel_config_t chan_cfg = {
        .gpio_num = BOARD_VIBRA_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = VIBRA_CHANNEL,
        .timer_sel = VIBRA_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&chan_cfg), TAG, "channel");
    s_init = true;
    ESP_LOGI(TAG, "vibration motor up on GPIO%d", BOARD_VIBRA_GPIO);
    return ESP_OK;
}

esp_err_t board_vibra_set(uint8_t strength)
{
    if (!s_init) {
        return ESP_ERR_INVALID_STATE;
    }
    if (strength > 100) {
        strength = 100;
    }
    uint32_t max_duty = (1 << VIBRA_RESOLUTION) - 1;
    uint32_t duty = (max_duty * strength) / 100;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, VIBRA_CHANNEL, duty), TAG, "duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, VIBRA_CHANNEL);
}
