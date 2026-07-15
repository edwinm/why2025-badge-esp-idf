/* BLE demo tab: passive scan listing advertisers (name / address / RSSI).
 * NimBLE host runs on the P4; HCI is transported to the C6 controller by
 * esp-hosted (vHCI over SDIO).
 *
 * The GAP callback runs on the "nimble_host" task, which has a 4 kB stack
 * (CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE) and runs at priority 21 — far above
 * the LVGL task. It must therefore never call LVGL: the widget code overflows
 * that stack, and the work would block the host task anyway. Instead it only
 * updates the snapshot below, and render_timer_cb draws it from the LVGL task
 * (same split as sensors_app.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ble_app.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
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
#define RENDER_PERIOD_MS 200

typedef struct {
    uint8_t addr[6];
    int8_t rssi;
    char name[24];
} scan_result_t;

/* Shared between the NimBLE host task and the LVGL task, guarded by s_lock. */
static scan_result_t s_results[MAX_RESULTS];
static int s_result_count;
static char s_status[64] = "Starting NimBLE host...";
static bool s_status_dirty = true;
static bool s_results_dirty;
static bool s_scanning;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static volatile bool s_host_synced; /* written by the host task, read by LVGL */

static lv_obj_t *s_status_label;
static lv_obj_t *s_list;

/* Safe to call from any task: only formats and stores, never touches LVGL. */
static void set_status(const char *fmt, ...)
{
    char buf[sizeof(s_status)];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    portENTER_CRITICAL(&s_lock);
    strlcpy(s_status, buf, sizeof(s_status));
    s_status_dirty = true;
    portEXIT_CRITICAL(&s_lock);
}

static void render_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    /* static: the snapshot is ~800 B and this only ever runs on the LVGL task */
    static scan_result_t snapshot[MAX_RESULTS];
    static char status[sizeof(s_status)];
    bool status_dirty, results_dirty, scanning;
    int count;

    portENTER_CRITICAL(&s_lock);
    status_dirty = s_status_dirty;
    results_dirty = s_results_dirty;
    scanning = s_scanning;
    s_status_dirty = false;
    s_results_dirty = false;
    count = s_result_count;
    if (results_dirty) {
        memcpy(snapshot, s_results, (size_t)count * sizeof(scan_result_t));
    }
    strlcpy(status, s_status, sizeof(status));
    portEXIT_CRITICAL(&s_lock);

    if (status_dirty || (results_dirty && scanning)) {
        if (scanning) {
            lv_label_set_text_fmt(s_status_label, "Scanning... %d device(s)", count);
        } else {
            lv_label_set_text(s_status_label, status);
        }
    }

    if (!results_dirty) {
        return;
    }
    lv_obj_clean(s_list);
    for (int i = 0; i < count; i++) {
        char line[64];
        const uint8_t *a = snapshot[i].addr;
        snprintf(line, sizeof(line), "%s  %02X:%02X:%02X:%02X:%02X:%02X  %d dBm",
                 snapshot[i].name[0] ? snapshot[i].name : "(no name)",
                 a[5], a[4], a[3], a[2], a[1], a[0], snapshot[i].rssi);
        lv_list_add_text(s_list, line);
    }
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
            /* dedupe by address, keep latest rssi + any name we see */
            portENTER_CRITICAL(&s_lock);
            int idx = -1;
            for (int i = 0; i < s_result_count; i++) {
                if (memcmp(s_results[i].addr, event->disc.addr.val, 6) == 0) {
                    idx = i;
                    break;
                }
            }
            if (idx < 0 && s_result_count < MAX_RESULTS) {
                idx = s_result_count++;
                memcpy(s_results[idx].addr, event->disc.addr.val, 6);
                s_results[idx].name[0] = '\0';
            }
            if (idx >= 0) {
                s_results[idx].rssi = event->disc.rssi;
                if (fields.name_len > 0) {
                    size_t n = fields.name_len < sizeof(s_results[idx].name) - 1
                                   ? fields.name_len
                                   : sizeof(s_results[idx].name) - 1;
                    memcpy(s_results[idx].name, fields.name, n);
                    s_results[idx].name[n] = '\0';
                }
                s_results_dirty = true;
            }
            portEXIT_CRITICAL(&s_lock);
            return 0;
        }
        case BLE_GAP_EVENT_DISC_COMPLETE: {
            portENTER_CRITICAL(&s_lock);
            int count = s_result_count;
            s_scanning = false;
            portEXIT_CRITICAL(&s_lock);
            set_status("Scan done: %d device(s)", count);
            return 0;
        }
        default:
            return 0;
    }
}

static void scan_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_host_synced) {
        set_status("BLE host not synced with C6 controller");
        return;
    }
    if (ble_gap_disc_active()) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    s_result_count = 0;
    s_results_dirty = true;
    s_scanning = true;
    portEXIT_CRITICAL(&s_lock);

    struct ble_gap_disc_params params = {
        .passive = 1,
        .itvl = 0,
        .window = 0,
        .filter_duplicates = 0,
    };
    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, SCAN_DURATION_MS, &params, gap_event_cb, NULL);
    if (rc != 0) {
        portENTER_CRITICAL(&s_lock);
        s_scanning = false;
        portEXIT_CRITICAL(&s_lock);
        set_status("scan failed rc=%d", rc);
    }
}

static void on_host_sync(void)
{
    s_host_synced = true;
    ESP_LOGI(TAG, "NimBLE host synced with C6 controller");
    set_status("BLE ready — press Scan");
}

static void on_host_reset(int reason)
{
    s_host_synced = false;
    ESP_LOGW(TAG, "NimBLE host reset, reason %d", reason);
    set_status("BLE controller reset (reason %d)", reason);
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
    lv_label_set_text(s_status_label, s_status);

    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, LV_SYMBOL_BLUETOOTH " Scan");
    lv_obj_add_event_cb(btn, scan_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), btn);

    s_list = lv_list_create(parent);
    lv_obj_set_size(s_list, LV_PCT(100), 380);

    lv_timer_create(render_timer_cb, RENDER_PERIOD_MS, NULL);
}

void ble_app_start(void)
{
    /* esp-hosted must be up first (wifi_app_start), the vHCI rides on it */
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        set_status("NimBLE init failed: %s", esp_err_to_name(err));
        return;
    }
    ble_hs_cfg.sync_cb = on_host_sync;
    ble_hs_cfg.reset_cb = on_host_reset;
    nimble_port_freertos_init(nimble_host_task);
}
