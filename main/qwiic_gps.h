// A GPS on the T-Dongle C5's Qwiic port (JST-SH 4 pin: GND, 3.3 V, GPIO 11, GPIO 12), found by itself. See
// TDONGLE_C5.md "GPS".
// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_WARDRIVEESP_BOARD_TDONGLE_C5 && CONFIG_WARDRIVEESP_GPS_ENABLE
#define QWIIC_GPS 1
#else
#define QWIIC_GPS 0
#endif

#if QWIIC_GPS && CONFIG_ESP_CONSOLE_UART
#error "The console is on UART0, whose pins (GPIO 11/12) are the T-Dongle C5's Qwiic port, where the GPS goes. Build with \
sdkconfig.defaults.tdongle_c5; if this build directory is older than its GPS support, delete the sdkconfig in it first."
#endif

// The connector's two signals, by what they are in each wiring (T-Dongle-C5 V1.1 schematic, P3): pin 3 is U0TXD, where
// a Qwiic cable has SDA; pin 4 is U0RXD, where it has SCL.
#define QWIIC_TX_SDA 11
#define QWIIC_RX_SCL 12

/// One look at the port: a module sending NMEA over UART (on either signal pin, any usual baud rate), else a u-blox,
/// MediaTek or Quectel LC76G module on I2C. True when one was found, and it stays open for qwiic_gps_read. About 5 s
/// on an empty port, 20 s (40 s on both wires) when something talks that isn't NMEA. The caller's task sleeps meanwhile.
bool qwiic_gps_find(int uart_port);

/// What the module said since the last read, waiting up to about `ms` for some: `*data` points at it until the next
/// call. 0 = nothing, -1 = it didn't answer.
int qwiic_gps_read(const uint8_t **data, uint32_t ms);

/// The module had more waiting than the last read could take, so what that read brought isn't its newest.
bool qwiic_gps_behind(void);

/// Lets the module go, both pins back to inputs.
void qwiic_gps_close(void);

/// The module found, for people ("UART on GPIO 12, 9600 baud"); "" = none.
const char *qwiic_gps_name(void);
