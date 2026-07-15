/* microSD over SDMMC slot 0, 4-bit; card power from on-chip LDO channel 4.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "board.h"

#include <string.h>

#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

static const char *TAG = "board_sd";

static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr;
static char s_mount_point[32];

esp_err_t board_sdcard_mount(const char *mount_point)
{
    if (s_card) {
        return ESP_OK;
    }

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;

    if (!s_pwr) {
        sd_pwr_ctrl_ldo_config_t ldo_cfg = {
            .ldo_chan_id = BOARD_SD_LDO_CHAN,
        };
        ESP_RETURN_ON_ERROR(sd_pwr_ctrl_new_on_chip_ldo(&ldo_cfg, &s_pwr), TAG, "ldo");
    }
    host.pwr_ctrl_handle = s_pwr;

    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 4;
    slot_config.clk = BOARD_SD_GPIO_CLK;
    slot_config.cmd = BOARD_SD_GPIO_CMD;
    slot_config.d0 = BOARD_SD_GPIO_D0;
    slot_config.d1 = BOARD_SD_GPIO_D1;
    slot_config.d2 = BOARD_SD_GPIO_D2;
    slot_config.d3 = BOARD_SD_GPIO_D3;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };

    esp_err_t err = esp_vfs_fat_sdmmc_mount(mount_point, &host, &slot_config, &mount_config, &s_card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mount failed: %s (no card inserted?)", esp_err_to_name(err));
        return err;
    }
    strlcpy(s_mount_point, mount_point, sizeof(s_mount_point));
    sdmmc_card_print_info(stdout, s_card);
    return ESP_OK;
}

esp_err_t board_sdcard_unmount(void)
{
    if (!s_card) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = esp_vfs_fat_sdcard_unmount(s_mount_point, s_card);
    s_card = NULL;
    return err;
}

esp_err_t board_sdcard_info(board_sd_info_t *info)
{
    memset(info, 0, sizeof(*info));
    if (!s_card) {
        return ESP_ERR_INVALID_STATE;
    }
    info->mounted = true;
    strlcpy(info->name, s_card->cid.name, sizeof(info->name));
    info->capacity_bytes = (uint64_t)s_card->csd.capacity * s_card->csd.sector_size;
    return ESP_OK;
}
