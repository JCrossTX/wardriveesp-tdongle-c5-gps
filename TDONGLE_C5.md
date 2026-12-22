# WardriveESP 1.7.12: LilyGO T-Dongle C5 support (screen, LED, button)

Changes to the 1.7.12 source zip from rocketgod.dev/WardriveESP. Take it whole, in part, or rewrite it however
suits the codebase. It's MIT like the rest.

**Status: still testing.** It runs on T-Dongle C5s with both chip revisions (ESP32-C5 rev 1.2 and rev 1.0). The
screen, the LED and the button all work, and the dongles link and scan with Wardrive Go. The merged image has been
flashed with a full erase, as the web flasher does, and boots with default settings. I'm still running longer drives
and watching memory (see "Memory" below).

## What it does

- **Screen** (0.96" ST7735S, 160x80, landscape): a new `tiny_*` layout set in `lcd_draw.c`, chosen when the panel is
  under 100 px tall. It covers every branch of `lcd_draw_strip`:
  - splash, dashboard, alerts, the toy alert, OTA progress, SD sending and SD sent;
  - the dashboard reads top to bottom. The header names the link (`PHONE LINKED`, `USB LINKED`, `SAVING TO SD`,
    `NO GPS FIX`, `NOT LINKED`), never the scan, so a Bluetooth link isn't mistaken for a Bluetooth scan. The middle
    has the big count (`IN RANGE` APs, `BT DEVICES` during a Bluetooth scan, `SAVED` while saving to the card) and
    `APS SENT` / `APS SEEN` with `N CAPTURED`. The bottom line names the mode in words (`WI-FI SCAN`, `CAPTURE`,
    `BLUETOOTH SCAN`, `WI-FI RADAR`) with `CH <n> <band>`, above a slim per-channel activity strip;
  - a `DETAILS` page (linked to, session APs, captured, uptime or SD runs), reached by `page` like the S3 3.5's
    swipe pages.
  - `tools/lcd_preview.c` renders 160x80 too. See `docs/screens-160x80.png`.
- **LED** (one APA102): the existing `led_task` effects engine. `led_show` gains an APA102 output that bit-bangs one
  frame, with the 5-bit global brightness carrying the coarse level, and only when the color changes. Reports
  `led=ring1`, so the app's `led alert ...` patterns and colors play on it the way they do on the Biscuit Pro.
  `s_led_alert_only` keeps it dark otherwise: no idle breath and no link swirl (the screen shows `LINKED`).
- **Button** (BOOT, GPIO 28), polled and debounced by the LED task each frame (no task of its own). It reuses
  `on_touch`:
  - tap: wake from stealth, else dismiss the alert, else the other page;
  - double tap: `led bright` (alert brightness) steps 10, 25, 50, 100 (saved);
  - hold 1 s: stealth on/off (saved).
- **GPS** on the Qwiic port, UART or I2C, found by itself (see "GPS" below). Wardrive Go gets its position over the
  link the dongle already has, USB or Bluetooth.
- **TF slot: not used.** `sdrun_init` isn't called: a card's writer task would take memory (see "Memory" below), and
  until the Qwiic GPS there was no position for an offline run. The slot's select (23) is still held idle on the shared
  bus.

## GPS

Plug a GPS module into the Qwiic port (the 4-pin JST-SH connector). There is nothing to set: the dongle finds the
module at boot or whenever it is plugged in, and finds it again after it was unplugged.

| Connector pin | Signal | UART module | Qwiic / STEMMA QT (I2C) module |
|---|---|---|---|
| 1 | GND | GND | GND |
| 2 | 3.3 V | VCC (must take 3.3 V) | 3.3 V |
| 3 | GPIO 11 | RX (may stay unconnected) | SDA |
| 4 | GPIO 12 | TX | SCL |

- **UART modules:** any that send NMEA, at 4800, 9600, 19200, 38400, 57600, 115200, 230400, 256000 or 460800 baud.
  If the module's TX ended up on GPIO 11 instead, that works too. The dongle only listens, it never sends to the module.
  **Many have the same plug with their pins in another order**, so a plain Qwiic cable can put power on the wrong ones:
  go by the module's own pinout, not by the plug.
- **I2C modules:** u-blox at 0x42 (with NMEA on I2C on, its default), MediaTek at 0x10 (PA1010D, XA1110, L76-L) and the
  Quectel LC76G at 0x50/0x54/0x58. The board has no I2C pull-ups of its own; Qwiic modules bring theirs.
- **How it looks for one:** it listens on both wires first (about 5 s), because a UART module drives its wire and an I2C
  clock must not pull against it. Only when both are silent does it try I2C. On an empty port it looks again every 5 s.
  A module at 9600 baud is found within a second, an I2C one in 5 to 10 s, one at another baud rate in up to 22 s.
- **Not for other Qwiic devices:** leave out boards with a memory chip (EEPROM) at I2C address 0x50. An LC76G's first
  command is a write to that address, and a single-bank memory chip there can't be told apart from an LC76G, so the
  command would land in its memory.

**DL18Z6A** (Dalang, AT6558R chip, UART, 9600 baud as it comes). Two versions of its specification exist, with VCC and GND
the other way round:

| Pin of the module | V1.1 board | V1.0 board (specification of 2024.05.24) |
|---|---|---|
| next to the PPS/POWER LEDs | **GND** | **VCC** |
| second | TXD | TXD |
| third | RXD | RXD |
| next to the round battery | **VCC** | **GND** |

GND goes to the dongle's GND (black in a Qwiic cable), VCC to 3.3 V (red), TXD to GPIO 12 (yellow), RXD to GPIO 11 (blue)
or nowhere. A plain Qwiic cable fits neither version. The version is printed next to the battery.

The V1.1 column is confirmed on a real board: wired like that the dongle powers up, and with VCC and GND swapped it shorts
the dongle's supply. The V1.0 column is only what the 2024 specification says (it pictures a V1.0 board). On any board but
a V1.1, check before the first power-up: with nothing plugged in, the pin with continuity to the metal shield should be
GND.

**What the app gets.** The position goes to Wardrive Go inside the WardriveESP protocol, as a `WD:GPS` line a second
([PROTOCOL.md](PROTOCOL.md) "GPS"), over Bluetooth or the USB session, whichever is linked. It is never given to Android
as a location: no mock location provider, no NMEA serial port, nothing another app on the phone can see.

**When the app uses it:** Android's own location comes first. Wardrive Go 3.2.95 takes the dongle's position only when
Android hasn't given it one for 30 s, or none since the app was started, and goes back to Android's as soon as there is
one. The firmware can't change that. To make the dongle the only source, link it once first, then turn off Android's
Location switch and restart the app; leave the app its location permission, as it doesn't start scanning by itself
without it. Other apps have no location while the switch is off.

**Location has to be on for the first Bluetooth link.** Android gives this app no Bluetooth search results while the
switch is off, so a dongle it has never linked to over Bluetooth on that device isn't found. A USB link doesn't count.
After one Bluetooth link the app remembers the dongle and links to it directly, with the switch on or off.

**Raspberry Pi with Tesla Android:**

1. Power the dongle from something other than the Pi. Plugged into the Pi it runs over USB only, position included, and
   its Bluetooth is off until it is unplugged ([PROTOCOL.md](PROTOCOL.md) "USB holds the board"). Close Wardrive Go on
   any phone that links to it: the dongle takes one device at a time.
2. On the Pi: Location on, and both Location and Nearby devices allowed for Wardrive Go. Open the app and let it link.
   It needs no pairing in Android's Bluetooth settings, and one made there does no harm.
3. Which position the app then uses depends on Tesla Android. Its location driver (public source) reports the last
   stored car position every second, also after its own GPS setting is turned off, and Android marks each one as new.
   With that, the app uses the car's position and the dongle's only waits behind it. If Tesla Android's GPS was never
   used, nothing is stored, and the app uses the dongle's with Location left on.
4. To run on the dongle's GPS where a car position is stored: after the first Bluetooth link, turn Location off, then
   force-stop Wardrive Go and open it again. Turn it back on to go back to the car's position.

This comes from reading the app's, Android's and Tesla Android's code. It hasn't been tried on a Pi yet.

- Every sentence's checksum is checked, and only positions computed from satellites count. Estimated (dead reckoning),
  hand-entered and simulated ones (GGA quality 6, 7, 8; RMC mode E, M, S, N) are never sent.
- A position goes out when both of its sentences, RMC and GGA, are in, so its altitude and satellite count belong to
  it. One that can't go out in time is dropped, never sent late. What an I2C module saved up before it was found is
  thrown away.
- `gps=1` in `WD:CAPS` comes with the first fix, as on every board. A host that is already linked by then is sent
  `WD:CAPS` again right before its first `WD:GPS`, and every host is sent it once more 2 s after it links.
- On a busy Bluetooth link the position has the same priority as command replies, ahead of the scan's lines.

**Checking it in the app:** the dongle's own screen doesn't show the GPS. With Android's Location off and the app freshly
opened, its WardriveESP boards screen says "Waiting for a GPS fix…" until the first position from the dongle is in.

**Checking it with a command:** the reply to `info`, typed in the app's WardriveESP terminal or sent from a computer with
`python3 tools/wdusb.py PORT cmd info`, has a line for it:
`GPS u-blox on I2C 0x42  ·  fix  ·  9 satellites`, `GPS UART on GPIO 12, 9600 baud  ·  no satellite fix yet`, or
`GPS none on the Qwiic port (GPIO 11/12)`. A first fix needs a view of the sky and can take a few minutes.

**The console is on USB only in this build** (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG`), because UART0's pins are the Qwiic
port. So the UART link (a WardriveESP session over GPIO 11/12) and the co-processor link (`WDCP`) aren't in it. The chip's
boot ROM still prints its few lines on GPIO 11 at power-up, before the firmware runs. A build directory from before
this change keeps its old setting, and the build stops and says so: delete `build-tdongle/sdkconfig` and build again.

**Status:** this build boots and shows its dashboard on a real T-Dongle C5 V1.1. The GPS itself is checked on a PC and in
an emulator, not yet with a real module on a real dongle.

- `tools/nmea_test.c`: the sentences, which positions count, and the pacing.
- `tools/qwiic_gps_test.c`: finding and reading simulated modules of every kind above, at every baud rate, on both
  wires, asleep, unplugged and swapped, and leaving everything else alone. The DL18Z6A is one of them: its chip's
  sentences, in its order.
- In Espressif's QEMU (an ESP32-C3 build, as it has no C5; the radios stood in for, a UART module on the emulated UART):
  the firmware itself, in a USB session and on a Bluetooth link kept full by the Wi-Fi scan's lines. 20 of 20 positions
  arrived on each, at most 0.35 s after the module said them (0.65 s with a DL18Z6A's sentences, whose RMC comes last); on
  the same full link the 1.7.12 GPS code got 13 of 20 through.
- In the same emulator with the real Bluetooth host stack, a simulated radio and a client that links the way Wardrive Go
  3.2.95 does: linking, relinking, positions once a second, linking after a USB session, after a pairing and with a
  pairing the dongle no longer knows, and the two link faults below.
- Not covered by any of these: the real pins and wiring, a real I2C module, the native USB port, the C5's radios, and
  Wardrive Go itself.

## How it's wired in

- **Build-time board, not a fingerprint:** `CONFIG_WARDRIVEESP_BOARD_TDONGLE_C5` (in `sdkconfig.defaults.tdongle_c5`).
  - With it set, `board_init` skips the gauge probe and every C5 screen probe. On this board those would drive the
    backlight (0), the panel reset (1) and the bus pins: `PINS_C5` has MOSI and MISO the other way round from the
    T-Dongle, and CS 23 is the T-Dongle's TF select.
  - `board_detect` returns `BOARD_TDONGLE_C5`.
  - If you'd rather have a runtime fingerprint, the TF CS on 23 reads pulled up here (logged at boot). I haven't
    worked out a signature that safely tells it apart from the Koko/AWOK/Mini, so I didn't try.
- **Board id appended at the end of `board_t`**, after upstream's own boards (after `BOARD_LILYGO_TDISPLAY_C5`, 13, new in 1.7.12), so the
  advert's board byte for existing boards doesn't move: the T-Dongle is 14. If upstream adds another board, it takes 14
  as well, and the next merge moves this one up again. CAPS sends
  `board=generic model=tdongle_c5` (it's in the "newer" list), `led=ring1`, `disp=160x80`. Added to the `screen` flag
  in `ext_build` and to `board_pin_busy` (0-7, 10, 23, 28).
- **Bluetooth links that go nowhere** (in 1.7.12 as released, fixed here for every board):
  - A connection that broke in its first moments, before the two radios had exchanged versions, left the board silent:
    it couldn't be found again until a restart or a USB session. The stack still held that link's only slot when the
    firmware restarted advertising from the event. It now restarts once the slot is free, and every 5 s it checks that a
    free board is advertising.
  - A connection that nothing ever used kept the board from everyone else for as long as it lasted. It is let go after
    60 s without a subscription or a write, and the board is then shown as free, not as waiting for its holder.
- **Start order:** in `board_init`, `lcd_start`, then `led_start` (APA102 path, no RMT channel; its 3.5 KB task also
  polls the button).
- **`FW_TAG` is `" tdongle"`** in this build. `FW_VERSION` stays upstream's (`1.7.12`), so the app's update check is
  unaffected.
- **Picking a board by hand (1.7.10):** in a T-Dongle build there's nothing to pick. `board_init` skips both the
  hand-picked path and the probes, and `picked` stays `BOARD_NONE`.
- **Diff by file:** `Kconfig.projbuild`, `lcd.c/.h`, `lcd_draw.c`, `wardrive_bridge.c`,
  `sdkconfig.defaults.tdongle_c5`, `tools/lcd_preview.c`, and for the GPS `qwiic_gps.c/.h`, `nmea.c/.h` and their tests.

## Pins

These are from LilyGO's own `examples/Factory/pin_config.h` in Xinyuan-LilyGO/T-Dongle-C5, and the hardware agrees.

| Function | GPIO |
|---|---|
| LCD MOSI / SCK / CS / DC / RST | 2 / 6 / 10 / 3 / 1 |
| LCD backlight | 0 (active low) |
| TF CS / MISO | 23 / 7 (shares MOSI and SCK) |
| APA102 CI / DI | 4 / 5 |
| BOOT button | 28 |
| Qwiic port, pin 3 / pin 4 (UART0 TX / RX, I2C SDA / SCL) | 11 / 12 |

Panel settings: ST7735 init with inversion on, MADCTL `0xA0` (landscape, RGB), x offset 1, y offset 26.
`CONFIG_WARDRIVEESP_TDONGLE_FLIP` uses `0x60` instead.

Some community firmware puts the LED on 2/7, shared with the SPI bus. That's wrong: it stays dark there.

## Known issues and open questions

- **Memory.** This build adds the screen task (4 KB stack, upstream's), its 2.5 KB strip buffer, and one 3.5 KB task
  for the LED and the button. Measured high-water marks: the LED effects use about 0.6 KB of stack, and the button's
  actions about 2 KB more. 1.4 KB is still free after every pattern and every button action. An earlier layout (a
  4 KB LED task, a separate 3 KB button task and the SD writer) dipped to a 5 KB heap low point on a rev 1.0 dongle
  linked to a phone. Folding the button into the LED task and dropping SD gave back about 3.5 KB. Since 1.7.12 the
  dongle's 8 MB of PSRAM (upstream's `sdkconfig.defaults.esp32c5`) takes the big buffers: a rev 1.0 dongle in a USB
  session holds about 75 KB of internal RAM free (low point 17 KB, at boot), against 26-29 KB on 1.7.11. No reboots
  seen so far; still being watched on long drives. The GPS task's 6 KB stack and 2 KB UART buffer came in with the
  Qwiic GPS, and the UART link's 6 KB of buffers went out; not measured on a dongle yet.
- **USB OTA sometimes aborts near the end.** About one update in five on this build ends `WD:OTA error=aborted` at
  about 99%. A retry goes through, and the running firmware is untouched either way. It might be memory: it happens
  most on the boards with the least free heap.
- **The GPS hasn't met real hardware yet** (see "GPS" above).
- **The rev 1.0 (eco2) C5s** don't auto-reset into the ROM bootloader from esptool or the web flasher. You need to hold
  BOOT while plugging in, then use `--before no-reset`. On the one I have, a full-chip erase (`--erase-all`) also
  drops the USB connection partway through, so write the merged image without it. USB OTA works on it too, but less
  reliably than on rev 1.2: some days it took several tries, and some days I fell back to BOOT and esptool.

## Files

- The first commit imports the untouched 1.7.11 zip, and `WardriveESP 1.7.12 (upstream, unmodified)` brings in the
  untouched 1.7.12 zip, merged into this work. Compare `main` against that upstream 1.7.12 commit for the whole change, or apply the `.patch` from the release with `git apply` inside the zip's `source/` directory.
- Release assets: `-merged.bin` (full image, flash at 0x0), `-app.bin` (OTA), and the same `.patch`.
- `docs/screens-160x80.png`: every scene rendered by `lcd_preview`.
- `tools/wdusb.py`: a small host script for the USB session (`caps`, `cmd`, `ota`, `log`). It opens the port without
  resetting the board, and gives up on a board that stops reading for 5 s.

Build (ESP-IDF 5.5.6):

```sh
idf.py -B build-tdongle -D SDKCONFIG=build-tdongle/sdkconfig \
       -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.tdongle_c5" set-target esp32c5 build
```
