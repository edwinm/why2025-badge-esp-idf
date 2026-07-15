# WHY2025 badge — full-hardware demo (ESP-IDF + LVGL)

A demo application for the [WHY2025 badge](https://wiki.why2025.org/Badge)
that exercises every hardware block from a single LVGL 9 UI: one tab per
peripheral. Built on ESP-IDF 5.5 for the badge's ESP32-P4, with the on-board
ESP32-C6 providing WiFi and BLE via esp-hosted.

| Tab | Hardware | What it does |
|---|---|---|
| About | — | hardware overview + navigation help |
| Keys | TCA8418 keyboard | typing test, badge-symbol key indicators |
| WiFi | ESP32-C6 (esp-hosted) | scan, connect (badge keyboard or `badge_config.h` auto-connect), SNTP clock |
| BLE | ESP32-C6 (NimBLE over vHCI) | scan, list advertisers with name/RSSI |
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

## Configuration (WiFi + timezone)

Optional — the badge works unconfigured. To set it up, copy the template and
edit your copy:

```sh
cp main/badge_config_example.h main/badge_config.h
$EDITOR main/badge_config.h
idf.py build flash
```

`main/badge_config_example.h` is tracked and documents every setting — read it
rather than this section if you just want to fill it in. **`main/badge_config.h`
is gitignored**, which is the point: this repository is public, and your WiFi
password must not end up in it. Don't `git add -f` it.

| Setting | Effect when set | When empty |
|---|---|---|
| `BADGE_WIFI_SSID` | joins this network at boot | no auto-connect; use the WiFi tab by hand |
| `BADGE_WIFI_PASSWORD` | password for the above | open network |
| `BADGE_TIMEZONE` | local time on the WiFi tab clock (POSIX TZ) | UTC |
| `BADGE_NTP_SERVER` | time source | — (defaults to `pool.ntp.org`) |

Without a `badge_config.h`, `wifi_app.c` falls back to the same defaults, so a
fresh clone builds and runs with no setup. The clock on the WiFi tab appears
only once SNTP has synced, which needs a network — so it doubles as the quickest
check that auto-connect worked.

One gotcha, found the hard way: the **first** time you create `badge_config.h`
the build does not notice it — ninja cannot depend on a file that did not exist
when it last compiled, so your settings are silently ignored. Run `touch
main/wifi_app.c` (or `idf.py fullclean`) once after creating it. Later edits
rebuild normally.

The settings are compiled in, so treat a flashed badge — and any `.bin` you hand
out — as carrying the password in plain text.

## Hardware map (ESP32-P4 GPIO)

Sources: badge KiCad files (M2 module + carrier) cross-checked against the
official [BadgeVMS firmware](https://gitlab.com/why2025/team-badge/firmware).

| Function | Pins / details |
|---|---|
| Display | ST7703 720×720, MIPI-DSI 2 lanes @ 1 Gbps, reset **GPIO17** (active high!), **BGR** color order, DSI PHY on internal LDO channel 3 @ 2.5 V |
| I2C0 (shared) | SDA **18**, SCL **20**, 100 kHz — TCA8418 `0x34`, BMI270 `0x69`, BME690 `0x76` (camera SCCB is also on this bus but unusable — see the camera erratum) |
| Keyboard | TCA8418, 8×10 matrix; INT is *not* routed to the P4 → 30 ms FIFO polling |
| microSD | SDMMC slot 0 4-bit: CLK 43, CMD 44, D0-3 39/40/41/42; card power from internal LDO channel 4 |
| Audio | MAX98357A I2S: BCLK **26**, WS **25**, DIN **27**, SD_MODE **24** (schematic net names are rotated one position — these are the electrically verified pins) |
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
- **LoRa (Ai-Thinker Ra-01H, SX1276 @ 868/915 MHz)** — SPI
  (SCK/MISO/MOSI/NSS/RESET/DIO0) to **C6 GPIOs only**; the nets never leave
  `connectivity.kicad_sch`, so the P4 has no path to the radio at all. Using it
  needs custom C6 firmware (see below).

### The C6 firmware is *not* a stock esp-hosted slave

Worth knowing before you consider reflashing it. BadgeVMS builds the slave from
upstream sources (hence the generic-looking `network_adapter.bin` name), but
patches the badge's backlights straight into `app_main()`, before anything else
runs — from
[`connectivity_esp_hosted/slave/main/app_main.c`](https://gitlab.com/why2025/team-badge/firmware/-/blob/main/connectivity_esp_hosted/slave/main/app_main.c):

```c
// added to put display backlight (GPIO_NUM_15) and keyboard backlight (GPIO_NUM_10) PWM on
configure_pwm_timer(LEDC_TIMER_0);
configure_pwm(15, LEDC_CHANNEL_0, LEDC_TIMER_0);
set_pwm_duty_cycle(LEDC_CHANNEL_0, 10);   // display, 10 %
configure_pwm(10, LEDC_CHANNEL_1, LEDC_TIMER_0);
set_pwm_duty_cycle(LEDC_CHANNEL_1, 10);   // keyboard
```

`configure_pwm()` starts each channel at `.duty = 0`, so **a stock esp-hosted
slave leaves both backlights dark** — flashing one onto the C6 gives you a black
screen that no P4-side change can fix. The 25 kHz carrier is deliberate ("Set
well above hearing frequency"), and `set_pwm_duty_cycle()` clamps to
`[0, 10..80] %`. This is also why the panel looks dim: 10 % is the shipped duty.

The upside: it is only ~15 lines, it is GPL-3.0-or-later like this project, and
the slave is buildable from source — so custom C6 firmware (e.g. to reach the
LoRa radio, trading away WiFi/BLE) should fork that tree and **keep this block**
rather than start from scratch. Any such firmware must also stay
protocol-compatible with whatever `espressif/esp_hosted` the host pins, or drop
esp-hosted entirely and talk to the P4 over the C6 UART (P4 GPIO15/16).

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
2.0.17-era esp-hosted slave — specifically **BadgeVMS's build**
(`network_adapter.bin`), *not* a stock upstream one: as above, upstream leaves
the backlights dark, so you would trade a radio fault for a black screen. Two
options: flash the C6 directly over USB (the badge's USB mux can route USB to
the C6), or restore BadgeVMS on the P4 — it auto-flashes its bundled C6
firmware over UART at boot.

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
  new-driver `i2c_master` bus shared by the sensors.
- **Bosch SensorAPI cores vendored** (`components/bmi270`, `components/bme690`,
  BSD-3-Clause) with our own I2C callbacks, for the same shared-bus reason.
  The BMI270 uploads an ~8 KB config blob at init (~1 s at 100 kHz).
- **There is no camera support** — the badge's camera connector is mis-wired
  and no MIPI camera can work on it. See the camera erratum below. The Camera
  tab, the `cam_imx219` sensor driver and the esp_video dependency were removed
  once this was proven on hardware; recover them from git history
  (`git log -- components/cam_imx219`) if a fixed board revision appears.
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
  GPIO4/5 and the vHCI option disappears.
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
- **Never call LVGL from a WiFi/BLE callback.** Those callbacks do not run on
  the LVGL task, and the tasks they *do* run on have stacks far too small for
  LVGL's widget code: the NimBLE GAP callback runs on `nimble_host`
  (`CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE`, 4 kB, and at priority 21 — above
  the LVGL task), and the `WIFI_EVENT`/`IP_EVENT` handlers run on `sys_evt`
  (`CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE`, 2304 B by default). Building a
  list from there overflows the stack and panics; on screen this looks like the
  display **turning a flat colour and the badge rebooting** — the DSI panel
  keeps scanning a framebuffer nobody updates while the P4 resets. Taking
  `lvgl_port_lock()` does *not* make it safe; the lock is not the problem, the
  stack is. `wifi_app.c` and `ble_app.c` therefore only write a snapshot under a
  `portMUX` critical section, and an `lv_timer` renders it on the LVGL task —
  the same split `sensors_app.c` uses for the blocking I²C reads. This also
  keeps the BLE scan from rebuilding the whole list once per advertisement
  packet.
- **LVGL must not use its built-in allocator on this UI** (see
  `CONFIG_LV_USE_CLIB_MALLOC` in `sdkconfig.defaults`). The built-in allocator
  is a fixed static pool of `LV_MEM_SIZE` (64 kB default) that must hold both
  the widgets *and* LVGL's draw layers. Nine tabs of widgets use ~56 % of it,
  and drawing a scrollable list needs a ~27 kB layer chunk that then fails to
  allocate by a few hundred bytes. The failure mode is vicious:
  `lv_draw_layer_alloc_buf()` does not error out, it logs *"Try later"* and
  retries forever, so `lv_timer_handler()` never returns. There is **no crash
  and no reboot** — the UI simply freezes on the last frame it managed to draw
  and input dies, which reads like "my widget doesn't render" rather than an
  out-of-memory bug. The tell is the task WDT reporting `taskLVGL` starving
  `IDLE0` while the PC sits in `lv_tlsf.c` / `draw_buf_malloc`. Note the hang
  needs the widget to be **drawn**, not merely built: the same list built on an
  off-screen tab is harmless, so it can look input-dependent.
  `CONFIG_LV_USE_LOG=y` at WARN is kept on precisely because this class of
  failure is invisible without it.
- **`%f` in `lv_label_set_text_fmt()` needs `CONFIG_LV_USE_CLIB_SPRINTF`**.
  LVGL's built-in printf compiles out every float conversion unless
  `LV_USE_FLOAT` is on (`PRINTF_DISABLE_SUPPORT_FLOAT` in
  `lv_sprintf_builtin.c`), and an unknown conversion silently falls through and
  prints the bare letter — so `"temperature %.1f C"` renders as
  `temperature f C`, and `"x %+.2f g"` as `x f g`. It looks like the *sensor*
  is broken, not the format string. The fix is the CLIB sprintf (IDF builds
  with full newlib formatting; `NEWLIB_NANO_FORMAT` is off), not
  `LV_USE_FLOAT=y` — that would also switch `lv_value_precise_t` to float and
  change LVGL's geometry math.
- **Silicon revision**: badges use ESP32-P4 rev v1.0; binaries built with
  default IDF settings (rev ≥3.1) will not flash (see above).
- `esp_lcd_panel_swap_xy ... not supported` error at boot is cosmetic
  (esp_lvgl_port probes for rotation support; the DSI panel has none).
- `ldo: The voltage value 0 is out of the recommended range` warning during
  SD init is cosmetic (driver sequencing; the LDO comes up fine).
- The keyboard poll starts *after* the C6 reset because GPIO12 resets both.
- The display backlight is fixed at **10 % duty** by the C6 firmware and the P4
  cannot change it — the PWM pin is a C6 GPIO and `BL_PWM` is not routed to the
  P4 at all, so it cannot even be *read* back. That is why the panel looks dim;
  it is not a display fault. Verified in the BadgeVMS slave source, not inferred
  — see "The C6 firmware is *not* a stock esp-hosted slave" above. (The badge
  also has no ambient-light sensor, so brightness is unmeasurable in software.)
- Badge navigation: **circle** = next tab, **square** = previous tab,
  tab/arrows move focus, enter activates. Each tab owns its **own focus group**
  (`ui_group()` returns the group of the tab being built) and `ui_add_tab()`
  focuses the first widget of the visible tab. A single shared group does not
  work: `lv_tabview` switches tabs by *scrolling*, never setting
  `LV_OBJ_FLAG_HIDDEN`, so `lv_group`'s hidden-skip never kicks in and focus
  walks onto widgets of scrolled-away tabs — invisibly, because the tabview
  also clears `LV_OBJ_FLAG_SCROLL_ON_FOCUS`. Also note `lv_tabview_set_active()`
  does **not** send `LV_EVENT_VALUE_CHANGED` (only tab-bar clicks and swipes
  do), so `badge_key_cb()` moves the focus across itself.
- **Camera erratum: `J6` is mis-wired — no MIPI camera can work on this badge
  revision.** Every *signal pair* on the camera connector is transposed with
  respect to the Raspberry Pi CSI pinout, while GND (1, 4, 7, 10) and +3V3 (15)
  — which have no partner to swap with — are correct:

  | Pin | Badge `J6` | RPi camera |
  |---|---|---|
  | 2 / 3 | `CSI.DATA0+` / `CSI.DATA0-` | D0_**N** / D0_**P** |
  | 5 / 6 | `CSI.DATA1+` / `CSI.DATA1-` | D1_**N** / D1_**P** |
  | 8 / 9 | `CSI.CLK+` / `CSI.CLK-` | CK_**N** / CK_**P** |
  | 11 / 12 | `CSI.RESET` / `CSI.STROBE` | CAM_IO0 / CAM_IO1 (XCLR) |
  | 13 / 14 | `I2C.SDA` / `I2C.SCL` | **SCL** / **SDA** |

  Proven on hardware with an official RPi Camera v2 (silkscreen "Camera V2.1",
  IMX219): with the normal pin map the sensor never ACKs at any address on the
  bus; swapping `BOARD_I2C_SDA`/`BOARD_I2C_SCL` in firmware makes it answer at
  `0x10` and report `pid=0x219` — and simultaneously silences the TCA8418,
  BMI270 and BME690, which are wired the normal way round on the *same two
  wires*. That complementary result is the proof. The `+`/`-` net names mean
  what they say: `CSI.DATA0+` was traced through the M2 sheet to the P4's
  `CSI_DATAP0` ball.

  Consequences, neither of which has a software fix:
  - **The CSI lanes cannot be corrected.** Inverted D-PHY P/N breaks low-power
    state signalling, so the receiver never detects start-of-transmission and no
    frame ever arrives (`VIDIOC_DQBUF` blocks forever on frame #0, with the
    sensor otherwise configured and streaming). The P4 exposes no lane-polarity
    inversion — `esp_cam_ctlr_csi.h` has only `byte_swap_en`, which is byte
    ordering, not polarity.
  - **Even the I2C swap is mutually exclusive** with the keyboard/IMU/env
    sensor, since the camera's data line *is* their clock line.

  Only a hardware rework (crossing the three differential pairs and SDA/SCL)
  would make a camera usable. Do not spend time on the ribbon: module, cable and
  orientation were all verified good, and both badges behave identically.

  For the record, `cam_imx219` itself worked: it detected the sensor, negotiated
  `MIPI_2lane_24Minput_RAW10_1640x1232_binned_30fps` and brought up the ISP with
  gain/exposure controls. Only the wiring is at fault.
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
- **WiFi scan and BLE scan, end-to-end**: both list real results on screen,
  driven from the badge keyboard. Serial log clean (0 task-WDT triggers, 0 LVGL
  warnings). Getting here took three separate fixes, each documented as a gotcha
  above: LVGL calls from the radio callbacks' small-stack tasks, the LVGL
  draw-layer OOM hang, and the per-tab focus group.
- Tab navigation + focus from the badge keyboard (circle/square, arrows, enter)
- **Sensors tab live values**: BMI270 accel/gyro and BME690 temp/RH/pressure/gas
  render real numbers and track movement (`z -0.97 g` flat = gravity). Note the
  BME690 reads a few degrees high — its gas-sensor heater warms the die, which
  is normal for this part, not a scaling bug.
- **Audio**: tones/melody audible from the MAX98357A speaker (I²S)
- **Vibration motor**: haptic pulse confirmed by feel
- **microSD**: card mounts and the tab's info / listing / write+readback all
  work — SDHC, 15361 MB, 4-bit bus @ 20 MHz (`Name: CBADS` in the boot log)
- PSRAM 32 MB @ 200 MHz, memory test clean over 9 consecutive boots
- Both panel variants (`v21`, `v25`) build clean

**Not yet verified end-to-end:**

- WiFi **connect** + SNTP (and therefore the clock, and `badge_config.h`
  auto-connect): scanning and AP selection work, but actually joining a network
  has not been run through — neither by hand nor from the config header. The
  unconfigured path is verified: with an empty `BADGE_WIFI_SSID` the badge does
  not auto-connect and behaves exactly as before.
- LED animations: the WS2812 chain initializes cleanly, but the animations have
  not been confirmed by eye.
- Camera: **removed** — the connector is mis-wired (see the camera erratum).
  Proven unusable with a real RPi Camera v2 on two badges.

## Restoring BadgeVMS

Flashing this demo replaces BadgeVMS on the **P4 only** (the C6 is
untouched). To go back:

```sh
git clone https://gitlab.com/why2025/team-badge/firmware.git
cd firmware && idf.py build flash   # needs ESP-IDF 5.5
```

## Licensing

GPL-3.0-or-later (see `LICENSE`). The ST7703 panel init tables and the
keyboard layout are derived from BadgeVMS (GPL-3.0-or-later). Vendored
Bosch SensorAPI cores are BSD-3-Clause; registry-managed components keep
their own licenses.
