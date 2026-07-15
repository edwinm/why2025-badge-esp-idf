/* MAX98357A mono amp on I2S (BCLK 26, WS 25, DOUT 27, SD_MODE 24).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "board_audio";

static i2s_chan_handle_t s_tx;

esp_err_t board_audio_init(uint32_t sample_rate_hz)
{
    if (s_tx) {
        return ESP_OK;
    }

    gpio_config_t sd_mode_cfg = {
        .pin_bit_mask = 1ULL << BOARD_I2S_GPIO_SDMODE,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&sd_mode_cfg), TAG, "sd_mode gpio");
    gpio_set_level(BOARD_I2S_GPIO_SDMODE, 0); /* muted until playback */

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, NULL), TAG, "chan");

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate_hz),
        /* MAX98357A: 16-bit data, plays the left slot in stereo framing */
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = BOARD_I2S_GPIO_BCLK,
            .ws = BOARD_I2S_GPIO_WS,
            .dout = BOARD_I2S_GPIO_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "std mode");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "enable");

    ESP_LOGI(TAG, "I2S audio up at %lu Hz", (unsigned long)sample_rate_hz);
    return ESP_OK;
}

esp_err_t board_audio_write(const int16_t *samples, size_t count)
{
    if (!s_tx) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t written = 0;
    return i2s_channel_write(s_tx, samples, count * sizeof(int16_t), &written, portMAX_DELAY);
}

void board_audio_set_enabled(bool enabled)
{
    gpio_set_level(BOARD_I2S_GPIO_SDMODE, enabled ? 1 : 0);
}
