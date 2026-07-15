/* BMI270 IMU + BME690 environmental sensor glue: Bosch SensorAPI cores with
 * I2C callbacks on the shared i2c_master bus.
 *
 * The BMI270 requires an ~8 KB config-file upload at init (part of the Bosch
 * API); at the 100 kHz bus rate that takes just under a second.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include <string.h>

#include "bme69x.h"
#include "bmi270.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board_sensors";

static i2c_master_dev_handle_t s_bmi_dev;
static i2c_master_dev_handle_t s_bme_dev;
static struct bmi2_dev s_bmi;
static struct bme69x_dev s_bme;
static bool s_bmi_ok;
static bool s_bme_ok;

/* --- Bosch API interface callbacks -------------------------------------- */

static int8_t i2c_reg_read(uint8_t reg, uint8_t *data, uint32_t len, void *intf_ptr)
{
    i2c_master_dev_handle_t dev = intf_ptr;
    return i2c_master_transmit_receive(dev, &reg, 1, data, len, 200) == ESP_OK ? 0 : -1;
}

static int8_t i2c_reg_write(uint8_t reg, const uint8_t *data, uint32_t len, void *intf_ptr)
{
    i2c_master_dev_handle_t dev = intf_ptr;
    static uint8_t buf[64];
    if (len + 1 > sizeof(buf)) {
        return -1;
    }
    buf[0] = reg;
    memcpy(&buf[1], data, len);
    return i2c_master_transmit(dev, buf, len + 1, 200) == ESP_OK ? 0 : -1;
}

static void delay_us(uint32_t period_us, void *intf_ptr)
{
    (void)intf_ptr;
    if (period_us < 2000) {
        esp_rom_delay_us(period_us);
    } else {
        vTaskDelay(pdMS_TO_TICKS(period_us / 1000 + 1));
    }
}

/* --- init ---------------------------------------------------------------- */

static esp_err_t add_dev(uint8_t addr, i2c_master_dev_handle_t *out)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = BOARD_I2C_FREQ_HZ,
    };
    return i2c_master_bus_add_device(board_i2c_bus(), &cfg, out);
}

static esp_err_t bmi270_setup(void)
{
    ESP_RETURN_ON_ERROR(add_dev(BOARD_I2C_ADDR_BMI270, &s_bmi_dev), TAG, "bmi dev");

    s_bmi.intf = BMI2_I2C_INTF;
    s_bmi.intf_ptr = s_bmi_dev;
    s_bmi.read = i2c_reg_read;
    s_bmi.write = i2c_reg_write;
    s_bmi.delay_us = delay_us;
    s_bmi.read_write_len = 32;
    s_bmi.config_file_ptr = NULL; /* default in-API config blob */

    int8_t rslt = bmi270_init(&s_bmi);
    ESP_RETURN_ON_FALSE(rslt == BMI2_OK, ESP_FAIL, TAG, "bmi270_init rslt=%d", rslt);

    struct bmi2_sens_config cfg[2] = {
        {.type = BMI2_ACCEL},
        {.type = BMI2_GYRO},
    };
    rslt = bmi2_get_sensor_config(cfg, 2, &s_bmi);
    ESP_RETURN_ON_FALSE(rslt == BMI2_OK, ESP_FAIL, TAG, "get cfg rslt=%d", rslt);
    cfg[0].cfg.acc.odr = BMI2_ACC_ODR_50HZ;
    cfg[0].cfg.acc.range = BMI2_ACC_RANGE_2G;
    cfg[1].cfg.gyr.odr = BMI2_GYR_ODR_50HZ;
    cfg[1].cfg.gyr.range = BMI2_GYR_RANGE_2000;
    rslt = bmi2_set_sensor_config(cfg, 2, &s_bmi);
    ESP_RETURN_ON_FALSE(rslt == BMI2_OK, ESP_FAIL, TAG, "set cfg rslt=%d", rslt);

    uint8_t sens_list[2] = {BMI2_ACCEL, BMI2_GYRO};
    rslt = bmi2_sensor_enable(sens_list, 2, &s_bmi);
    ESP_RETURN_ON_FALSE(rslt == BMI2_OK, ESP_FAIL, TAG, "enable rslt=%d", rslt);
    return ESP_OK;
}

