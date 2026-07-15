/* WiFi demo tab. The P4 has no radio: esp_wifi_remote forwards every
 * esp_wifi_* call over the esp-hosted SDIO link to the ESP32-C6.
 *
 * The WIFI_EVENT/IP_EVENT handlers run on the default event loop task
 * ("sys_evt"), whose stack is only CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE
 * (2304 B by default). They must therefore never call LVGL — the widget code
 * overflows that stack. They only update the snapshot below; render_timer_cb
 * draws it from the LVGL task (same split as sensors_app.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "wifi_app.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Optional local settings: copy main/badge_config_example.h to
 * main/badge_config.h (gitignored) and edit it. Absent = the defaults below,
 * i.e. no auto-connect — so a fresh clone still builds and runs. */
#if defined(__has_include)
#  if __has_include("badge_config.h")
#    include "badge_config.h"
#  endif
#endif
#ifndef BADGE_WIFI_SSID
#  define BADGE_WIFI_SSID ""
#endif
#ifndef BADGE_WIFI_PASSWORD
#  define BADGE_WIFI_PASSWORD ""
#endif
#ifndef BADGE_TIMEZONE
#  define BADGE_TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3"
#endif
#ifndef BADGE_NTP_SERVER
#  define BADGE_NTP_SERVER "pool.ntp.org"
#endif

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "lvgl.h"
#include "ui.h"

static const char *TAG = "wifi_app";

#define MAX_APS 16
#define RENDER_PERIOD_MS 200

static lv_obj_t *s_status_label;
static lv_obj_t *s_clock_label;
static lv_obj_t *s_ap_list;
static lv_obj_t *s_password_ta;
static lv_obj_t *s_connect_btn;
static lv_group_t *s_group; /* our tab's group: the AP buttons appear later */
static char s_selected_ssid[33];

/* Shared between the event loop task and the LVGL task, guarded by s_lock. */
static char s_status[128] = "Bringing up C6 radio link...";
static bool s_status_dirty = true;
static char s_ssids[MAX_APS][33];
static int s_ap_count;
static bool s_aps_dirty;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static volatile bool s_connect_requested;
static volatile bool s_wifi_ready;

/* Safe to call from any task: only formats and stores, never touches LVGL. */
static void set_wifi_status(const char *fmt, ...)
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

static void ap_selected_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    const char *ssid = lv_list_get_button_text(s_ap_list, btn);
    strlcpy(s_selected_ssid, ssid, sizeof(s_selected_ssid));
    lv_obj_remove_flag(s_password_ta, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_connect_btn, LV_OBJ_FLAG_HIDDEN);
    set_wifi_status("Selected '%s' — enter password, then Connect", s_selected_ssid);
}

static void render_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    /* static: only ever runs on the LVGL task, keeps ~660 B off its stack */
    static char status[sizeof(s_status)];
    static char ssids[MAX_APS][sizeof(s_ssids[0])];
    bool status_dirty, aps_dirty;
    int count;

    portENTER_CRITICAL(&s_lock);
    status_dirty = s_status_dirty;
    aps_dirty = s_aps_dirty;
    s_status_dirty = false;
    s_aps_dirty = false;
    count = s_ap_count;
    if (status_dirty) {
        strlcpy(status, s_status, sizeof(status));
    }
    if (aps_dirty) {
        memcpy(ssids, s_ssids, sizeof(ssids));
    }
    portEXIT_CRITICAL(&s_lock);

    if (status_dirty) {
        lv_label_set_text(s_status_label, status);
    }

    /* Clock: only meaningful once SNTP has set the wall clock. Before the first
     * sync the RTC sits in 1970, so use the year to tell "synced" from "not". */
    time_t now = time(NULL);
    struct tm tm_local;
    localtime_r(&now, &tm_local);
    if (tm_local.tm_year + 1900 >= 2024) {
        char buf[64];
        strftime(buf, sizeof(buf), "Clock: %Y-%m-%d %H:%M:%S %Z", &tm_local);
        lv_label_set_text(s_clock_label, buf);
    }

    if (!aps_dirty) {
        return;
    }
    lv_obj_clean(s_ap_list);
    for (int i = 0; i < count; i++) {
        lv_obj_t *btn = lv_list_add_button(s_ap_list, LV_SYMBOL_WIFI, ssids[i]);
        lv_obj_add_event_cb(btn, ap_selected_cb, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(s_group, btn);
    }
}

