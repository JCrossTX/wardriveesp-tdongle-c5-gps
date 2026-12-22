// NMEA 0183 from a GPS module, without any hardware: sentences out of a byte stream, whether a sentence carries a
// position fixed from satellites, and when a fix is due to go to the app. Used by the T-Dongle C5's Qwiic GPS
// (qwiic_gps.c, gps_task). tools/nmea_test.c checks it on a PC.
// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMEA_MAX 120   // the standard says 82; u-blox's own $PUBX lines run longer
#define NMEA_UTC 12

typedef struct {
    char   buf[NMEA_MAX + 1];
    size_t len;             // 0 = waiting for a '$'
} nmea_line_t;

/// One byte in. True when it completed a sentence with a correct checksum: it is in l->buf, NUL-terminated, until the
/// next byte goes in. Anything else (noise, binary, a wrong baud rate, a sentence with bytes missing) is dropped.
bool nmea_feed(nmea_line_t *l, uint8_t c);

typedef enum {
    NMEA_OTHER = 0,         // not GGA or RMC
    NMEA_VOID,              // GGA or RMC without a satellite fix
    NMEA_FIX,               // GGA or RMC with one
} nmea_says_t;

/// What a complete sentence says about the position. Only a fix computed from satellites counts: estimated (dead
/// reckoning), hand-entered and simulated positions are NMEA_VOID, and so is one with no coordinates.
/// `utc` gets the sentence's time field, `gga` whether it was a GGA.
nmea_says_t nmea_says(const char *s, char utc[NMEA_UTC], bool *gga);

/// One position a second for the app, as fresh as it can be. A module says each position in two sentences, RMC and
/// GGA, with the same UTC time; the position goes out as soon as both are in (so the altitude and the satellites
/// belong to it), and one that isn't due is dropped, never held back and sent late.
typedef struct {
    char     utc[NMEA_UTC]; // the position being put together
    uint32_t at;            // when its first sentence came in
    bool     gga, rmc, bad, sent;
    bool     has_gga;       // this module sends GGA
    bool     started;
    uint32_t due;           // when the next one may go out
} nmea_pace_t;

void nmea_pace_note(nmea_pace_t *p, nmea_says_t says, bool gga, const char *utc, uint32_t now);
/// True once for each position that should go out now.
bool nmea_pace_ready(nmea_pace_t *p, uint32_t now);
