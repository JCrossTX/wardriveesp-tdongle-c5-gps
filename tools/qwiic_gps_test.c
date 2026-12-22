// Checks main/qwiic_gps.c on a PC against simulated modules: UART ones on either wire at every baud rate, and I2C ones
// that behave the way their makers document (u-blox M10 SPG 5.10 interface description; Quectel L76-L&L96 and
// LC26G(AB)&LC76G I2C application notes), plus everything that must be left alone. Time is simulated too.
//   cc -O2 -Wall -Wextra -I tools/qwiic_stubs -I main tools/qwiic_gps_test.c main/qwiic_gps.c main/nmea.c -o qwiic_gps_test && ./qwiic_gps_test
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmea.h"
#include "qwiic_gps.h"
#include "stubs.h"

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { printf("  FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); if (++fails >= 20) exit(1); } } while (0)

static int64_t T;   // microseconds
int64_t esp_timer_get_time(void) { return T; }
void vTaskDelay(uint32_t ticks) { if (ticks) T = (T / 10000 + ticks) * 10000; }   // wakes on a tick: up to one tick short

// ── what is plugged in ──
enum { EMPTY, UART_MOD, SIM_UBLOX, SIM_MTK, SIM_LC76G, NOISE, EEPROM_1, EEPROM_8, SCL_LOW, OTHER_10 };
static int plug;
static int mod_pin, mod_baud;
static bool casic;             // it says what an AT6558R does (the DL18Z6A), in its order: GGA first, RMC last
static int64_t plugged_at;      // power-up: the first burst comes PHASE after it, then one a second
#define PHASE 370000

/// What a module says in second s, about 480 bytes (an AT6558R with a good view of the sky: 820).
static size_t burst(int s, char *out) {
    size_t n = 0;
    static const char *const AT6558R[] = {
        "GNGGA,%06d.000,4807.03800,N,01131.00000,E,1,14,0.9,545.4,M,46.9,M,,", "GNGLL,4807.03800,N,01131.00000,E,%06d.000,A,A",
        "GNGSA,A,3,03,04,06,09,17,19,22,28,,,,,1.6,0.9,1.3,1", "GNGSA,A,3,07,10,21,22,34,42,,,,,,,1.6,0.9,1.3,4",
        "GPGSV,3,1,12,01,09,152,,03,46,094,20,04,79,090,21,06,55,294,22,0", "GPGSV,3,2,12,07,08,177,,09,63,224,25,11,14,316,,17,17,230,31,0",
        "GPGSV,3,3,12,19,26,247,33,22,23,046,30,28,31,080,29,31,23,046,,0", "BDGSV,3,1,10,07,45,190,33,10,60,211,35,21,38,080,31,22,71,020,36,0",
        "BDGSV,3,2,10,34,40,300,32,42,28,140,30,08,12,170,,13,09,200,,0", "BDGSV,3,3,10,26,05,320,,44,11,045,,0",
        "GNRMC,%06d.000,A,4807.03800,N,01131.00000,E,0.00,171.37,221226,,,A,V", "GNVTG,171.37,T,,M,0.00,N,0.00,K,A",
        "GNZDA,%06d.000,22,12,2026,00,00", "GPTXT,01,01,01,ANTENNA OK" };
    static const char *const UBX[] = { "GNRMC,%06d.00,A,4807.03800,N,01131.00000,E,0.004,,221226,,,A,V", "GNVTG,,T,,M,0.004,N,0.007,K,A",
                        "GNGGA,%06d.00,4807.03800,N,01131.00000,E,1,11,0.92,545.4,M,46.9,M,,", "GNGSA,A,3,03,04,06,13,14,17,19,22,,,,,1.61,0.92,1.32,1",
                        "GPGSV,3,1,11,03,03,111,00,04,15,270,00,06,01,010,00,13,06,292,00,1", "GPGSV,3,2,11,14,25,170,00,16,57,208,39,18,67,296,40,19,40,246,00,1",
                        "GPGSV,3,3,11,22,42,067,42,24,14,311,43,27,05,244,00,,,,,1", "GNGLL,4807.03800,N,01131.00000,E,%06d.00,A,A" };
    const char *const *f = casic ? AT6558R : UBX;
    for (size_t i = 0; i < (casic ? sizeof(AT6558R) / sizeof(AT6558R[0]) : sizeof(UBX) / sizeof(UBX[0])); i++) {
        char b[120];
        uint8_t sum = 0;
        snprintf(b, sizeof(b), f[i], 100000 + s / 60 * 100 + s % 60);
        for (char *p = b; *p; p++) sum ^= (uint8_t)*p;
        n += (size_t)sprintf(out + n, "$%s*%02X\r\n", b, sum);
    }
    return n;
}

// ── UART ──
static bool uart_on;
static int uart_baud, uart_pin, uart_installs;
static int64_t rx_sec, rx_i;       // next byte: burst and index in it
static int64_t byte_time(int64_t sec, int64_t i) { return plugged_at + PHASE + sec * 1000000 + (i + 1) * 10 * 1000000 / mod_baud; }

static void rx_skip(void) {   // everything sent before now is gone
    if (plug != UART_MOD && plug != NOISE) return;
    char b[1024];
    while (byte_time(rx_sec, rx_i) <= T) if (++rx_i >= (int64_t)burst((int)rx_sec, b)) { rx_i = 0; rx_sec++; }
}
esp_err_t uart_driver_install(uart_port_t p, int rx, int tx, int q, void *qh, int flags) {
    (void)rx; (void)tx; (void)q; (void)qh; (void)flags;
    CHECK(p == 1 && !uart_on, "UART %d installed twice", p);
    uart_on = true; uart_pin = -1; uart_installs++; rx_skip();
    return ESP_OK;
}
esp_err_t uart_driver_delete(uart_port_t p) { (void)p; CHECK(uart_on, "UART deleted twice"); uart_on = false; return ESP_OK; }
esp_err_t uart_param_config(uart_port_t p, const uart_config_t *c) { (void)p; uart_baud = c->baud_rate; return ESP_OK; }
esp_err_t uart_set_baudrate(uart_port_t p, uint32_t b) { (void)p; uart_baud = (int)b; return ESP_OK; }
esp_err_t uart_set_pin(uart_port_t p, int tx, int rx, int rts, int cts) {
    (void)p; (void)rts; (void)cts;
    CHECK(tx == UART_PIN_NO_CHANGE, "transmits on GPIO %d", tx);
    uart_pin = rx;
    return ESP_OK;
}
esp_err_t uart_flush_input(uart_port_t p) { (void)p; rx_skip(); return ESP_OK; }
int uart_read_bytes(uart_port_t p, void *buf, uint32_t len, uint32_t ticks) {
    (void)p;
    int64_t until = T + (int64_t)ticks * 10000;
    uint32_t n = 0;
    CHECK(uart_on, "read without a driver");
    while (n < len) {
        if ((plug != UART_MOD && plug != NOISE) || uart_pin != mod_pin) { T = until; break; }
        int64_t t = byte_time(rx_sec, rx_i);
        if (t > until) { T = until; break; }
        if (t > T) T = t;
        char b[1024];
        size_t bl = burst((int)rx_sec, b);
        // Another baud rate, or noise, turns every byte into some other one.
        ((uint8_t *)buf)[n++] = plug == NOISE || uart_baud != mod_baud ? (uint8_t)rand() : (uint8_t)b[rx_i];
        if (++rx_i >= (int64_t)bl) { rx_i = 0; rx_sec++; }
    }
    return (int)n;
}

// ── pins ──
esp_err_t gpio_reset_pin(int pin) { CHECK(pin == 11 || pin == 12, "GPIO %d touched", pin); return ESP_OK; }
esp_err_t gpio_pullup_en(int pin) { return gpio_reset_pin(pin); }
esp_err_t gpio_input_enable(int pin) { return gpio_reset_pin(pin); }
int gpio_get_level(int pin) { return !(plug == SCL_LOW && pin == 12); }

// ── I2C ──
struct bus { int devs; };
struct dev { uint16_t addr; };
static struct bus the_bus;
static bool bus_on;
static int eeprom_written, wrong_steps;
static char fifo[8192];             // what the module has waiting
static size_t fifo_n;
static int64_t fifo_sec;            // bursts already in it
static int64_t last_xfer;           // LC76G, MTK: end of the last transfer
static uint32_t lc_ask, lc_ask_len; // LC76G: the command waiting for its answer
static bool lc_asleep, lc_stuck, mtk_shy;

static void fill(void) {
    while (plugged_at + PHASE + fifo_sec * 1000000 <= T) {
        char b[1024];
        size_t n = burst((int)fifo_sec++, b);
        if (fifo_n + n > 4096) { if (plug == SIM_LC76G) lc_asleep = true; continue; }   // nobody read it: it stops sending
        if (plug == SIM_LC76G && lc_asleep) continue;
        memcpy(fifo + fifo_n, b, n); fifo_n += n;
    }
}
static void take(uint8_t *out, size_t n) { memcpy(out, fifo, n); memmove(fifo, fifo + n, fifo_n - n); fifo_n -= n; }
static void bytes_took(size_t n) { T += (int64_t)(n + 1) * 90; }   // 9 clocks a byte at 100 kHz

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *b) {
    CHECK(c->sda_io_num == 11 && c->scl_io_num == 12, "SDA %d SCL %d", c->sda_io_num, c->scl_io_num);
    CHECK(c->flags.enable_internal_pullup, "no pull-up");
    CHECK(plug != UART_MOD && plug != NOISE, "an I2C clock on a wire a UART module drives");
    CHECK(!uart_on && !bus_on, "two drivers on the same pins");
    bus_on = true; the_bus.devs = 0; *b = &the_bus;
    return ESP_OK;
}
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t b) { CHECK(bus_on && !b->devs, "bus deleted with %d devices on it", b->devs); bus_on = false; return ESP_OK; }
esp_err_t i2c_master_bus_reset(i2c_master_bus_handle_t b) { (void)b; return ESP_OK; }
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t b, const i2c_device_config_t *c, i2c_master_dev_handle_t *d) {
    CHECK(c->scl_speed_hz == 100000, "%u Hz", (unsigned)c->scl_speed_hz);
    b->devs++; *d = malloc(sizeof(**d)); (*d)->addr = c->device_address;
    return ESP_OK;
}
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t d) { the_bus.devs--; free(d); return ESP_OK; }