static void scan_done_handler(void)
{
    uint16_t num = MAX_APS;
    /* static: 16 records are far too big for the event task's 2304 B stack */
    static wifi_ap_record_t records[MAX_APS];
    if (esp_wifi_scan_get_ap_records(&num, records) != ESP_OK) {
        set_wifi_status("Scan failed to read results");
        return;
    }

    portENTER_CRITICAL(&s_lock);
    s_ap_count = 0;
    for (uint16_t i = 0; i < num; i++) {
        if (records[i].ssid[0] == '\0') {
            continue;
        }
        strlcpy(s_ssids[s_ap_count], (const char *)records[i].ssid, sizeof(s_ssids[0]));
        s_ap_count++;
    }
    int count = s_ap_count;
    s_aps_dirty = true;
    portEXIT_CRITICAL(&s_lock);

    set_wifi_status("Scan done: %d network(s)", count);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        switch (id) {
            case WIFI_EVENT_SCAN_DONE:
                scan_done_handler();
                break;
            case WIFI_EVENT_STA_CONNECTED:
                set_wifi_status("Associated with '%s', waiting for IP...", s_selected_ssid);
                break;
            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *d = data;
                set_wifi_status("Disconnected (reason %d)%s", d->reason,
                                s_connect_requested ? ", retrying..." : "");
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
        set_wifi_status("Connected: IP " IPSTR " (SNTP syncing)", IP2STR(&event->ip_info.ip));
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

/* Join a network. Shared by the Connect button and the badge_config.h
 * auto-connect, so both take the same retry path on WIFI_EVENT_STA_DISCONNECTED. */
static void wifi_connect_to(const char *ssid, const char *password)
{
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, password, sizeof(cfg.sta.password));
    strlcpy(s_selected_ssid, ssid, sizeof(s_selected_ssid));

    esp_wifi_disconnect();
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) {
        set_wifi_status("set_config failed");
        return;
    }
    s_connect_requested = true;
    esp_wifi_connect();
    set_wifi_status("Connecting to '%s'...", ssid);
}

static void connect_btn_cb(lv_event_t *e)
{
    (void)e;
    wifi_connect_to(s_selected_ssid, lv_textarea_get_text(s_password_ta));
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

    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(BADGE_NTP_SERVER);
    sntp_cfg.start = false;
    esp_netif_sntp_init(&sntp_cfg);
    return ESP_OK;
}

void wifi_app_create_tab(void)
{
    lv_obj_t *parent = ui_add_tab("WiFi");
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    s_group = ui_group();

    s_status_label = lv_label_create(parent);
    lv_label_set_text(s_status_label, s_status);

    /* Shows local time once SNTP has synced; proves BADGE_TIMEZONE is applied. */
    s_clock_label = lv_label_create(parent);
    lv_label_set_text(s_clock_label, "Clock: waiting for SNTP...");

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

    lv_timer_create(render_timer_cb, RENDER_PERIOD_MS, NULL);
}

void wifi_app_start(void)
{
    /* Timezone first: it applies to the clock regardless of whether WiFi comes
     * up, and an empty BADGE_TIMEZONE means "leave TZ alone" (i.e. UTC). */
    if (BADGE_TIMEZONE[0] != '\0') {
        setenv("TZ", BADGE_TIMEZONE, 1);
        tzset();
    }

    esp_err_t err = wifi_stack_init();
    s_wifi_ready = (err == ESP_OK);
    if (s_wifi_ready) {
        lvgl_port_lock(0);
        ui_set_status("WiFi ready (via ESP32-C6)");
        lvgl_port_unlock();

        if (BADGE_WIFI_SSID[0] != '\0') {
            ESP_LOGI(TAG, "auto-connecting to '%s' (from badge_config.h)", BADGE_WIFI_SSID);
            wifi_connect_to(BADGE_WIFI_SSID, BADGE_WIFI_PASSWORD);
        } else {
            set_wifi_status("C6 radio link up — press Scan");
        }
    } else {
        set_wifi_status("WiFi init failed: %s (see README: C6 recovery)", esp_err_to_name(err));
    }
}
