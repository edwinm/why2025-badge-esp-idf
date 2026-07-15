/* WiFi demo tab. The P4 has no radio: esp_wifi_remote forwards every
 * esp_wifi_* call over the esp-hosted SDIO link to the ESP32-C6.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "wifi_app.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "wifi_app";

#define MAX_APS 16

static lv_obj_t *s_status_label;
static lv_obj_t *s_ap_list;
static lv_obj_t *s_password_ta;
static lv_obj_t *s_connect_btn;
static char s_selected_ssid[33];
static bool s_connect_requested;
static bool s_wifi_ready;

static void set_wifi_status(const char *fmt, ...)
{
    static char buf[128];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (s_status_label) {
        lv_label_set_text(s_status_label, buf);
    }
}

static void ap_selected_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    const char *ssid = lv_list_get_button_text(s_ap_list, btn);
    strlcpy(s_selected_ssid, ssid, sizeof(s_selected_ssid));
    lv_obj_remove_flag(s_password_ta, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_connect_btn, LV_OBJ_FLAG_HIDDEN);
    set_wifi_status("Selected '%s' — enter password, then Connect", s_selected_ssid);
}

static void scan_done_handler(void)
{
    uint16_t num = MAX_APS;
    static wifi_ap_record_t records[MAX_APS];
    if (esp_wifi_scan_get_ap_records(&num, records) != ESP_OK) {
        return;
    }

    lvgl_port_lock(0);
    lv_obj_clean(s_ap_list);
    for (uint16_t i = 0; i < num; i++) {
        if (records[i].ssid[0] == '\0') {
            continue;
        }
        lv_obj_t *btn = lv_list_add_button(s_ap_list, LV_SYMBOL_WIFI, (const char *)records[i].ssid);
        lv_obj_add_event_cb(btn, ap_selected_cb, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(ui_group(), btn);
    }
    set_wifi_status("Scan done: %u networks", num);
    lvgl_port_unlock();
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        switch (id) {
            case WIFI_EVENT_SCAN_DONE:
                scan_done_handler();
                break;
            case WIFI_EVENT_STA_CONNECTED:
                lvgl_port_lock(0);
                set_wifi_status("Associated with '%s', waiting for IP...", s_selected_ssid);
                lvgl_port_unlock();
                break;
            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *d = data;
                lvgl_port_lock(0);
                set_wifi_status("Disconnected (reason %d)%s", d->reason,
                                s_connect_requested ? ", retrying..." : "");
                lvgl_port_unlock();
                if (s_connect_requested) {
                    esp_wifi_connect();
                }
                break;
            }
            default:
                break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        s_connect_requested = false;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&event->ip_info.ip));
        lvgl_port_lock(0);
        set_wifi_status("Connected: IP " IPSTR " (SNTP syncing)", IP2STR(&event->ip_info.ip));
        lvgl_port_unlock();
        esp_netif_sntp_start();
    }
}

static void scan_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_wifi_ready) {
        set_wifi_status("WiFi not available (C6 link down)");
        return;
    }
    /* disconnect any session so scan is allowed */
    s_connect_requested = false;
    esp_wifi_disconnect();
    esp_err_t err = esp_wifi_scan_start(NULL, false);
    set_wifi_status(err == ESP_OK ? "Scanning..." : "Scan failed to start");
}

static void connect_btn_cb(lv_event_t *e)
{
    (void)e;
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, s_selected_ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, lv_textarea_get_text(s_password_ta), sizeof(cfg.sta.password));

    esp_wifi_disconnect();
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) {
        set_wifi_status("set_config failed");
        return;
    }
    s_connect_requested = true;
    esp_wifi_connect();
    set_wifi_status("Connecting to '%s'...", s_selected_ssid);
}

static esp_err_t wifi_stack_init(void)
{
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_create_default_wifi_sta();

    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL);

    /* This is where the esp-hosted SDIO transport to the C6 comes up */
    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "wifi init (C6 link?)");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");

    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp_cfg.start = false;
    esp_netif_sntp_init(&sntp_cfg);
    return ESP_OK;
}

void wifi_app_create_tab(void)
{
    lv_obj_t *parent = ui_add_tab("WiFi");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);

    s_status_label = lv_label_create(parent);
    lv_label_set_text(s_status_label, "Bringing up C6 radio link...");

    lv_obj_t *scan_btn = lv_button_create(parent);
    lv_obj_t *l = lv_label_create(scan_btn);
    lv_label_set_text(l, LV_SYMBOL_REFRESH " Scan");
    lv_obj_add_event_cb(scan_btn, scan_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(ui_group(), scan_btn);

    s_ap_list = lv_list_create(parent);
    lv_obj_set_size(s_ap_list, LV_PCT(100), 260);

    s_password_ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(s_password_ta, true);
    lv_textarea_set_placeholder_text(s_password_ta, "password");
    lv_obj_set_width(s_password_ta, LV_PCT(100));
    lv_obj_add_flag(s_password_ta, LV_OBJ_FLAG_HIDDEN);
    lv_group_add_obj(ui_group(), s_password_ta);

    s_connect_btn = lv_button_create(parent);
    l = lv_label_create(s_connect_btn);
    lv_label_set_text(l, "Connect");
    lv_obj_add_event_cb(s_connect_btn, connect_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_connect_btn, LV_OBJ_FLAG_HIDDEN);
    lv_group_add_obj(ui_group(), s_connect_btn);
}

void wifi_app_start(void)
{
    esp_err_t err = wifi_stack_init();
    s_wifi_ready = (err == ESP_OK);
    lvgl_port_lock(0);
    if (s_wifi_ready) {
        set_wifi_status("C6 radio link up — press Scan");
        ui_set_status("WiFi ready (via ESP32-C6)");
    } else {
        set_wifi_status("WiFi init failed: %s (see README: C6 recovery)", esp_err_to_name(err));
    }
    lvgl_port_unlock();
}
