/* Badge configuration — TEMPLATE.
 *
 * This file does nothing on its own. To use it:
 *
 *     cp main/badge_config_example.h main/badge_config.h
 *     $EDITOR main/badge_config.h
 *     idf.py build flash
 *
 * `main/badge_config.h` is **gitignored**, so your WiFi password stays out of
 * git — this repository is public, and a stray `git commit -a` would otherwise
 * publish it. Never rename this template over the top of the tracked copy, and
 * never `git add -f` your badge_config.h.
 *
 * Everything here is optional. Without a badge_config.h the firmware falls back
 * to the same defaults and simply works unconfigured: no auto-connect, and the
 * WiFi tab still works by hand (Scan -> pick a network -> type the password).
 *
 * Gotcha: the first time you create badge_config.h the build will not notice it
 * — ninja cannot depend on a file that did not exist when it last compiled, so
 * `idf.py build` reuses the old object and your settings appear to be ignored.
 * Force it once with `touch main/wifi_app.c` (or `idf.py fullclean`). Later
 * edits to badge_config.h rebuild normally.
 *
 * Note the settings are compiled in: they end up in the firmware binary in
 * plain text, so treat a flashed badge (and any .bin you share) as holding the
 * password.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

/* --- WiFi auto-connect ---------------------------------------------------
 *
 * SSID of the network to join at boot. Empty string = do not auto-connect.
 * Max 32 characters. The badge joins as a station; it never creates an access
 * point of its own.
 */
#define BADGE_WIFI_SSID ""

/* Password for the network above. Max 63 characters. Use an empty string for
 * an open network. Ignored when BADGE_WIFI_SSID is empty.
 *
 * WPA2/WPA3 personal only — this demo has no support for enterprise networks
 * (the 802.1X ones that ask for a username as well as a password).
 */
#define BADGE_WIFI_PASSWORD ""

/* --- Clock ---------------------------------------------------------------
 *
 * Timezone for the clock on the WiFi tab, in POSIX TZ format. Applied at boot
 * whether or not WiFi is configured, but the clock only starts once SNTP has
 * synced — which needs a network connection, so with no WiFi you never see a
 * time.
 *
 * Note POSIX TZ offsets are inverted: "CET-1" means UTC+1, not UTC-1.
 *
 * The default is Europe/Amsterdam (CET/CEST, EU DST rules), i.e. the WHY2025
 * venue. Other examples:
 *
 *     "CET-1CEST,M3.5.0,M10.5.0/3"    Amsterdam / Berlin / Paris  (default)
 *     "GMT0BST,M3.5.0/1,M10.5.0"      London
 *     "EST5EDT,M3.2.0,M11.1.0"        New York
 *     "UTC0"                          UTC, no daylight saving
 *
 * Empty string = leave TZ unset, which means UTC. A wrong-looking clock is
 * almost always this string, not the NTP sync.
 */
#define BADGE_TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3"

/* NTP server used to set the clock once WiFi is up. */
#define BADGE_NTP_SERVER "pool.ntp.org"
