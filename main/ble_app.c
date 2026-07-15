/* BLE demo tab: passive scan listing advertisers (name / address / RSSI).
 * NimBLE host runs on the P4; HCI is transported to the C6 controller by
 * esp-hosted (vHCI over SDIO).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ble_app.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "lvgl.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "ui.h"

static const char *TAG = "ble_app";

#define MAX_RESULTS 24
#define SCAN_DURATION_MS 8000

typedef struct {
    uint8_t addr[6];
    int8_t rssi;
    char name[24];
} scan_result_t;

static scan_result_t s_results[MAX_RESULTS];
static int s_result_count;

static lv_obj_t *s_status_label;
static lv_obj_t *s_list;
static bool s_host_synced;

static void update_list_ui(void)
{
    lvgl_port_lock(0);
    lv_obj_clean(s_list);
    for (int i = 0; i < s_result_count; i++) {
        char line[64];
        const uint8_t *a = s_results[i].addr;
        snprintf(line, sizeof(line), "%s  %02X:%02X:%02X:%02X:%02X:%02X  %d dBm",
                 s_results[i].name[0] ? s_results[i].name : "(no name)",
                 a[5], a[4], a[3], a[2], a[1], a[0], s_results[i].rssi);
        lv_list_add_text(s_list, line);
    }
    lv_label_set_text_fmt(s_status_label, "Scanning... %d device(s)", s_result_count);
    lvgl_port_unlock();
}

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_DISC: {
            struct ble_hs_adv_fields fields;
            if (ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data) != 0) {
                return 0;
            }
            /* dedupe by address, keep strongest rssi + any name we see */
            int idx = -1;
            for (int i = 0; i < s_result_count; i++) {
                if (memcmp(s_results[i].addr, event->disc.addr.val, 6) == 0) {
                    idx = i;
                    break;
                }
            }
            if (idx < 0) {
                if (s_result_count >= MAX_RESULTS) {
                    return 0;
                }
                idx = s_result_count++;
                memcpy(s_results[idx].addr, event->disc.addr.val, 6);
                s_results[idx].name[0] = '\0';
            }
            s_results[idx].rssi = event->disc.rssi;
            if (fields.name_len > 0) {
                size_t n = fields.name_len < sizeof(s_results[idx].name) - 1
                               ? fields.name_len
                               : sizeof(s_results[idx].name) - 1;
                memcpy(s_results[idx].name, fields.name, n);
                s_results[idx].name[n] = '\0';
            }
            update_list_ui();
            return 0;
        }
        case BLE_GAP_EVENT_DISC_COMPLETE:
            lvgl_port_lock(0);
            lv_label_set_text_fmt(s_status_label, "Scan done: %d device(s)", s_result_count);
            lvgl_port_unlock();
            return 0;
        default:
            return 0;
    }
}

static void scan_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_host_synced) {
        lv_label_set_text(s_status_label, "BLE host not synced with C6 controller");
        return;
    }
    if (ble_gap_disc_active()) {
        return;
    }
    s_result_count = 0;
    struct ble_gap_disc_params params = {
        .passive = 1,
        .itvl = 0,
        .window = 0,
        .filter_duplicates = 0,
    };
    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, SCAN_DURATION_MS, &params, gap_event_cb, NULL);
    lv_label_set_text_fmt(s_status_label, rc == 0 ? "Scanning..." : "scan failed rc=%d", rc);
}

static void on_host_sync(void)
{
    s_host_synced = true;
    ESP_LOGI(TAG, "NimBLE host synced with C6 controller");
    lvgl_port_lock(0);
    lv_label_set_text(s_status_label, "BLE ready — press Scan");
    lvgl_port_unlock();
}

static void on_host_reset(int reason)
{
    s_host_synced = false;
    ESP_LOGW(TAG, "NimBLE host reset, reason %d", reason);
}

static void nimble_host_task(void *param)
{
    (void)param;
    nimble_port_run(); /* returns on nimble_port_stop() */
    nimble_port_freertos_deinit();
}

void ble_app_create_tab(void)
{
    lv_obj_t *parent = ui_add_tab("BLE");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    s_status_label = lv_label_create(parent);
    lv_label_set_text(s_status_label, "Starting NimBLE host...");

    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, LV_SYMBOL_BLUETOOTH " Scan");
    lv_obj_add_event_cb(btn, scan_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), btn);

    s_list = lv_list_create(parent);
    lv_obj_set_size(s_list, LV_PCT(100), 380);
}

void ble_app_start(void)
{
    /* esp-hosted must be up first (wifi_app_start), the vHCI rides on it */
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        lvgl_port_lock(0);
        lv_label_set_text_fmt(s_status_label, "NimBLE init failed: %s", esp_err_to_name(err));
        lvgl_port_unlock();
        return;
    }
    ble_hs_cfg.sync_cb = on_host_sync;
    ble_hs_cfg.reset_cb = on_host_reset;
    nimble_port_freertos_init(nimble_host_task);
}
