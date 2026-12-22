# WardriveESP for the LilyGO T-Dongle C5

T-Dongle C5 support for [RocketGod's WardriveESP](https://rocketgod.dev/WardriveESP/), built on the 1.7.12 source (MIT).
It uses the dongle's screen, RGB LED and button. This is not an official release, and it's **still in testing**.

![Every screen the T-Dongle build draws](../docs/screens-160x80.png)

- **Screen:** the WardriveESP dashboard in landscape on the 0.96" 160x80 panel. The header says where the data goes
  (PHONE LINKED, USB LINKED, SAVING TO SD, NOT LINKED). The bottom line says what the radio is doing (WI-FI SCAN,
  CAPTURE, BLUETOOTH SCAN, WI-FI RADAR) and on which channel. A second page has the details. Alerts, firmware updates
  and SD transfers each get their own screen.
- **LED:** dark until an alert. Then it plays the app's alert pattern in the app's color, the same effects the Biscuit
  Pro's pixel shows.
- **GPS:** plug a module into the Qwiic port, UART or I2C. The dongle finds it and sends Wardrive Go its position over
  the USB or Bluetooth link they already have, never through Android's (mock) location. New, and not yet tried with a
  real module.
- **Button (BOOT):** tap to switch pages or dismiss an alert, double tap for alert brightness, hold for stealth.

Details, pins, design choices and open issues are in [TDONGLE_C5.md](../TDONGLE_C5.md).

**Also: an ESP32-2432S028 "Cheap Yellow Display" build** (classic ESP32, 2.4 GHz), running on one CYD. See
[CYD_2432S028.md](../CYD_2432S028.md) and the `cyd` releases.

**Also: a LilyGO T-Display C5 test build**, not yet run on hardware. Stock WardriveESP supports the T-Display C5 itself
since 1.7.12 (touch, both buttons, battery), in portrait. This build adds a landscape screen (double tap, or
`lcd rotate landscape`), saved on the board. See [TDISPLAY_C5.md](../TDISPLAY_C5.md) and the
`tdisplay` releases.

RocketGod's own README for WardriveESP is [README.md](../README.md).

## Status

It runs on six T-Dongle C5s and links and scans with Wardrive Go. Still being checked:

- **Memory over long drives.** Since 1.7.12 the dongle's 8 MB of PSRAM takes the big buffers: about 75 KB of
  internal RAM free in a USB session (26-29 KB on 1.7.11). No reboots so far.
- **The Qwiic GPS** has passed its tests on a PC and in an emulator, but hasn't run on a dongle yet. Wiring, supported
  modules and how to check it: [TDONGLE_C5.md](../TDONGLE_C5.md) "GPS".
- **The TF card slot** isn't used.

## Flash

Grab the images from [Releases](https://github.com/Aediliss/wardriveesp-tdongle-c5/releases).

- **A board already running WardriveESP:** update it over its USB session, with no button presses:
  `python3 tools/wdusb.py /dev/cu.usbmodemXXXX ota WardriveESP-1.7.12-tdongle_c5-app.bin` (needs pyserial).
- **A fresh board:**
  `esptool --chip esp32c5 -p PORT write_flash --erase-all 0x0 WardriveESP-1.7.12-tdongle_c5-merged.bin`.
  On ESP32-C5 rev 1.0 chips, hold BOOT while plugging in, add `--before no-reset`, and leave out `--erase-all`: a
  full-chip erase drops their USB connection.

- **With ESPTerminator (in the browser):** it takes the merged image for a plain app and picks address `0x10000`, because it
  doesn't look for a bootloader at `0x2000`, where the C5's is. The flash "passes" and the dongle stays black. Connect
  first, click **Advanced Mode**, set **Flash Address** to `0x0 (Merged Binary)`, and only then add the file. It also turns
  a full-chip erase on when a C5 connects: switch that off (see rev 1.0 above; this image doesn't need it), and answer
  Cancel if it still asks to erase everything. Its log must say `Address: 0x0` and `Effective full-chip erase: false`. Then unplug the
  dongle and plug it back in: after its own reset the screen can stay dark (seen on a T-Dongle C5), and the log ends
  with "no application runtime output was detected".

**Accepting a firmware update in Wardrive Go installs stock WardriveESP.** The board keeps working, but the screen, the
LED and the GPS go unused.

The released images linked above are from before the GPS support: build this repository to get it.

## Build

ESP-IDF 5.5.6:

```sh
idf.py -B build-tdongle -D SDKCONFIG=build-tdongle/sdkconfig \
       -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.tdongle_c5" set-target esp32c5 build
```

## History

The first commit is RocketGod's 1.7.11 source zip, untouched. His 1.7.12 zip comes in, also untouched, as the commit
`WardriveESP 1.7.12 (upstream, unmodified)`, merged into this work. Comparing `main` against that commit gives the
whole change.

## License

MIT, as upstream ([LICENSE](../LICENSE), [NOTICE.md](../NOTICE.md)). WardriveESP is © RocketGod.
