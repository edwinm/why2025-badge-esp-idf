/* Sony IMX219 esp_cam_sensor driver (MIPI CSI-2, 2 lanes, RAW10).
 *
 * Modeled on the esp_cam_sensor in-tree drivers (Apache-2.0); register
 * sequences ported from the Linux kernel imx219 driver. Written for the
 * WHY2025 badge, which pairs the ESP32-P4 CSI port with an RPi-Camera-v2
 * style module (24 MHz oscillator on the module, no XCLK from the host).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"

#include "esp_cam_sensor.h"
#include "esp_cam_sensor_detect.h"
#include "imx219.h"
#include "imx219_settings.h"
#include "imx219_gain_map.h"

#define IMX219_SENSOR_NAME "IMX219"
#define delay_ms(ms) vTaskDelay(((ms) > portTICK_PERIOD_MS ? (ms) / portTICK_PERIOD_MS : 1))

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const char *TAG = "imx219";

typedef struct {
    uint32_t exposure_lines;
    uint32_t gain_index;
    uint8_t hmirror;
    uint8_t vflip;
} imx219_para_t;

static const esp_cam_sensor_isp_info_t imx219_isp_info[] = {
    {
        /* 1640x1232 binned @30fps */
        .isp_v1_info = {
            .version = SENSOR_ISP_INFO_VERSION_DEFAULT,
            .pclk = 182400000,
            .vts = 0x06E3,
            .hts = 3448,
            .bayer_type = ESP_CAM_SENSOR_BAYER_RGGB,
        },
    },
    {
        /* 1920x1080 crop @30fps */
        .isp_v1_info = {
            .version = SENSOR_ISP_INFO_VERSION_DEFAULT,
            .pclk = 182400000,
            .vts = 0x06E3,
            .hts = 3448,
            .bayer_type = ESP_CAM_SENSOR_BAYER_RGGB,
        },
    },
};

static const esp_cam_sensor_format_t imx219_format_info[] = {
    {
        .name = "MIPI_2lane_24Minput_RAW10_1640x1232_binned_30fps",
        .format = ESP_CAM_SENSOR_PIXFORMAT_RAW10,
        .port = ESP_CAM_SENSOR_MIPI_CSI,
        .xclk = 24000000,
        .width = 1640,
        .height = 1232,
        .regs = imx219_mode_1640x1232_regs,
        .regs_size = ARRAY_SIZE(imx219_mode_1640x1232_regs),
        .fps = 30,
        .isp_info = &imx219_isp_info[0],
        .mipi_info = {
            .mipi_clk = 456000000,
            .lane_num = 2,
            .line_sync_en = false,
        },
        .reserved = NULL,
    },
    {
        .name = "MIPI_2lane_24Minput_RAW10_1920x1080_30fps",
        .format = ESP_CAM_SENSOR_PIXFORMAT_RAW10,
        .port = ESP_CAM_SENSOR_MIPI_CSI,
        .xclk = 24000000,
        .width = 1920,
        .height = 1080,
        .regs = imx219_mode_1920x1080_regs,
        .regs_size = ARRAY_SIZE(imx219_mode_1920x1080_regs),
        .fps = 30,
        .isp_info = &imx219_isp_info[1],
        .mipi_info = {
            .mipi_clk = 456000000,
            .lane_num = 2,
            .line_sync_en = false,
        },
        .reserved = NULL,
    },
};

#if CONFIG_CAMERA_IMX219_MIPI_RAW10_1920X1080_30FPS
#define IMX219_FORMAT_DEFAULT_INDEX 1
#else /* 1640x1232 binned (default) */
#define IMX219_FORMAT_DEFAULT_INDEX 0
#endif

static esp_err_t imx219_read_reg8(esp_sccb_io_handle_t sccb, uint16_t reg, uint8_t *val)
{
    return esp_sccb_transmit_receive_reg_a16v8(sccb, reg, val);
}

static esp_err_t imx219_write_reg8(esp_sccb_io_handle_t sccb, uint16_t reg, uint8_t val)
{
    return esp_sccb_transmit_reg_a16v8(sccb, reg, val);
}

static esp_err_t imx219_write_array(esp_sccb_io_handle_t sccb, const imx219_reginfo_t *regs)
{
    esp_err_t ret = ESP_OK;
    for (int i = 0; ret == ESP_OK && regs[i].reg != IMX219_REG_END; i++) {
        if (regs[i].reg == IMX219_REG_DELAY) {
            delay_ms(regs[i].val);
        } else {
            ret = imx219_write_reg8(sccb, regs[i].reg, regs[i].val);
        }
    }
    return ret;
}

