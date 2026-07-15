/* Badge keyboard → LVGL keypad input device.
 *
 * The physical-key layout (TCA8418 key number → keycap) is ported from the
 * BadgeVMS firmware (https://gitlab.com/why2025/team-badge/firmware,
 * GPL-3.0-or-later), badgevms/drivers/tca8418.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "keyboard_input.h"

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"

static const char *TAG = "kbd_input";

/* Non-printable keycaps get these sentinels in the map below */
#define K_NONE   0x00
#define K_ESC    0x01
#define K_BSP    0x02
#define K_TAB    0x03
#define K_ENTER  0x04
#define K_LEFT   0x05
#define K_RIGHT  0x06
#define K_UP     0x07
#define K_DOWN   0x08
#define K_LSHIFT 0x09
#define K_RSHIFT 0x0A
#define K_FN     0x0B
#define K_CTRL   0x0C
#define K_GUI    0x0D
#define K_ALT    0x0E
/* Badge symbol keys, reported through the badge-key callback */
#define K_SQUARE   0x10
#define K_TRIANGLE 0x11
#define K_CROSS    0x12
#define K_CIRCLE   0x13
#define K_CLOUD    0x14
#define K_DIAMOND  0x15

typedef struct {
    uint8_t normal;  /* keycap or K_* sentinel */
    char    shifted; /* shifted character, 0 if none */
} keycap_t;

/* Indexed by TCA8418 key number - 1 (1..80) */
static const keycap_t keymap[80] = {
    /* 1-10 */
    {K_ESC, 0},   {K_SQUARE, 0}, {K_TRIANGLE, 0}, {K_CROSS, 0}, {K_CIRCLE, 0},
    {K_CLOUD, 0}, {K_DIAMOND, 0}, {K_BSP, 0},     {'0', ')'},   {'-', '_'},
    /* 11-20 */
    {'`', '~'},   {'1', '!'},    {'2', '@'},      {'3', '#'},   {'4', '$'},
    {'5', '%'},   {'6', '^'},    {'7', '&'},      {'8', '*'},   {'9', '('},
    /* 21-30 */
    {K_TAB, 0},   {'q', 'Q'},    {'w', 'W'},      {'e', 'E'},   {'r', 'R'},
    {'t', 'T'},   {'y', 'Y'},    {'u', 'U'},      {'i', 'I'},   {'o', 'O'},
    /* 31-40 */
    {K_FN, 0},    {'a', 'A'},    {'s', 'S'},      {'d', 'D'},   {'f', 'F'},
    {'g', 'G'},   {'h', 'H'},    {'j', 'J'},      {'k', 'K'},   {'l', 'L'},
    /* 41-50 */
    {K_LSHIFT, 0}, {'z', 'Z'},   {'x', 'X'},      {'c', 'C'},   {'v', 'V'},
    {'b', 'B'},   {'n', 'N'},    {'m', 'M'},      {',', '<'},   {'.', '>'},
    /* 51-60 */
    {K_LEFT, 0},  {K_DOWN, 0},   {K_RIGHT, 0},    {'/', '?'},   {K_UP, 0},
    {K_RSHIFT, 0}, {';', ':'},   {'\'', '"'},     {K_ENTER, 0}, {'=', '+'},
    /* 61-70 */
    {K_CTRL, 0},  {K_GUI, 0},    {K_ALT, 0},      {'\\', '|'},  {' ', ' '},
    {' ', ' '},   {' ', ' '},    {K_ALT, 0},      {'p', 'P'},   {'[', '{'},
    /* 71-80 */
    {K_NONE, 0},  {K_NONE, 0},   {K_NONE, 0},     {K_NONE, 0},  {K_NONE, 0},
    {K_NONE, 0},  {K_NONE, 0},   {K_NONE, 0},     {K_NONE, 0},  {']', '}'},
};

typedef struct {
    uint32_t key;
    bool     pressed;
} lv_key_event_t;

static QueueHandle_t s_lv_queue;
static bool s_shift;
static keyboard_badge_key_cb_t s_badge_cb;
static keyboard_activity_cb_t s_activity_cb;

static void keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    /* Translate pending hardware events first */
    board_key_event_t ev;
    while (board_keyboard_read(&ev)) {
        const keycap_t *cap = &keymap[ev.key - 1];

        if (s_activity_cb) {
            s_activity_cb(ev.key, cap->normal, ev.pressed);
        }

        if (cap->normal == K_LSHIFT || cap->normal == K_RSHIFT) {
            s_shift = ev.pressed;
            continue;
        }

        if (cap->normal >= K_SQUARE && cap->normal <= K_DIAMOND) {
            if (ev.pressed && s_badge_cb) {
                s_badge_cb((keyboard_badge_key_t)(cap->normal - K_SQUARE));
            }
            continue;
        }

        uint32_t lv_key = 0;
        switch (cap->normal) {
            case K_NONE:
            case K_FN:
            case K_CTRL:
            case K_GUI:
            case K_ALT: continue;
            case K_ESC: lv_key = LV_KEY_ESC; break;
            case K_BSP: lv_key = LV_KEY_BACKSPACE; break;
            case K_TAB: lv_key = s_shift ? LV_KEY_PREV : LV_KEY_NEXT; break;
            case K_ENTER: lv_key = LV_KEY_ENTER; break;
            case K_LEFT: lv_key = LV_KEY_LEFT; break;
            case K_RIGHT: lv_key = LV_KEY_RIGHT; break;
            case K_UP: lv_key = LV_KEY_PREV; break;
            case K_DOWN: lv_key = LV_KEY_NEXT; break;
            default: lv_key = (s_shift && cap->shifted) ? (uint32_t)cap->shifted : cap->normal; break;
        }

        lv_key_event_t out = {.key = lv_key, .pressed = ev.pressed};
        xQueueSend(s_lv_queue, &out, 0);
    }

    /* Feed one queued event per read call */
    lv_key_event_t out;
    if (xQueueReceive(s_lv_queue, &out, 0) == pdTRUE) {
        data->key = out.key;
        data->state = out.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        data->continue_reading = uxQueueMessagesWaiting(s_lv_queue) > 0;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

lv_indev_t *keyboard_input_init(void)
{
    esp_err_t err = board_keyboard_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "keyboard init failed: %s", esp_err_to_name(err));
        return NULL;
    }

    s_lv_queue = xQueueCreate(32, sizeof(lv_key_event_t));
    if (!s_lv_queue) {
        return NULL;
    }

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(indev, keypad_read_cb);
    return indev;
}

void keyboard_input_set_badge_key_cb(keyboard_badge_key_cb_t cb)
{
    s_badge_cb = cb;
}

void keyboard_input_set_activity_cb(keyboard_activity_cb_t cb)
{
    s_activity_cb = cb;
}
