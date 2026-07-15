/* WHY2025 badge — hardware bring-up API and pin map.
 *
 * Pin assignments were extracted from the badge KiCad sources (M2 module +
 * carrier board) and cross-checked against the official BadgeVMS firmware.
 * See README.md for the full hardware table and the list of pins that must
 * not be touched (C6 control lines, USB mux).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_lcd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --- Pin map (ESP32-P4 GPIO numbers) ------------------------------------ */

/* Main I2C bus, shared by TCA8418 (0x34), BMI270 (0x69), BME690 (0x76) and
 * the camera SCCB (IMX219, 0x10). */
#define BOARD_I2C_SDA        18
#define BOARD_I2C_SCL        20
#define BOARD_I2C_FREQ_HZ    100000

#define BOARD_I2C_ADDR_TCA8418  0x34
#define BOARD_I2C_ADDR_BMI270   0x69
#define BOARD_I2C_ADDR_BME690   0x76
#define BOARD_I2C_ADDR_IMX219   0x10

/* Display: 720x720 ST7703, MIPI-DSI 2 lanes @ 1 Gbps. Reset is active HIGH.
 * The backlight is NOT controllable from the P4 — the ESP32-C6 enables it
 * at its own boot (LEDC PWM on C6 GPIO15). */
#define BOARD_LCD_H_RES      720
#define BOARD_LCD_V_RES      720
#define BOARD_LCD_GPIO_RST   17

/* Camera (MIPI-CSI 2 lanes) control pins */
#define BOARD_CAM_GPIO_RESET  4
#define BOARD_CAM_GPIO_STROBE 6

/* SD card: SDMMC slot 0, 4-bit, powered from on-chip LDO channel 4 */
#define BOARD_SD_GPIO_CLK    43
#define BOARD_SD_GPIO_CMD    44
#define BOARD_SD_GPIO_D0     39
#define BOARD_SD_GPIO_D1     40
#define BOARD_SD_GPIO_D2     41
#define BOARD_SD_GPIO_D3     42
#define BOARD_SD_LDO_CHAN    4

/* Audio: MAX98357A mono class-D amp on I2S. The schematic net names are
 * rotated one position; these are the electrically verified assignments. */
#define BOARD_I2S_GPIO_BCLK  26
#define BOARD_I2S_GPIO_WS    25
#define BOARD_I2S_GPIO_DOUT  27
#define BOARD_I2S_GPIO_SDMODE 24 /* high = amp enabled (also sets gain) */

/* WS2812B chain: 6 LEDs on the carrier + 4 on the front panel */
#define BOARD_LED_GPIO       10
#define BOARD_LED_COUNT      10

/* Vibration motor via transistor, PWM-able */
#define BOARD_VIBRA_GPIO     8

/* Reserved pins — never drive these:
 *  GPIO2  USB mux select
 *  GPIO12 C6 EN (shared with TCA8418 reset; must stay high)
 *  GPIO13 C6 boot strap / esp-hosted slave reset
 *  GPIO15/16 UART to the C6 (C6 flashing)
 *  GPIO28-33 SDIO to the C6 (owned by esp-hosted)
 */

/* --- ESP32-C6 co-processor ------------------------------------------------ */

/* Hard-reset the C6 (EN low pulse). Call once, early: it makes the
 * esp-hosted handshake deterministic and also resets the TCA8418 (shared
 * reset line) — so always call it BEFORE board_keyboard_init(). */
esp_err_t board_c6_reset(void);

/* --- I2C ----------------------------------------------------------------- */

/* Create (once) and return the shared I2C master bus. */
esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
/* Probe for a device, true when it ACKs. */
bool board_i2c_probe(uint8_t addr);

/* --- Display ------------------------------------------------------------- */

/* Powers the DSI PHY, creates the DSI bus and the ST7703 panel (variant
 * selected via CONFIG_BADGE_SCREEN_TYPE_*), performs reset + init.
 * Returns the DBI io handle and the DPI panel handle for LVGL. */
esp_err_t board_display_init(esp_lcd_panel_io_handle_t *out_io, esp_lcd_panel_handle_t *out_panel);

/* --- Keyboard ------------------------------------------------------------ */

typedef struct {
    uint8_t key;     /* TCA8418 key number 1..80 (row*10+col+1) */
    bool    pressed; /* true = down, false = up */
} board_key_event_t;

/* Configures the TCA8418 (8x10 matrix) and starts a poll task (the INT line
 * is not routed to the P4). */
esp_err_t board_keyboard_init(void);
/* Non-blocking; true when an event was dequeued. */
bool board_keyboard_read(board_key_event_t *event);

/* --- SD card ------------------------------------------------------------- */

typedef struct {
    char     name[8];
    uint64_t capacity_bytes;
    bool     mounted;
} board_sd_info_t;

esp_err_t board_sdcard_mount(const char *mount_point);
esp_err_t board_sdcard_unmount(void);
esp_err_t board_sdcard_info(board_sd_info_t *info);

/* --- Audio --------------------------------------------------------------- */

/* 16-bit mono I2S output at the given sample rate. */
esp_err_t board_audio_init(uint32_t sample_rate_hz);
/* Blocking write of signed 16-bit mono samples. */
esp_err_t board_audio_write(const int16_t *samples, size_t count);
void board_audio_set_enabled(bool enabled); /* SD_MODE pin */

/* --- LEDs ---------------------------------------------------------------- */

esp_err_t board_leds_init(void);
esp_err_t board_leds_set(uint32_t index, uint8_t r, uint8_t g, uint8_t b);
esp_err_t board_leds_refresh(void);
esp_err_t board_leds_clear(void);

/* --- Sensors (BMI270 IMU + BME690 environmental) ------------------------- */

/* Initializes both sensors; OK if at least one came up (check reads). */
esp_err_t board_sensors_init(void);
/* Accel in g, gyro in deg/s (x, y, z). */
esp_err_t board_imu_read(float accel_g[3], float gyro_dps[3]);
/* Blocking ~250 ms (forced-mode measurement incl. gas heater). */
esp_err_t board_env_read(float *temp_c, float *hum_pct, float *press_hpa, float *gas_kohm);

/* --- Vibration motor ----------------------------------------------------- */

esp_err_t board_vibra_init(void);
/* strength 0..100 (%) */
esp_err_t board_vibra_set(uint8_t strength);

#ifdef __cplusplus
}
#endif