static esp_err_t imx219_get_sensor_id(esp_cam_sensor_device_t *dev, esp_cam_sensor_id_t *id)
{
    uint8_t h = 0, l = 0;
    ESP_RETURN_ON_ERROR(imx219_read_reg8(dev->sccb_handle, IMX219_REG_CHIP_ID, &h), TAG, "id h");
    ESP_RETURN_ON_ERROR(imx219_read_reg8(dev->sccb_handle, IMX219_REG_CHIP_ID + 1, &l), TAG, "id l");
    id->pid = (h << 8) | l;
    return ESP_OK;
}

static esp_err_t imx219_set_stream(esp_cam_sensor_device_t *dev, int enable)
{
    esp_err_t ret = imx219_write_reg8(dev->sccb_handle, IMX219_REG_MODE_SELECT,
                                      enable ? IMX219_MODE_STREAMING : IMX219_MODE_STANDBY);
    if (ret == ESP_OK) {
        dev->stream_status = enable;
    }
    ESP_LOGD(TAG, "stream=%d", enable);
    return ret;
}

static esp_err_t imx219_set_exposure_val(esp_cam_sensor_device_t *dev, uint32_t lines)
{
    imx219_para_t *para = dev->priv;
    uint32_t max_lines = dev->cur_format->isp_info->isp_v1_info.vts - IMX219_EXPOSURE_OFFSET;
    if (lines < IMX219_EXPOSURE_MIN) {
        lines = IMX219_EXPOSURE_MIN;
    }
    if (lines > max_lines) {
        lines = max_lines;
    }
    esp_err_t ret = imx219_write_reg8(dev->sccb_handle, IMX219_REG_EXPOSURE_H, (lines >> 8) & 0xFF);
    ret |= imx219_write_reg8(dev->sccb_handle, IMX219_REG_EXPOSURE_L, lines & 0xFF);
    if (ret == ESP_OK) {
        para->exposure_lines = lines;
    }
    return ret;
}

static esp_err_t imx219_set_gain_index(esp_cam_sensor_device_t *dev, uint32_t index)
{
    imx219_para_t *para = dev->priv;
    if (index >= ARRAY_SIZE(imx219_gain_map)) {
        index = ARRAY_SIZE(imx219_gain_map) - 1;
    }
    /* gain-map index == analog gain code, gain = 256/(256-code) */
    esp_err_t ret = imx219_write_reg8(dev->sccb_handle, IMX219_REG_ANALOG_GAIN, index);
    if (ret == ESP_OK) {
        para->gain_index = index;
    }
    return ret;
}

static esp_err_t imx219_update_orientation(esp_cam_sensor_device_t *dev)
{
    imx219_para_t *para = dev->priv;
    uint8_t val = (para->hmirror ? 1 : 0) | (para->vflip ? 2 : 0);
    return imx219_write_reg8(dev->sccb_handle, IMX219_REG_ORIENTATION, val);
}

static esp_err_t imx219_set_test_pattern(esp_cam_sensor_device_t *dev, int enable)
{
    esp_err_t ret = imx219_write_reg8(dev->sccb_handle, IMX219_REG_TEST_PATTERN, 0x00);
    ret |= imx219_write_reg8(dev->sccb_handle, IMX219_REG_TEST_PATTERN + 1, enable ? 0x02 : 0x00);
    return ret;
}

static esp_err_t imx219_query_para_desc(esp_cam_sensor_device_t *dev, esp_cam_sensor_param_desc_t *qdesc)
{
    esp_err_t ret = ESP_OK;
    switch (qdesc->id) {
    case ESP_CAM_SENSOR_EXPOSURE_VAL:
        qdesc->type = ESP_CAM_SENSOR_PARAM_TYPE_NUMBER;
        qdesc->number.minimum = IMX219_EXPOSURE_MIN;
        qdesc->number.maximum = dev->cur_format->isp_info->isp_v1_info.vts - IMX219_EXPOSURE_OFFSET;
        qdesc->number.step = 1;
        qdesc->default_value = IMX219_EXPOSURE_DEFAULT;
        break;
    case ESP_CAM_SENSOR_GAIN:
        qdesc->type = ESP_CAM_SENSOR_PARAM_TYPE_ENUMERATION;
        qdesc->enumeration.count = ARRAY_SIZE(imx219_gain_map);
        qdesc->enumeration.elements = imx219_gain_map;
        qdesc->default_value = 0x80;
        break;
    case ESP_CAM_SENSOR_GROUP_EXP_GAIN:
        qdesc->type = ESP_CAM_SENSOR_PARAM_TYPE_U8;
        qdesc->u8.size = sizeof(esp_cam_sensor_gh_exp_gain_t);
        break;
    case ESP_CAM_SENSOR_VFLIP:
    case ESP_CAM_SENSOR_HMIRROR:
        qdesc->type = ESP_CAM_SENSOR_PARAM_TYPE_NUMBER;
        qdesc->number.minimum = 0;
        qdesc->number.maximum = 1;
        qdesc->number.step = 1;
        qdesc->default_value = 0;
        break;
    default:
        ESP_LOGD(TAG, "id=%" PRIx32 " is not supported", qdesc->id);
        ret = ESP_ERR_INVALID_ARG;
        break;
    }
    return ret;
}

