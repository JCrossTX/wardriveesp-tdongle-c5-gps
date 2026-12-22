// Checks main/nmea.c on a PC: which sentences count, which positions are believed, and that one a second goes out,
// fresh, whatever the module's order, speed and rate.
//   cc -O2 -Wall -Wextra -I main tools/nmea_test.c main/nmea.c -o nmea_test && ./nmea_test
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmea.h"

static int fails;
#define CHECK(ok, what) do { if (!(ok)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static int feed(nmea_line_t *l, const char *s) { int n = 0; for (; *s; s++) n += nmea_feed(l, (uint8_t)*s); return n; }

/// "$" + body + "*hh"
static const char *nmea(const char *body) {
    static char out[256];
    uint8_t sum = 0;
    for (const char *p = body; *p; p++) sum ^= (uint8_t)*p;
    snprintf(out, sizeof(out), "$%s*%02X", body, sum);
    return out;
}

static nmea_says_t says(const char *body) { char utc[NMEA_UTC]; bool gga; return nmea_says(nmea(body), utc, &gga); }

typedef struct { uint32_t at; nmea_says_t says; bool gga; double utc; } ev_t;

/// Runs events through the pacing, asking every 10 ms as gps_task does (or oftener). Returns how many positions went
/// out; the least time between two, and the most from a position's first sentence to its going out.
static int pace(const ev_t *e, int n, uint32_t *gap, uint32_t *late) {
    nmea_pace_t p = { 0 };
    uint32_t last = 0, first = 0, end = e[n - 1].at + 2000;
    double utc = -1;
    int out = 0, i = 0;
    *gap = UINT32_MAX; *late = 0;
    for (uint32_t t = e[0].at; (int32_t)(end - t) > 0; t += 10) {
        bool more;
        do {
            more = i < n && (int32_t)(t - e[i].at) >= 0;
            if (more) {
                char u[NMEA_UTC];
                snprintf(u, sizeof(u), "%09.2f", e[i].utc);
                if (e[i].utc != utc) { utc = e[i].utc; first = t; }
                nmea_pace_note(&p, e[i].says, e[i].gga, u, t);
                i++;
            }
            if (nmea_pace_ready(&p, t)) {
                if (out++ && t - last < *gap) *gap = t - last;
                if (t - first > *late) *late = t - first;
                last = t;
            }
        } while (more);
    }
    return out;
}

/// A module at `hz` for `secs`: RMC then GGA (or only one of them), `lag` ms apart (below 0: GGA then RMC), each burst
/// up to `jitter` ms late.
static int run(const char *what, int hz, int secs, int lag, uint32_t jitter, bool rmc, bool gga, uint32_t start,
               int want_min, int want_max, uint32_t want_late) {
    static ev_t e[20000];
    int n = 0;
    srand(1);
    for (int k = 0; k < hz * secs; k++) {
        uint32_t at = start + (uint32_t)(k * 1000 / hz) + (jitter ? (uint32_t)rand() % jitter : 0);
        double utc = 100000 + (double)k / hz;
        bool first = lag < 0;   // GGA?
        if (first ? gga : rmc) e[n++] = (ev_t){ at, NMEA_FIX, first, utc };
        if (first ? rmc : gga) e[n++] = (ev_t){ at + (rmc && gga ? (uint32_t)abs(lag) : 0), NMEA_FIX, !first, utc };
    }
    uint32_t gap, late;
    int out = pace(e, n, &gap, &late);
    printf("%-44s %4d positions in %d s, %4lu ms apart or more, at most %3lu ms after the module began\n", what, out, secs,
           (unsigned long)gap, (unsigned long)late);
    CHECK(out >= want_min && out <= want_max, what);
    CHECK(gap >= 900, what);
    CHECK(late <= want_late, what);
    return out;
}

