/* TCA8418 keyboard-matrix controller (I2C 0x34, 8 rows x 10 cols).
 *
 * The chip's INT output is not routed to the P4 on this board, so a small
 * task polls the key-event FIFO instead. Register init follows the TCA8418
 * datasheet (docs/Carrier/datasheets/tca8418.pdf).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "board_kbd";

/* TCA8418 registers */
#define REG_CFG         0x01
#define REG_INT_STAT    0x02
#define REG_KEY_LCK_EC  0x03
#define REG_KEY_EVENT_A 0x04
#define REG_KP_GPIO1    0x1D /* ROW0-7 in keypad mode */
#define REG_KP_GPIO2    0x1E /* COL0-7 in keypad mode */
#define REG_KP_GPIO3    0x1F /* COL8-9 in keypad mode */

#define POLL_PERIOD_MS  30

static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_queue;

static esp_err_t reg_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 100);
}

static esp_err_t reg_read(uint8_t reg, uint8_t *val)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, val, 1, 100);
}

static void keyboard_poll_task(void *arg)
{
    for (;;) {
        uint8_t count = 0;
        if (reg_read(REG_KEY_LCK_EC, &count) == ESP_OK) {
            count &= 0x0F;
            while (count--) {
                uint8_t raw = 0;
                if (reg_read(REG_KEY_EVENT_A, &raw) != ESP_OK || raw == 0) {
                    break;
                }
                board_key_event_t ev = {
                    .key = raw & 0x7F,
                    .pressed = (raw & 0x80) != 0,
                };
                /* Raw matrix position as reported by the chip. Enable with
                 * `idf.py monitor` + CONFIG_LOG_DEFAULT_LEVEL_DEBUG (or
                 * esp_log_level_set("board_kbd", ESP_LOG_DEBUG)) to tell a
                 * wiring fault (key never appears here) apart from a keymap
                 * problem (appears here, wrong character on screen). */
                ESP_LOGD(TAG, "raw 0x%02x -> key #%u %s", raw, ev.key,
                         ev.pressed ? "down" : "up");
                if (ev.key >= 1 && ev.key <= 80) {
                    xQueueSend(s_queue, &ev, 0);
                }
            }
            /* clear the (unwired) interrupt flags */
            reg_write(REG_INT_STAT, 0x1F);
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_PERIOD_MS));
    }
}

esp_err_t board_keyboard_init(void)
{
    if (s_dev) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(board_i2c_bus(), ESP_ERR_INVALID_STATE, TAG, "i2c not up");

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_I2C_ADDR_TCA8418,
        .scl_speed_hz = BOARD_I2C_FREQ_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c_bus(), &dev_cfg, &s_dev), TAG, "add dev");

    /* All 8 rows + 10 columns in keypad-matrix mode */
    ESP_RETURN_ON_ERROR(reg_write(REG_KP_GPIO1, 0xFF), TAG, "kp1");
    ESP_RETURN_ON_ERROR(reg_write(REG_KP_GPIO2, 0xFF), TAG, "kp2");
    ESP_RETURN_ON_ERROR(reg_write(REG_KP_GPIO3, 0x03), TAG, "kp3");
    /* Enable key-event FIFO interrupts (flag only; we poll) */
    ESP_RETURN_ON_ERROR(reg_write(REG_CFG, 0x01), TAG, "cfg");

    /* Drain anything queued from before boot */
    uint8_t count = 0;
    if (reg_read(REG_KEY_LCK_EC, &count) == ESP_OK) {
        count &= 0x0F;
        uint8_t dummy;
        while (count--) {
            reg_read(REG_KEY_EVENT_A, &dummy);
        }
    }
    reg_write(REG_INT_STAT, 0x1F);

    s_queue = xQueueCreate(32, sizeof(board_key_event_t));
    ESP_RETURN_ON_FALSE(s_queue, ESP_ERR_NO_MEM, TAG, "queue");

    if (xTaskCreate(keyboard_poll_task, "kbd_poll", 3072, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "TCA8418 keyboard up (polling every %d ms)", POLL_PERIOD_MS);
    return ESP_OK;
}

bool board_keyboard_read(board_key_event_t *event)
{
    if (!s_queue) {
        return false;
    }
    return xQueueReceive(s_queue, event, 0) == pdTRUE;
}
