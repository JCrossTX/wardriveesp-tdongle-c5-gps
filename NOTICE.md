# Notice

WardriveESP is original software under the MIT license. It contains no GhostESP source code; its BLE UUIDs, frame
layout and `WD:AP` line format match GhostESP's GhostLink bridge for interoperability only.

Third-party: ESP-IDF (NimBLE, esp_wifi), Apache-2.0, © Espressif Systems.

The Quectel LC76G's read, recovery and wake-up steps in `main/qwiic_gps.c` follow slickrick773's ESP32-C5-BSP
(`src/part/lc76g_gps.cpp`), MIT, © 2026 slickrick773.

Fonts on the color screen (`main/lcd_fonts.h`, glyph bitmaps rasterized by `tools/fonts/gen.py`), each under the SIL
Open Font License 1.1 (full texts in `tools/fonts/`): Orbitron © 2018 The Orbitron Project Authors; Rajdhani © 2014
Indian Type Foundry; Share Tech Mono © 2012 Carrois Type Design, Ralph du Carrois.
