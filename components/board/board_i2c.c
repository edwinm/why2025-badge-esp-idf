/* Shared I2C master bus (SDA=18, SCL=20, 100 kHz).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "board_i2c";

static i2c_master_bus_handle_t s_bus;

esp_err_t board_i2c_init(void)
{
    if (s_bus) {
        return ESP_OK;
    }
    i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, /* board has external pull-ups too */
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
    }
    return err;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_bus;
}

bool board_i2c_probe(uint8_t addr)
{
    if (!s_bus) {
        return false;
    }
    return i2c_master_probe(s_bus, addr, 50) == ESP_OK;
}