static esp_err_t imx219_get_para_value(esp_cam_sensor_device_t *dev, uint32_t id, void *arg, size_t size)
{
    imx219_para_t *para = dev->priv;
    switch (id) {
    case ESP_CAM_SENSOR_EXPOSURE_VAL:
        *(uint32_t *)arg = para->exposure_lines;
        return ESP_OK;
    case ESP_CAM_SENSOR_GAIN:
        *(uint32_t *)arg = para->gain_index;
        return ESP_OK;
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

static esp_err_t imx219_set_para_value(esp_cam_sensor_device_t *dev, uint32_t id, const void *arg, size_t size)
{
    imx219_para_t *para = dev->priv;
    esp_err_t ret = ESP_OK;
    switch (id) {
    case ESP_CAM_SENSOR_EXPOSURE_VAL:
        ret = imx219_set_exposure_val(dev, *(uint32_t *)arg);
        break;
    case ESP_CAM_SENSOR_GAIN:
        ret = imx219_set_gain_index(dev, *(uint32_t *)arg);
        break;
    case ESP_CAM_SENSOR_GROUP_EXP_GAIN: {
        const esp_cam_sensor_gh_exp_gain_t *value = arg;
        ret = imx219_set_exposure_val(dev, value->exposure_val);
        ret |= imx219_set_gain_index(dev, value->gain_index);
        break;
    }
    case ESP_CAM_SENSOR_VFLIP:
        para->vflip = *(int *)arg ? 1 : 0;
        ret = imx219_update_orientation(dev);
        break;
    case ESP_CAM_SENSOR_HMIRROR:
        para->hmirror = *(int *)arg ? 1 : 0;
        ret = imx219_update_orientation(dev);
        break;
    default:
        ret = ESP_ERR_INVALID_ARG;
        break;
    }
    return ret;
}

static esp_err_t imx219_query_support_formats(esp_cam_sensor_device_t *dev, esp_cam_sensor_format_array_t *formats)
{
    formats->count = ARRAY_SIZE(imx219_format_info);
    formats->format_array = &imx219_format_info[0];
    return ESP_OK;
}

static esp_err_t imx219_query_support_capability(esp_cam_sensor_device_t *dev, esp_cam_sensor_capability_t *caps)
{
    caps->fmt_raw = 1;
    return ESP_OK;
}

static esp_err_t imx219_set_format(esp_cam_sensor_device_t *dev, const esp_cam_sensor_format_t *format)
{
    if (format == NULL) {
        format = &imx219_format_info[IMX219_FORMAT_DEFAULT_INDEX];
    }

    /* common 2-lane RAW10 init, then the mode window */
    esp_err_t ret = imx219_write_array(dev->sccb_handle, imx219_init_regs_2lane_raw10);
    ESP_RETURN_ON_ERROR(ret, TAG, "common regs failed");
    ret = imx219_write_array(dev->sccb_handle, (const imx219_reginfo_t *)format->regs);
    ESP_RETURN_ON_ERROR(ret, TAG, "mode regs failed");

    dev->cur_format = format;
    imx219_para_t *para = dev->priv;
    para->exposure_lines = IMX219_EXPOSURE_DEFAULT;
    para->gain_index = 0x80;
    ESP_LOGI(TAG, "format: %s", format->name);

    return ESP_OK;
}

static esp_err_t imx219_get_format(esp_cam_sensor_device_t *dev, esp_cam_sensor_format_t *format)
{
    if (dev->cur_format == NULL) {
        return ESP_FAIL;
    }
    memcpy(format, dev->cur_format, sizeof(esp_cam_sensor_format_t));
    return ESP_OK;
}

static esp_err_t imx219_priv_ioctl(esp_cam_sensor_device_t *dev, uint32_t cmd, void *arg)
{
    esp_err_t ret;
    switch (cmd) {
    case ESP_CAM_SENSOR_IOC_S_STREAM:
        ret = imx219_set_stream(dev, *(int *)arg);
        break;
    case ESP_CAM_SENSOR_IOC_S_TEST_PATTERN:
        ret = imx219_set_test_pattern(dev, *(int *)arg);
        break;
    case ESP_CAM_SENSOR_IOC_G_CHIP_ID:
        ret = imx219_get_sensor_id(dev, arg);
        break;
    case ESP_CAM_SENSOR_IOC_SW_RESET:
        ret = imx219_write_reg8(dev->sccb_handle, IMX219_REG_SW_RESET, 0x01);
        delay_ms(10);
        break;
    default:
        ret = ESP_ERR_INVALID_ARG;
        break;
    }
    return ret;
}

static esp_err_t imx219_power_on(esp_cam_sensor_device_t *dev)
{
    if (dev->reset_pin >= 0) {
        gpio_config_t conf = {
            .pin_bit_mask = 1ULL << dev->reset_pin,
            .mode = GPIO_MODE_OUTPUT,
        };
        ESP_RETURN_ON_ERROR(gpio_config(&conf), TAG, "reset pin");
        /* XCLR low = reset; after release wait >= t4+t5 (~6.2 ms) */
        gpio_set_level(dev->reset_pin, 0);
        delay_ms(10);
        gpio_set_level(dev->reset_pin, 1);
        delay_ms(10);
    }
    return ESP_OK;
}

static esp_err_t imx219_power_off(esp_cam_sensor_device_t *dev)
{
    if (dev->reset_pin >= 0) {
        gpio_set_level(dev->reset_pin, 0);
    }
    return ESP_OK;
}

static esp_err_t imx219_delete(esp_cam_sensor_device_t *dev)
{
    if (dev) {
        free(dev->priv);
        free(dev);
    }
    return ESP_OK;
}

static const esp_cam_sensor_ops_t imx219_ops = {
    .query_para_desc = imx219_query_para_desc,
    .get_para_value = imx219_get_para_value,
    .set_para_value = imx219_set_para_value,
    .query_support_formats = imx219_query_support_formats,
    .query_support_capability = imx219_query_support_capability,
    .set_format = imx219_set_format,
    .get_format = imx219_get_format,
    .priv_ioctl = imx219_priv_ioctl,
    .del = imx219_delete,
};

esp_cam_sensor_device_t *imx219_detect(esp_cam_sensor_config_t *config)
{
    if (config == NULL) {
        return NULL;
    }

    esp_cam_sensor_device_t *dev = calloc(1, sizeof(esp_cam_sensor_device_t));
    if (dev == NULL) {
        return NULL;
    }
    dev->priv = calloc(1, sizeof(imx219_para_t));
    if (dev->priv == NULL) {
        free(dev);
        return NULL;
    }

    dev->name = (char *)IMX219_SENSOR_NAME;
    dev->sccb_handle = config->sccb_handle;
    dev->xclk_pin = config->xclk_pin;
    dev->reset_pin = config->reset_pin;
    dev->pwdn_pin = config->pwdn_pin;
    dev->sensor_port = config->sensor_port;
    dev->ops = &imx219_ops;
    dev->cur_format = &imx219_format_info[IMX219_FORMAT_DEFAULT_INDEX];

    if (imx219_power_on(dev) != ESP_OK) {
        ESP_LOGE(TAG, "camera power on failed");
        goto err_free;
    }
    if (imx219_get_sensor_id(dev, &dev->id) != ESP_OK || dev->id.pid != IMX219_CHIP_ID) {
        ESP_LOGE(TAG, "sensor is not IMX219 (pid=0x%x)", dev->id.pid);
        goto err_free;
    }
    ESP_LOGI(TAG, "detected IMX219 (pid=0x%x)", dev->id.pid);
    return dev;

err_free:
    imx219_power_off(dev);
    free(dev->priv);
    free(dev);
    return NULL;
}

#if CONFIG_CAMERA_IMX219_AUTO_DETECT_MIPI_INTERFACE_SENSOR
ESP_CAM_SENSOR_DETECT_FN(imx219_detect, ESP_CAM_SENSOR_MIPI_CSI, IMX219_SCCB_ADDR)
{
    ((esp_cam_sensor_config_t *)config)->sensor_port = ESP_CAM_SENSOR_MIPI_CSI;
    return imx219_detect(config);
}
#endif
