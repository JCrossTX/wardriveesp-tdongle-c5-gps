// See nmea.h.
// SPDX-License-Identifier: MIT
#include "nmea.h"

#include <stdlib.h>
#include <string.h>

static int hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool checksum_ok(const char *s) {
    uint8_t sum = 0;
    const char *p = s + 1;
    while (*p && *p != '*') sum ^= (uint8_t)*p++;
    if (*p != '*') return false;
    int hi = hex(p[1]), lo = hi < 0 ? -1 : hex(p[2]);
    return lo >= 0 && !p[3] && sum == (uint8_t)(hi << 4 | lo);
}

bool nmea_feed(nmea_line_t *l, uint8_t c) {
    if (c == '$') { l->buf[0] = '$'; l->len = 1; return false; }   // always a new sentence, whatever came before
    if (!l->len) return false;
    if (c == '\r' || c == '\n') {
        l->buf[l->len] = '\0';
        l->len = 0;
        return checksum_ok(l->buf);
    }
    if (c < 0x20 || c > 0x7E || l->len >= NMEA_MAX) { l->len = 0; return false; }
    l->buf[l->len++] = (char)c;
    return false;
}

/// Field n of a sentence (0 = its "$xxGGA"), "" when it has fewer.
static void field(const char *s, int n, char *out, size_t cap) {
    out[0] = '\0';
    for (; n > 0; n--) {
        s = strchr(s, ',');
        if (!s) return;
        s++;
    }
    size_t len = strcspn(s, ",*");
    if (len >= cap) len = cap - 1;
    memcpy(out, s, len);
    out[len] = '\0';
}

nmea_says_t nmea_says(const char *s, char utc[NMEA_UTC], bool *gga) {
    utc[0] = '\0';
    *gga = false;
    if (s[0] != '$' || strlen(s) < 7 || s[6] != ',') return NMEA_OTHER;
    *gga = !strncmp(s + 3, "GGA", 3);
    if (!*gga && strncmp(s + 3, "RMC", 3)) return NMEA_OTHER;
    field(s, 1, utc, NMEA_UTC);
    if (strchr(utc, '.'))   // "123519.00" and "123519.000" are the same second
        for (size_t n = strlen(utc); n && (utc[n - 1] == '0' || utc[n - 1] == '.');) {
            bool dot = utc[--n] == '.';
            utc[n] = '\0';
            if (dot) break;
        }
    char f[16];
    if (*gga) {
        // Quality: 1 GPS, 2 differential, 3 PPS, 4 RTK, 5 RTK float. Not 0 none, 6 estimated, 7 by hand, 8 simulator.
        field(s, 6, f, sizeof(f));
        if (f[0] < '1' || f[0] > '5' || f[1]) return NMEA_VOID;
    } else {
        field(s, 2, f, sizeof(f));
        if (f[0] != 'A') return NMEA_VOID;
        // Mode (NMEA 2.3+, absent before): not E estimated, M by hand, S simulator, N none.
        field(s, 12, f, sizeof(f));
        if (f[0] && strchr("EMSN", f[0])) return NMEA_VOID;
    }
    char lat[16], lon[16];
    field(s, *gga ? 2 : 3, lat, sizeof(lat));
    field(s, *gga ? 4 : 5, lon, sizeof(lon));
    if (!lat[0] || !lon[0] || (atof(lat) == 0 && atof(lon) == 0)) return NMEA_VOID;
    return NMEA_FIX;
}

#define PACE_MS      1000
#define PACE_EARLY   100    // a 1 Hz module's own jitter must not cost every other position
#define PAIR_WAIT    300    // the other sentence isn't coming (a module set to send only one of them)
#define PAIR_WAIT_S  700    // it is, slowly: RMC to GGA takes about 400 ms at 4800 baud

void nmea_pace_note(nmea_pace_t *p, nmea_says_t says, bool gga, const char *utc, uint32_t now) {
    if (says == NMEA_OTHER) return;
    if (gga) p->has_gga = true;
    if (!utc[0] || strcmp(utc, p->utc)) {
        strncpy(p->utc, utc, sizeof(p->utc) - 1);
        p->utc[sizeof(p->utc) - 1] = '\0';
        p->at = now;
        p->gga = p->rmc = p->bad = p->sent = false;
    }
    if (says == NMEA_VOID) p->bad = true;   // one of the two says no fix: neither is believed
    else if (gga) p->gga = true;
    else p->rmc = true;
}

bool nmea_pace_ready(nmea_pace_t *p, uint32_t now) {
    if (p->sent || p->bad || !(p->gga || p->rmc)) return false;
    if (!(p->gga && p->rmc) && now - p->at < (p->gga || !p->has_gga ? PAIR_WAIT : PAIR_WAIT_S)) return false;
    p->sent = true;   // now or never
    if (p->started && (int32_t)(now + PACE_EARLY - p->due) < 0) return false;
    p->due = (p->started && (int32_t)(p->due - now) > 0 ? p->due : now) + PACE_MS;
    p->started = true;
    return true;
}