static esp_err_t bme690_setup(void)
{
    ESP_RETURN_ON_ERROR(add_dev(BOARD_I2C_ADDR_BME690, &s_bme_dev), TAG, "bme dev");

    s_bme.intf = BME69X_I2C_INTF;
    s_bme.intf_ptr = s_bme_dev;
    s_bme.read = i2c_reg_read;
    s_bme.write = i2c_reg_write;
    s_bme.delay_us = delay_us;
    s_bme.amb_temp = 25;

    int8_t rslt = bme69x_init(&s_bme);
    ESP_RETURN_ON_FALSE(rslt == BME69X_OK, ESP_FAIL, TAG, "bme69x_init rslt=%d", rslt);

    struct bme69x_conf conf = {
        .os_hum = BME69X_OS_2X,
        .os_temp = BME69X_OS_4X,
        .os_pres = BME69X_OS_4X,
        .filter = BME69X_FILTER_OFF,
        .odr = BME69X_ODR_NONE,
    };
    rslt = bme69x_set_conf(&conf, &s_bme);
    ESP_RETURN_ON_FALSE(rslt == BME69X_OK, ESP_FAIL, TAG, "set_conf rslt=%d", rslt);

    struct bme69x_heatr_conf heatr = {
        .enable = BME69X_ENABLE,
        .heatr_temp = 300,
        .heatr_dur = 100,
    };
    rslt = bme69x_set_heatr_conf(BME69X_FORCED_MODE, &heatr, &s_bme);
    ESP_RETURN_ON_FALSE(rslt == BME69X_OK, ESP_FAIL, TAG, "heatr rslt=%d", rslt);
    return ESP_OK;
}

esp_err_t board_sensors_init(void)
{
    ESP_RETURN_ON_FALSE(board_i2c_bus(), ESP_ERR_INVALID_STATE, TAG, "i2c not up");

    s_bmi_ok = bmi270_setup() == ESP_OK;
    s_bme_ok = bme690_setup() == ESP_OK;
    ESP_LOGI(TAG, "BMI270: %s, BME690: %s", s_bmi_ok ? "OK" : "FAILED",
             s_bme_ok ? "OK" : "FAILED");
    return (s_bmi_ok || s_bme_ok) ? ESP_OK : ESP_FAIL;
}

esp_err_t board_imu_read(float accel_g[3], float gyro_dps[3])
{
    if (!s_bmi_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    struct bmi2_sens_data data = {0};
    if (bmi2_get_sensor_data(&data, &s_bmi) != BMI2_OK) {
        return ESP_FAIL;
    }
    for (int i = 0; i < 3; i++) {
        int16_t a = (&data.acc.x)[i];
        int16_t g = (&data.gyr.x)[i];
        accel_g[i] = a * 2.0f / 32768.0f;      /* +/-2 g range */
        gyro_dps[i] = g * 2000.0f / 32768.0f;  /* +/-2000 dps range */
    }
    return ESP_OK;
}

esp_err_t board_env_read(float *temp_c, float *hum_pct, float *press_hpa, float *gas_kohm)
{
    if (!s_bme_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    int8_t rslt = bme69x_set_op_mode(BME69X_FORCED_MODE, &s_bme);
    if (rslt != BME69X_OK) {
        return ESP_FAIL;
    }
    struct bme69x_conf conf;
    bme69x_get_conf(&conf, &s_bme);
    uint32_t meas_us = bme69x_get_meas_dur(BME69X_FORCED_MODE, &conf, &s_bme);
    delay_us(meas_us + 100 * 1000 /* heater */, NULL);

    struct bme69x_data data;
    uint8_t n = 0;
    rslt = bme69x_get_data(BME69X_FORCED_MODE, &data, &n, &s_bme);
    if (rslt != BME69X_OK || n == 0) {
        return ESP_FAIL;
    }
    *temp_c = data.temperature;
    *hum_pct = data.humidity;
    *press_hpa = data.pressure / 100.0f;
    *gas_kohm = data.gas_resistance / 1000.0f;
    return ESP_OK;
}
