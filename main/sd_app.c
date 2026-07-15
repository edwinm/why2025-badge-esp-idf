/* SD card demo tab: mount, card info, directory listing, write/read test.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sd_app.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "sd_app";

#define MOUNT_POINT "/sd"

static lv_obj_t *s_info_label;
static lv_obj_t *s_list_label;

static void refresh_listing(void)
{
    board_sd_info_t info;
    if (board_sdcard_info(&info) != ESP_OK) {
        lv_label_set_text(s_info_label, "No card mounted. Insert a card and press Mount.");
        lv_label_set_text(s_list_label, "");
        return;
    }
    lv_label_set_text_fmt(s_info_label, "Card '%s', %.2f GB, mounted at " MOUNT_POINT,
                          info.name, info.capacity_bytes / (1024.0 * 1024.0 * 1024.0));

    static char listing[1024];
    size_t used = 0;
    DIR *dir = opendir(MOUNT_POINT);
    if (!dir) {
        lv_label_set_text(s_list_label, "opendir failed");
        return;
    }
    struct dirent *entry;
    int count = 0;
    while ((entry = readdir(dir)) != NULL && count < 20) {
        int n = snprintf(listing + used, sizeof(listing) - used, "%s%s\n",
                         entry->d_name, entry->d_type == DT_DIR ? "/" : "");
        if (n < 0 || (size_t)n >= sizeof(listing) - used) {
            break;
        }
        used += n;
        count++;
    }
    closedir(dir);
    if (count == 0) {
        strlcpy(listing, "(empty)", sizeof(listing));
    }
    lv_label_set_text(s_list_label, listing);
}

static void mount_btn_cb(lv_event_t *e)
{
    (void)e;
    esp_err_t err = board_sdcard_mount(MOUNT_POINT);
    if (err == ESP_OK) {
        ui_set_status("SD card mounted");
    } else {
        ui_set_status("SD mount failed: %s", esp_err_to_name(err));
    }
    refresh_listing();
}

static void test_btn_cb(lv_event_t *e)
{
    (void)e;
    const char *path = MOUNT_POINT "/demo_test.txt";
    const char *payload = "WHY2025 badge demo write test";

    FILE *f = fopen(path, "w");
    if (!f) {
        ui_set_status("SD write failed (card mounted?)");
        return;
    }
    fprintf(f, "%s", payload);
    fclose(f);

    char readback[64] = {0};
    f = fopen(path, "r");
    if (f) {
        fgets(readback, sizeof(readback), f);
        fclose(f);
    }
    if (strcmp(readback, payload) == 0) {
        ui_set_status("SD write+readback OK (%s)", path);
        ESP_LOGI(TAG, "write/readback OK");
    } else {
        ui_set_status("SD readback MISMATCH");
        ESP_LOGE(TAG, "readback mismatch: '%s'", readback);
    }
    refresh_listing();
}

void sd_app_create_tab(void)
{
    lv_obj_t *parent = ui_add_tab("SD");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);

    lv_obj_t *mount_btn = lv_button_create(row);
    lv_obj_t *l = lv_label_create(mount_btn);
    lv_label_set_text(l, "Mount");
    lv_obj_add_event_cb(mount_btn, mount_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), mount_btn);

    lv_obj_t *test_btn = lv_button_create(row);
    l = lv_label_create(test_btn);
    lv_label_set_text(l, "Write+read test");
    lv_obj_add_event_cb(test_btn, test_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), test_btn);

    s_info_label = lv_label_create(parent);
    lv_label_set_text(s_info_label, "No card mounted yet.");

    s_list_label = lv_label_create(parent);
    lv_label_set_text(s_list_label, "");

    /* try mounting at startup; harmless if no card */
    if (board_sdcard_mount(MOUNT_POINT) == ESP_OK) {
        refresh_listing();
    }
}
