/* IMX219 register tables, ported from the Linux kernel driver
 * drivers/media/i2c/imx219.c (GPL-2.0; register values are the Sony
 * datasheet/RPi firmware init sequences).
 *
 * The badge camera is an RPi-Camera-v2-style module: 24 MHz oscillator on
 * the module, 2 CSI data lanes, RAW10. Link frequency 456 MHz, pixel rate
 * 182.4 Mpx/s for all modes.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* chip */
#define IMX219_REG_CHIP_ID      0x0000 /* 16-bit, reads 0x0219 */
#define IMX219_CHIP_ID          0x0219
#define IMX219_REG_MODE_SELECT  0x0100
#define IMX219_MODE_STANDBY     0x00
#define IMX219_MODE_STREAMING   0x01
#define IMX219_REG_SW_RESET     0x0103

/* controls */
#define IMX219_REG_ANALOG_GAIN  0x0157 /* code 0..232, gain = 256/(256-code) */
#define IMX219_REG_DGTL_GAIN_H  0x0158 /* 0x0100 = 1x */
#define IMX219_REG_DGTL_GAIN_L  0x0159
#define IMX219_REG_EXPOSURE_H   0x015A /* coarse integration time, lines */
#define IMX219_REG_EXPOSURE_L   0x015B
#define IMX219_REG_ORIENTATION  0x0172 /* bit0 hflip, bit1 vflip */
#define IMX219_REG_TEST_PATTERN 0x0600 /* 16-bit; 2 = color bars */

#define IMX219_EXPOSURE_MIN     4
#define IMX219_EXPOSURE_DEFAULT 0x0640
#define IMX219_EXPOSURE_OFFSET  4      /* max exposure = VTS - 4 */

typedef struct {
    uint16_t reg;
    uint8_t val;
} imx219_reginfo_t;

#define IMX219_REG_DELAY 0xFFFE
#define IMX219_REG_END   0xFFFF

/* Common init: standby, magic access unlock, undocumented registers from the
 * RPi firmware driver, line length, D-PHY auto timing, 24 MHz EXCK, then the
 * 2-lane PLL setup (VT 456 MHz / OP 912 MHz halves) and RAW10 format. */
static const imx219_reginfo_t imx219_init_regs_2lane_raw10[] = {
    {IMX219_REG_MODE_SELECT, 0x00},
    /* access code for regs 0x3000-0x5fff */
    {0x30EB, 0x05}, {0x30EB, 0x0C}, {0x300A, 0xFF}, {0x300B, 0xFF},
    {0x30EB, 0x05}, {0x30EB, 0x09},
    /* undocumented (RPi firmware driver) */
    {0x455E, 0x00}, {0x471E, 0x4B}, {0x4767, 0x0F}, {0x4750, 0x14},
    {0x4540, 0x00}, {0x47B4, 0x14}, {0x4713, 0x30}, {0x478B, 0x10},
    {0x478F, 0x10}, {0x4793, 0x10}, {0x4797, 0x0E}, {0x479B, 0x0E},
    /* line length = 3448 */
    {0x0162, 0x0D}, {0x0163, 0x78},
    /* x/y odd inc = 1 */
    {0x0170, 0x01}, {0x0171, 0x01},
    /* D-PHY auto timing, EXCK = 24 MHz */
    {0x0128, 0x00},
    {0x012A, 0x18}, {0x012B, 0x00},
    /* 2-lane PLL: VTPXCK_DIV=5, VTSYCK_DIV=1, PREPLLCK VT/OP=auto(3),
     * PLL_VT_MPY=57, OPSYCK_DIV=1, PLL_OP_MPY=114 */
    {0x0301, 0x05}, {0x0303, 0x01}, {0x0304, 0x03}, {0x0305, 0x03},
    {0x0306, 0x00}, {0x0307, 0x39}, {0x030B, 0x01}, {0x030C, 0x00},
    {0x030D, 0x72},
    /* CSI 2-lane */
    {0x0114, 0x01},
    /* RAW10: CSI data format 0x0A0A, OPPXCK_DIV=10 */
    {0x018C, 0x0A}, {0x018D, 0x0A}, {0x0309, 0x0A},
    /* defaults for gain/exposure until the IPA takes over */
    {IMX219_REG_ANALOG_GAIN, 0x80},
    {IMX219_REG_EXPOSURE_H, 0x06}, {IMX219_REG_EXPOSURE_L, 0x40},
    {IMX219_REG_END, 0x00},
};

/* 1640x1232: full FOV with 2x2 binning, 30 fps (VTS 0x06E3 = 1763) */
static const imx219_reginfo_t imx219_mode_1640x1232_regs[] = {
    {0x0160, 0x06}, {0x0161, 0xE3}, /* VTS = 1763 */
    {0x0164, 0x00}, {0x0165, 0x00}, /* x start = 0 */
    {0x0166, 0x0C}, {0x0167, 0xCF}, /* x end = 3279 */
    {0x0168, 0x00}, {0x0169, 0x00}, /* y start = 0 */
    {0x016A, 0x09}, {0x016B, 0x9F}, /* y end = 2463 */
    {0x016C, 0x06}, {0x016D, 0x68}, /* x output = 1640 */
    {0x016E, 0x04}, {0x016F, 0xD0}, /* y output = 1232 */
    {0x0174, 0x01}, {0x0175, 0x01}, /* 2x2 binning (normal, 10-bit) */
    {0x0624, 0x06}, {0x0625, 0x68}, /* TP window width */
    {0x0626, 0x04}, {0x0627, 0xD0}, /* TP window height */
    {IMX219_REG_END, 0x00},
};

/* 1920x1080 center crop, no binning, 30 fps (VTS 0x06E3 = 1763) */
static const imx219_reginfo_t imx219_mode_1920x1080_regs[] = {
    {0x0160, 0x06}, {0x0161, 0xE3}, /* VTS = 1763 */
    {0x0164, 0x02}, {0x0165, 0xA8}, /* x start = 680 */
    {0x0166, 0x0A}, {0x0167, 0x27}, /* x end = 2599 */
    {0x0168, 0x02}, {0x0169, 0xB4}, /* y start = 692 */
    {0x016A, 0x06}, {0x016B, 0xEB}, /* y end = 1771 */
    {0x016C, 0x07}, {0x016D, 0x80}, /* x output = 1920 */
    {0x016E, 0x04}, {0x016F, 0x38}, /* y output = 1080 */
    {0x0174, 0x00}, {0x0175, 0x00}, /* no binning */
    {0x0624, 0x07}, {0x0625, 0x80},
    {0x0626, 0x04}, {0x0627, 0x38},
    {IMX219_REG_END, 0x00},
};

#ifdef __cplusplus
}
#endif