int main(void) {
    nmea_line_t l = { .len = 0 };
    // The usual example sentences, with the checksums they are published with.
    CHECK(feed(&l, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n") == 1, "GGA");
    CHECK(!strcmp(l.buf, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47"), "the sentence as sent");
    CHECK(feed(&l, "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n") == 1, "RMC");
    CHECK(feed(&l, "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6a\n") == 1, "lower case, LF only");
    CHECK(feed(&l, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*46\r\n") == 0, "wrong checksum");
    CHECK(feed(&l, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,\r\n") == 0, "no checksum");
    CHECK(feed(&l, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*4\r\n") == 0, "half a checksum");
    CHECK(feed(&l, "$GPGGA,123519,4907.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n") == 0, "one digit changed");
    CHECK(feed(&l, "$GPGGA,123519,48\x80$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n") == 1, "cut off by the next");
    CHECK(feed(&l, "\xB5\x62\x01\x07noise*00\r\n") == 0, "binary");
    char big[400];
    memset(big, 'A', sizeof(big)); big[0] = '$'; big[398] = '\n'; big[399] = 0;
    CHECK(feed(&l, big) == 0, "too long");
    CHECK(feed(&l, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n") == 1, "fine again after it");
    int good = 0;
    srand(7);
    for (int i = 0; i < 20000000; i++) good += nmea_feed(&l, (uint8_t)rand());   // a module at the wrong baud rate
    CHECK(good == 0, "random bytes taken for a sentence");

    // Which positions are real.
    char utc[NMEA_UTC];
    bool gga;
    CHECK(nmea_says(nmea("GNGGA,123519.00,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"), utc, &gga) == NMEA_FIX && gga && !strcmp(utc, "123519"), "GGA fix, time");
    CHECK(nmea_says(nmea("GNRMC,123519.500,A,4807.038,N,01131.000,E,0.0,0.0,230326,,,A,V"), utc, &gga) == NMEA_FIX && !gga && !strcmp(utc, "123519.5"), "RMC fix, time");
    CHECK(nmea_says(nmea("GNRMC,100000,A,4807.038,N,01131.000,E,0.0,0.0,230326,,,A,V"), utc, &gga) == NMEA_FIX && !strcmp(utc, "100000"), "whole seconds keep their zeros");
    static const struct { char q; nmea_says_t want; const char *what; } Q[] = {
        { '0', NMEA_VOID, "GGA 0 none" }, { '1', NMEA_FIX, "GGA 1 GPS" }, { '2', NMEA_FIX, "GGA 2 differential" },
        { '3', NMEA_FIX, "GGA 3 PPS" }, { '4', NMEA_FIX, "GGA 4 RTK" }, { '5', NMEA_FIX, "GGA 5 RTK float" },
        { '6', NMEA_VOID, "GGA 6 estimated" }, { '7', NMEA_VOID, "GGA 7 by hand" }, { '8', NMEA_VOID, "GGA 8 simulator" } };
    for (size_t i = 0; i < sizeof(Q) / sizeof(Q[0]); i++) {
        char b[120];
        snprintf(b, sizeof(b), "GPGGA,123519,4807.038,N,01131.000,E,%c,08,0.9,545.4,M,46.9,M,,", Q[i].q);
        CHECK(says(b) == Q[i].want, Q[i].what);
    }
    for (const char *m = "ADFRPEMSN"; *m; m++) {
        char b[120];
        snprintf(b, sizeof(b), "GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W,%c", *m);
        CHECK(says(b) == (strchr("EMSN", *m) ? NMEA_VOID : NMEA_FIX), "RMC mode");
    }
    CHECK(says("GPRMC,123519,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W") == NMEA_VOID, "RMC V");
    CHECK(says("GPRMC,,V,,,,,,,,,,N") == NMEA_VOID, "RMC empty");
    CHECK(says("GNGGA,,,,,,0,00,99.99,,,,,,") == NMEA_VOID, "GGA empty");
    CHECK(says("GNGGA,123519,,,,,1,08,0.9,,M,,M,,") == NMEA_VOID, "a fix without a place");
    CHECK(says("GNGGA,123519,0000.000,N,00000.000,E,1,08,0.9,,M,,M,,") == NMEA_VOID, "0, 0");
    CHECK(says("GNGGA,123519,0000.000,N,01131.000,E,1,08,0.9,,M,,M,,") == NMEA_FIX, "on the equator");
    CHECK(says("GPGSV,3,1,11,03,03,111,00,04,15,270,00,06,01,010,00,13,06,292,00") == NMEA_OTHER, "GSV");
    CHECK(says("GNTXT,01,01,02,GGA") == NMEA_OTHER && says("GGA") == NMEA_OTHER && says("PUBX,00,1") == NMEA_OTHER, "others");

    // An AT6558R (the DL18Z6A's chip): the examples of its protocol specification, and what one said while it had no
    // fix, with the checksums they came with; then its estimated positions, which it calls valid.
    static const struct { const char *s; nmea_says_t want; const char *what; } AT[] = {
        { "$GPGGA,235316.000,2959.9925,S,12000.0090,E,1,06,1.21,62.77,M,0.00,M,,*7B\r\n", NMEA_FIX, "AT6558R GGA" },
        { "$GPRMC,235316.000,A,2959.9925,S,12000.0090,E,0.009,75.020,020711,,,A*45\r\n", NMEA_FIX, "AT6558R RMC" },
        { "$GNGGA,,,,,,0,00,25.5,,,,,,*64\r\n", NMEA_VOID, "AT6558R GGA, no fix" },
        { "$GNRMC,,V,,,,,,,,,,N,V*37\r\n", NMEA_VOID, "AT6558R RMC, no fix" },
        { "$GNRMC,,V,,,,,,,,,,M*4E\r\n", NMEA_VOID, "AT6558R RMC, a saved position" },
        { "$GNGLL,,,,,,V,N*7A\r\n", NMEA_OTHER, "AT6558R GLL" },
        { "$GNGSA,A,1,,,,,,,,,,,,,25.5,25.5,25.5,1*01\r\n", NMEA_OTHER, "AT6558R GSA" },
        { "$BDGSV,1,1,00,0*74\r\n", NMEA_OTHER, "AT6558R GSV" },
        { "$GNZDA,,,,,,*56\r\n", NMEA_OTHER, "AT6558R ZDA" },
        { "$GPTXT,01,01,01,ANTENNA OPEN*25\r\n", NMEA_OTHER, "AT6558R TXT" } };
    for (size_t i = 0; i < sizeof(AT) / sizeof(AT[0]); i++) {
        CHECK(feed(&l, AT[i].s) == 1, AT[i].what);
        CHECK(nmea_says(l.buf, utc, &gga) == AT[i].want, AT[i].what);
    }
    CHECK(says("GNGGA,154110.992,4807.03800,N,01131.00000,E,6,04,2.9,-45.3,M,48.3,M,,") == NMEA_VOID, "AT6558R GGA, estimated");
    CHECK(says("GNRMC,154110.992,A,4807.03800,N,01131.00000,E,5.51,171.37,221226,,,E,V") == NMEA_VOID, "AT6558R RMC, estimated");

    // One position a second, fresh.
    run("1 Hz", 1, 600, 50, 0, true, true, 0, 599, 600, 60);
    run("1 Hz, bursts up to 90 ms late", 1, 600, 50, 90, true, true, 0, 590, 600, 70);
    run("1 Hz at 4800 baud, GGA 450 ms after RMC", 1, 600, 450, 0, true, true, 0, 599, 600, 460);
    run("1 Hz at 9600 baud, RMC 640 ms after GGA", 1, 600, -640, 0, true, true, 0, 599, 600, 310);   // AT6558R
    run("1 Hz, GGA only", 1, 600, 0, 0, false, true, 0, 599, 600, 310);
    run("1 Hz, RMC only", 1, 600, 0, 0, true, false, 0, 599, 600, 310);
    run("5 Hz", 5, 600, 20, 0, true, true, 0, 595, 601, 40);
    run("10 Hz, RMC and GGA 20 ms apart", 10, 600, 20, 0, true, true, 0, 595, 601, 40);
    run("1 Hz across the 49.7 day clock wrap", 1, 600, 50, 0, true, true, UINT32_MAX - 300000, 599, 600, 60);

    // RMC with a fix, GGA of the same second without: neither is believed. The next good second is.
    uint32_t gap, late;
    ev_t bad[] = { { 0, NMEA_FIX, false, 1 }, { 50, NMEA_VOID, true, 1 }, { 1000, NMEA_VOID, false, 2 }, { 1050, NMEA_FIX, true, 2 } };
    CHECK(pace(bad, 4, &gap, &late) == 0, "half a fix");
    ev_t mix[] = { { 0, NMEA_VOID, false, 1 }, { 50, NMEA_VOID, true, 1 }, { 1000, NMEA_FIX, false, 2 }, { 1050, NMEA_FIX, true, 2 } };
    CHECK(pace(mix, 4, &gap, &late) == 1, "the first good second");
    ev_t twice[] = { { 0, NMEA_FIX, false, 1 }, { 50, NMEA_FIX, true, 1 }, { 1500, NMEA_FIX, false, 1 }, { 1550, NMEA_FIX, true, 1 } };
    CHECK(pace(twice, 4, &gap, &late) == 1, "the same second again");

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