/// Does the module acknowledge this address now?
static bool ack(uint16_t a, bool read) {
    switch (plug) {
    case SIM_UBLOX: return a == 0x42;
    case SIM_MTK: case OTHER_10: return a == 0x10;
    case EEPROM_1: return a == 0x50;
    case EEPROM_8: return a >= 0x50 && a <= 0x57;
    case SIM_LC76G:
        // One address at a time: 0x50 for a command, then 0x54 while an answer waits (the scans in
        // slickrick773/ESP32-C5-BSP docs/hardware-evidence show 0x50, or 0x54 alone).
        if (lc_ask == 0xAA531000) return a == 0x58 && !read;
        if (lc_ask || lc_stuck) return a == 0x54;
        return a == 0x50 && !read;
    }
    return false;
}
esp_err_t i2c_master_probe(i2c_master_bus_handle_t b, uint16_t a, int ms) {
    (void)b; (void)ms;
    CHECK(bus_on, "no bus");
    bytes_took(0);
    return ack(a, false) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static uint32_t le32(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static void step_gap(int64_t us) {   // the module needs time between transfers
    if (last_xfer && T - last_xfer < us) wrong_steps++;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t d, const uint8_t *b, size_t n, int ms) {
    (void)ms;
    fill();
    if (plug == SIM_LC76G) step_gap(0);
    if (!ack(d->addr, false)) { bytes_took(0); return ESP_FAIL; }
    bytes_took(n);
    if ((plug == EEPROM_1 || plug == EEPROM_8) && n > 1) eeprom_written++;
    if (plug == SIM_LC76G) {
        if (d->addr == 0x50 && n == 8) {
            step_gap(10000);
            lc_ask = le32(b); lc_ask_len = le32(b + 4);
            CHECK(lc_ask == 0xAA510008 || lc_ask == 0xAA510004 || lc_ask == 0xAA512000 || lc_ask == 0xAA531000, "LC76G command %08X", (unsigned)lc_ask);
            if (lc_ask == 0xAA512000) CHECK(lc_ask_len && lc_ask_len <= fifo_n, "asked for %u of %zu", (unsigned)lc_ask_len, fifo_n);
        } else if (d->addr == 0x50) CHECK(n == 1 && !b[0], "text written to 0x50");   // jams a real one
        else if (d->addr == 0x54) lc_stuck = false;
        else if (d->addr == 0x58) { step_gap(10000); lc_ask = 0; lc_asleep = false; fifo_n = 0; }
        last_xfer = T;
    }
    return ESP_OK;
}
esp_err_t i2c_master_receive(i2c_master_dev_handle_t d, uint8_t *b, size_t n, int ms) {
    (void)ms;
    fill();
    if (!ack(d->addr, true)) { bytes_took(0); return ESP_FAIL; }
    if (plug == SIM_MTK) {
        step_gap(2000);
        CHECK(n == 255, "%zu bytes read, a packet is 255", n);
        // At most 254 bytes of text and a LF, LF where there is nothing; sometimes the text only starts partway in.
        memset(b, 0x0A, n);
        size_t at = mtk_shy ? 100 : 0, k = fifo_n < 254 - at ? fifo_n : 254 - at;
        mtk_shy = !mtk_shy;
        take(b + at, k);
    } else if (plug == SIM_LC76G) {
        step_gap(10000);
        T += 150000;   // holds the clock
        if (lc_ask == 0xAA510008 || lc_ask == 0xAA510004) {
            CHECK(n == 4, "length read as %zu bytes", n);
            uint32_t v = lc_ask == 0xAA510004 ? 4096 : lc_asleep ? 0 : (uint32_t)fifo_n;
            b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = b[3] = 0;
        } else { CHECK(n == lc_ask_len, "read %zu, asked for %u", n, (unsigned)lc_ask_len); take(b, n); }
        lc_ask = 0;
    } else memset(b, plug == OTHER_10 ? 0x5A : 0xFF, n);
    bytes_took(n);
    last_xfer = T;
    return ESP_OK;
}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t d, const uint8_t *w, size_t wn, uint8_t *r, size_t rn, int ms) {
    (void)ms;
    fill();
    CHECK(plug != SIM_LC76G && plug != EEPROM_1 && plug != EEPROM_8, "repeated start at %02X", d->addr);
    if (!ack(d->addr, false)) { bytes_took(0); return ESP_FAIL; }
    CHECK(wn == 1 && (w[0] == 0xFD || w[0] == 0xFF), "u-blox register %02X", w[0]);
    if (w[0] == 0xFD) { CHECK(rn == 2, "count of %zu bytes", rn); r[0] = (uint8_t)(fifo_n >> 8); r[1] = (uint8_t)fifo_n; }
    else { size_t k = rn < fifo_n ? rn : fifo_n; memset(r, 0xFF, rn); take(r, k); }
    bytes_took(wn + rn + 1);
    return ESP_OK;
}

// ── the checks ──
static void plug_in(int what, int pin, int baud) {
    plug = what; mod_pin = pin; mod_baud = baud ? baud : 9600; plugged_at = T;
    rx_sec = rx_i = 0; fifo_n = 0; fifo_sec = 0; last_xfer = 0; lc_ask = 0; lc_asleep = lc_stuck = mtk_shy = false;
}

/// Finds the module, then listens for a minute: every sentence must come through, once and whole.
static void finds(const char *what, const char *want, int64_t max_ms) {
    int64_t t0 = T;
    bool ok = qwiic_gps_find(1);
    int64_t took = (T - t0) / 1000;
    CHECK(ok, "%s not found", what);
    if (!ok) return;
    CHECK(!strcmp(qwiic_gps_name(), want), "named \"%s\", not \"%s\"", qwiic_gps_name(), want);
    CHECK(took <= max_ms, "%s took %lld ms", what, (long long)took);
    nmea_line_t l = { .len = 0 };
    int good = 0, last = -1, missed = 0;
    int64_t worst = 0;
    wrong_steps = 0;
    for (int64_t until = T + 60000000; T < until;) {
        const uint8_t *d;
        int64_t before = T;
        int n = qwiic_gps_read(&d, 100);
        CHECK(n >= 0, "read failed");
        CHECK(T - before < 1200000, "one read took %lld ms", (long long)(T - before) / 1000);
        for (int i = 0; i < n; i++) {
            if (!nmea_feed(&l, d[i])) continue;
            good++;
            if (strncmp(l.buf, "$GNGGA,", 7)) continue;
            int hms = atoi(l.buf + 7) - 100000, s = hms / 100 * 60 + hms % 100;
            if (last >= 0 && s != last + 1) missed++;
            last = s;
            int64_t age = T - (plugged_at + PHASE + (int64_t)s * 1000000);
            if (age > worst) worst = age;
        }
    }
    printf("%-34s %-32s found in %5lld ms, %3d sentences a minute, GGA at most %4lld ms old\n", what, qwiic_gps_name(),
           (long long)took, good, (long long)worst / 1000);
    CHECK(good >= 59 * (casic ? 14 : 8) && !missed, "%d sentences, %d seconds missing", good, missed);
    CHECK(worst < 1000000, "%s: a position %lld ms old", what, (long long)worst / 1000);
    CHECK(!wrong_steps, "%d transfers too close together", wrong_steps);
    qwiic_gps_close();
    CHECK(!uart_on && !bus_on && !*qwiic_gps_name(), "still open");
}

static void nothing(const char *what, int64_t max_ms) {
    int64_t t0 = T;
    CHECK(!qwiic_gps_find(1), "%s taken for a GPS: %s", what, qwiic_gps_name());
    int64_t took = (T - t0) / 1000;
    printf("%-34s %-32s in %5lld ms\n", what, "nothing", (long long)took);
    CHECK(took <= max_ms, "%s took %lld ms", what, (long long)took);
    CHECK(!uart_on && !bus_on && !*qwiic_gps_name(), "still open");
    const uint8_t *d;
    CHECK(qwiic_gps_read(&d, 10) == -1, "read from nothing");
}

int main(void) {
    T = 5000000;
    static const int BAUDS[] = { 9600, 4800, 19200, 38400, 57600, 115200, 230400, 256000, 460800 };
    plug_in(EMPTY, 0, 0); nothing("empty port", 6000);
    // A DL18Z6A: 9600 baud as it comes (the rate tried first at boot), 256000 the most its chip does. Its TXD goes to GPIO 12, or to 11.
    casic = true;
    plug_in(UART_MOD, 12, 9600); finds("DL18Z6A", "UART on GPIO 12, 9600 baud", 1500);
    plug_in(UART_MOD, 11, 9600); finds("DL18Z6A, TXD on GPIO 11", "UART on GPIO 11, 9600 baud", 4000);
    plug_in(UART_MOD, 12, 256000); finds("DL18Z6A at 256000", "UART on GPIO 12, 256000 baud", 23000);
    casic = false;
    for (int pin = 12; pin >= 11; pin--)
        for (size_t i = 0; i < sizeof(BAUDS) / sizeof(BAUDS[0]); i++) {
            char what[60], want[60];
            snprintf(what, sizeof(what), "UART module, GPIO %d, %d", pin, BAUDS[i]);
            snprintf(want, sizeof(want), "UART on GPIO %d, %d baud", pin, BAUDS[i]);
            plug_in(UART_MOD, pin, BAUDS[i]);
            finds(what, want, 23000);
        }
    plug_in(SIM_UBLOX, 0, 0); finds("u-blox", "u-blox on I2C 0x42", 9000);
    plug_in(SIM_MTK, 0, 0); finds("MediaTek", "MediaTek on I2C 0x10", 9000);
    plug_in(SIM_LC76G, 0, 0); finds("LC76G", "Quectel LC76G on I2C 0x50", 12000);
    plug_in(SIM_LC76G, 0, 0); lc_stuck = true; finds("LC76G answering at 0x54 only", "Quectel LC76G on I2C 0x50", 12000);
    plug_in(SIM_LC76G, 0, 0); T += 30000000; fill(); CHECK(lc_asleep, "not asleep");
    T += 1000000; finds("LC76G asleep, unread for 31 s", "Quectel LC76G on I2C 0x50", 20000);

    plug_in(NOISE, 12, 9600); nothing("noise on GPIO 12", 40000);
    plug_in(NOISE, 11, 115200); nothing("noise on GPIO 11", 40000);
    plug_in(SCL_LOW, 0, 0); nothing("GPIO 12 held low", 6000);
    plug_in(OTHER_10, 0, 0); nothing("another device at 0x10", 10000);
    plug_in(EEPROM_8, 0, 0); nothing("a memory chip at 0x50-0x57", 6000);
    CHECK(!eeprom_written, "%d writes into it", eeprom_written);

    // Unplugged while running: it goes quiet and isn't an error loop; then another kind is found.
    plug_in(SIM_UBLOX, 0, 0);
    CHECK(qwiic_gps_find(1), "u-blox");
    plug_in(EMPTY, 0, 0);
    const uint8_t *d;
    int64_t t0 = T;
    for (int i = 0; i < 100; i++) CHECK(qwiic_gps_read(&d, 100) <= 0, "an unplugged module talks");
    CHECK(T - t0 >= 4000000, "spins when unplugged: 100 reads in %lld ms", (long long)(T - t0) / 1000);
    plug_in(UART_MOD, 12, 38400); finds("swapped for a UART module", "UART on GPIO 12, 38400 baud", 23000);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
