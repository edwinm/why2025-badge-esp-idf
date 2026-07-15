# WHY2025 badge — full-hardware demo (ESP-IDF + LVGL)

A demo application for the [WHY2025 badge](https://wiki.why2025.org/Badge)
that exercises every hardware block from a single LVGL 9 UI: one tab per
peripheral. Built on ESP-IDF 5.5 for the badge's ESP32-P4, with the on-board
ESP32-C6 providing WiFi and BLE via esp-hosted.

| Tab | Hardware | What it does |
|---|---|---|
| About | — | hardware overview + navigation help |
| Keys | TCA8418 keyboard | typing test, badge-symbol key indicators |
| WiFi | ESP32-C6 (esp-hosted) | scan, connect (password via badge keyboard), SNTP |
| BLE | ESP32-C6 (NimBLE over vHCI) | scan, list advertisers with name/RSSI |
| Camera | IMX219 (MIPI-CSI) | live viewfinder, JPEG snapshot to SD |
| SD | microSD (SDMMC) | card info, listing, write+readback test |
| Audio | MAX98357A (I2S) | tones/melody, volume |
| Sensors | BMI270 + BME690 | live IMU values + bubble level, temp/RH/pressure/gas |
| LED+Vib | 10× WS2812, motor | LED animations, haptic pulse with strength |

## Building and flashing

Requires **ESP-IDF v5.5.x** (tested with v5.5.4 — see version rationale
below). Install per the
[Espressif guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32p4/get-started/index.html),
then:

```sh
idf.py build            # badge v2.1 (BONO panel) — default
idf.py flash monitor    # port is auto-detected
```

For a **badge v2.5** (blue-bezel "MOUNTAIN" panel):

```sh
rm -f sdkconfig && idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v25" build
```

Delete `sdkconfig` when switching variants — defaults are only applied when
it is regenerated (`fullclean` does not remove it). All dependencies come from the ESP Component
Registry (`dependencies.lock` is committed for reproducible builds).

### Which panel variant do I have?

Two 720×720 ST7703 panels shipped on WHY2025 badges with different init
sequences and DPI clocks. Black bezel = BONO (badge v2.1, 47 MHz), blue
bezel = MOUNTAIN (badge v2.5, 58 MHz). A wrong choice shows a shifted,
garbled, or blank image — rebuild with the other variant.

## Hardware map (ESP32-P4 GPIO)

Sources: badge KiCad files (M2 module + carrier) cross-checked against the
official [BadgeVMS firmware](https://gitlab.com/why2025/team-badge/firmware).

| Function | Pins / details |
|---|---|
| Display | ST7703 720×720, MIPI-DSI 2 lanes @ 1 Gbps, reset **GPIO17** (active high!), **BGR** color order, DSI PHY on internal LDO channel 3 @ 2.5 V |
| I2C0 (shared) | SDA **18**, SCL **20**, 100 kHz — TCA8418 `0x34`, BMI270 `0x69`, BME690 `0x76`, IMX219 SCCB `0x10` |
| Keyboard | TCA8418, 8×10 matrix; INT is *not* routed to the P4 → 30 ms FIFO polling |
| microSD | SDMMC slot 0 4-bit: CLK 43, CMD 44, D0-3 39/40/41/42; card power from internal LDO channel 4 |
| Audio | MAX98357A I2S: BCLK **26**, WS **25**, DIN **27**, SD_MODE **24** (schematic net names are rotated one position — these are the electrically verified pins) |
| Camera | MIPI-CSI 2 lanes; reset (XCLR) **GPIO4**, strobe GPIO6; module supplies its own 24 MHz clock |
| LEDs | 10× WS2812B chained on **GPIO10** (6 carrier + 4 front panel), RMT driver |
| Vibration motor | **GPIO8**, LEDC PWM @ 20 kHz |
| C6 link (esp-hosted) | SDIO: CLK 32, CMD 33, D0 28, D1 31, D2 30, D3 29 |
| C6 control | EN **GPIO12** (shared with TCA8418 reset!), boot strap GPIO13, UART P4-RX 15 / P4-TX 16 (C6 flashing only) |
| Reserved — do not drive | GPIO2 (USB mux select), GPIO12/13/15/16 (C6), GPIO28-33 (SDIO) |

The P4 module is an **ESP32-P4NRW32** (silicon rev **v1.0**, 32 MB in-package
PSRAM) with 16 MB flash. `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` +
`CONFIG_ESP32P4_REV_MIN_100=y` are required — IDF 5.5 defaults to rev ≥3.1
silicon and the bootloader will refuse to run otherwise.

## Relationship with the ESP32-C6 (important!)

The P4 has no radio. WiFi/BLE go over SDIO to the ESP32-C6, which must be
running an **esp-hosted slave, protocol 2.0.17** — exactly what the badge
ships with as part of BadgeVMS. This project therefore **pins
`espressif/esp_hosted` to 2.0.17** and never touches the C6 flash.

The C6 also owns things the P4 cannot control:

- **Display + keyboard backlights** (LEDC PWM on C6 GPIO15/GPIO10, fixed
  duty at C6 boot). If the screen stays dark, the C6 isn't running — not a
  display bug.
- **LoRa (RA-01H)** — wired to C6 GPIOs only. Not reachable from this demo
  (would need custom C6 firmware).

At boot the app **hard-resets the C6** (EN low pulse on GPIO12): without
this, the esp-hosted handshake is unreliable because the slave can be stuck
in a stale session (BadgeVMS achieves the same as a side effect of its C6
firmware-update check). Note the esp-hosted "slave reset" Kconfig points at
GPIO13, which is actually the C6 *boot strap*, not a reset — kept for
config-compatibility with BadgeVMS, but the real reset is GPIO12.

Because GPIO12 also resets the TCA8418, the C6 reset happens **before**
keyboard init (see `app_main.c` ordering).

### C6 recovery

If the handshake fails persistently ("Not able to connect with ESP-Hosted
slave device" in the monitor), the C6 firmware needs reflashing with a
2.0.17-era esp-hosted slave, e.g. the one built by the BadgeVMS project
(`network_adapter.bin`). Two options: flash the C6 directly over USB (the
badge's USB mux can route USB to the C6), or restore BadgeVMS on the P4 —
it auto-flashes its bundled C6 firmware over UART at boot.

## Driver / design decisions

- **`components/esp_lcd_st7703` is a vendored, patched copy** of Espressif's
  registry component (Apache-2.0), *not* a registry dependency. **This is
  required to get any picture at all** — see the black-screen gotcha below.
  It carries **custom init tables + DPI timings ported from BadgeVMS**, since
  the component's generic defaults match neither badge panel. The panel is
  BGR-ordered ("backwards" wiring); handled at the esp_lcd level, not in LVGL.
- **Own minimal TCA8418 driver** (`components/board/board_keyboard.c`)
  instead of the `atanisoft/esp_tca8418` registry component: that component
  creates its own legacy-driver I2C bus, which cannot coexist with the
  new-driver `i2c_master` bus shared by the sensors and the camera SCCB.
- **Bosch SensorAPI cores vendored** (`components/bmi270`, `components/bme690`,
  BSD-3-Clause) with our own I2C callbacks, for the same shared-bus reason.
  The BMI270 uploads an ~8 KB config blob at init (~1 s at 100 kHz).
- **`components/cam_imx219`** — a from-scratch `esp_cam_sensor` driver for
  the Sony IMX219 (RPi Camera v2 class modules): upstream esp_cam_sensor has
  no IMX219 support. Register sequences ported from the Linux kernel driver;
  modes: 1640×1232 2×2-binned @30fps (default, full FOV) and 1920×1080 crop
  @30fps, RAW10 2-lane. Auto exposure/white balance run in esp_video's ISP
  pipeline controller using `cfg/imx219_default.json` (adapted from the
  OV5647 tuning; regenerate the gain map with
  `python3 tools/gen_gain_map.py > private_include/imx219_gain_map.h`).
- Camera pipeline: esp_video **V4L2** capture → P4 ISP (RAW10→RGB565) →
  **PPA** center-crop + scale → LVGL canvas. Snapshot = hardware **JPEG**
  encoder → `/sd/DCIM/IMG_xxxx.JPG`.
- **Display rotation is done by the PPA, not the panel or the CPU.** The
  panel's scan orientation is 90° off from the badge's "up". The panel
  **ignores MADCTL (0x36) in DSI video mode** — MV/MX/MY have no effect on the
  scanned-out image (tested), and `esp_lcd_st7703` implements no `swap_xy`
  (`esp_lcd_panel_swap_xy ... not supported` at boot). So the rotation is done
  host-side by the **PPA hardware accelerator** via
  `CONFIG_LVGL_PORT_ENABLE_PPA` + `flags.sw_rotate` (despite the name, that
  uses PPA, not the CPU) and `lv_display_set_rotation(disp, ..._90)`.
  Consequence: rotation is incompatible with `direct_mode`/`avoid_tearing`
  (those bind LVGL directly to the panel framebuffers, which cannot be
  rotated), hence the quarter-screen partial draw buffers in PSRAM.
- **CONFIG_LCD_DSI_ISR_IRAM_SAFE must stay off** — it requires panel event
  callbacks in IRAM, which esp_lvgl_port's are not; with it on, callback
  registration fails and LVGL flush never completes.
- BLE = NimBLE host on the P4 with **vHCI over esp-hosted**; NimBLE's
  default UART HCI transport must be disabled
  (`# CONFIG_BT_NIMBLE_TRANSPORT_UART is not set`) or it silently grabs
  GPIO4/5 (GPIO4 is the camera reset!) and the vHCI option disappears.
- ESP-IDF pinned to **5.5.x**, not 6.x: the compatibility anchor is the
  esp-hosted 2.0.17 slave already on the badge's C6.

## Gotchas / known quirks

- **Never let the ST7703 driver read the panel ID — it causes a permanently
  black screen.** Upstream `esp_lcd_st7703` >= 1.0.4 does an
  `esp_lcd_panel_io_rx_param(io, 0x04, ...)` during `panel_init()`. A DSI read
  requires a low-power bus turnaround, and on the WHY2025 panels that leaves
  the link unable to ever start the **high-speed video stream**. The failure is
  deeply misleading: the ID read *succeeds* (logs a plausible `LCD ID:
  38 21 1F`), every init command is ACKed, `draw_bitmap` returns `ESP_OK`, the
  backlight is on — and nothing is ever scanned out. Even the DSI bridge's own
  hardware test pattern (`esp_lcd_dpi_panel_set_pattern()`, which bypasses the
  framebuffer and DMA entirely) stays invisible, which is the tell that the
  problem is the link and not your drawing code. This is why the component is
  vendored here with the read removed; do not "upgrade" it back to the
  registry version. (BadgeVMS carries the same patch.)
  Useful bisect trick if the screen is ever black again:
  `esp_lcd_dpi_panel_set_pattern()` splits "link/PHY dead" from
  "framebuffer/LVGL bug" in one boot.
- **Silicon revision**: badges use ESP32-P4 rev v1.0; binaries built with
  default IDF settings (rev ≥3.1) will not flash (see above).
- `esp_lcd_panel_swap_xy ... not supported` error at boot is cosmetic
  (esp_lvgl_port probes for rotation support; the DSI panel has none).
- `ldo: The voltage value 0 is out of the recommended range` warning during
  SD init is cosmetic (driver sequencing; the LDO comes up fine).
- The keyboard poll starts *after* the C6 reset because GPIO12 resets both.
- The display backlight brightness is fixed by the C6 firmware (~10 % duty);
  the P4 cannot change it.
- Badge navigation: **circle** = next tab, **square** = previous tab,
  tab/arrows move focus, enter activates.
- Camera must be an IMX219 module (e.g. Raspberry Pi Camera v2). If none is
  connected the Camera tab reports it and everything else keeps working.
- **Diagnosing the keyboard**: the Keys tab prints the raw TCA8418 key number
  for every event. A key that shows *nothing at all* never reached the
  controller — that is wiring/ribbon (the keyboard is a separate board on a
  connector), not the keymap. A key that shows up with the wrong character is
  a keymap bug. The same raw events go to the serial log at DEBUG level
  (`esp_log_level_set("board_kbd", ESP_LOG_DEBUG)`). Matrix positions 71-79
  are genuinely unused on this keyboard and never report.

## Verification status

Verified on hardware (badge v2.1, BONO panel), via serial log and on-screen:

- Display (720×720, correct orientation), LVGL UI, PPA rotation
- I²C bus scan: TCA8418 `0x34`, BMI270 `0x69`, BME690 `0x76` all respond
- esp-hosted SDIO link to the C6 (`Received INIT event`, capabilities `0xd`)
- NimBLE host syncs with the C6 controller over vHCI (`NimBLE host synced`)
- BMI270 + BME690 init OK, WS2812 + vibration motor + I²S audio init OK
- PSRAM 32 MB @ 200 MHz, memory test clean over 9 consecutive boots
- Both panel variants (`v21`, `v25`) build clean

**Not yet verified end-to-end** (needs a working keyboard to drive the UI, and
hardware that wasn't attached):

- WiFi scan/connect and BLE scan *results* (the links come up, but the buttons
  could not be activated — the badge keyboard is partially unresponsive, which
  looks like a ribbon/seating issue on this unit)
- Audio tones, LED animations, vibration pulse, live sensor readouts
  (initialize cleanly; not confirmed by ear/eye)
- Camera viewfinder + JPEG snapshot: **no IMX219 module was attached**, so the
  `cam_imx219` driver is unproven on real silicon. The sensor does not ACK on
  I²C `0x10` without a module, and the tab degrades gracefully.
- SD card: no card was inserted, so mount/read/write is unproven.

## Restoring BadgeVMS

Flashing this demo replaces BadgeVMS on the **P4 only** (the C6 is
untouched). To go back:

```sh
git clone https://gitlab.com/why2025/team-badge/firmware.git
cd firmware && idf.py build flash   # needs ESP-IDF 5.5
```

## Licensing

GPL-3.0-or-later (see `LICENSE`). The ST7703 panel init tables and the
keyboard layout are derived from BadgeVMS (GPL-3.0-or-later); the IMX219
register sequences derive from the Linux kernel driver (GPL-2.0). Vendored
Bosch SensorAPI cores are BSD-3-Clause; registry-managed components keep
their own licenses.
