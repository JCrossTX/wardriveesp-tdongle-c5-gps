// The T-Dongle C5's Qwiic port as a GPS port, see qwiic_gps.h.
//
// LilyGO wired UART0 to the connector, so both kinds of GPS turn up there: UART modules (their TX on either signal
// wire, depending on the cable), and Qwiic / STEMMA QT boards, which are I2C. The order they are looked for in matters:
// a UART module drives its TX wire high, and an I2C clock on that wire would pull against it. So the board only
// listens first. A UART module talks every second from power-up; an I2C one never does until it is asked. I2C is tried
// once both wires have stayed silent.
// SPDX-License-Identifier: MIT
#include "qwiic_gps.h"

#if QWIIC_GPS

#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nmea.h"

#define UART_RX_BUF  2048
#define SILENT_MS    2500   // a module says something at least once a second
#define NOISE_BYTES  8      // fewer than this in SILENT_MS isn't a module talking (a wire held low, plugging it in)
#define BAUD_MS      2200   // one baud rate: two of the module's one-second bursts, wherever the first one started

#define I2C_DRAIN_MS 6000   // the longest an I2C module takes to hand over what it saved up before it was found
#define I2C_HZ       100000 // every module here runs at it, and it is safe through the 499 ohm resistor in the SDA line
#define I2C_XFER_MS  500    // an LC76G holds the clock for up to about 200 ms while it gets an answer ready
#define I2C_WAIT_US  100000 // how long one clock may be held; the C5's limit is about this

// 256000 is the most an AT6558R does (the DL18Z6A, ATGM336H and L76K); 230400 is too far from it to read it.
static const int BAUDS[] = { 9600, 38400, 115200, 57600, 19200, 4800, 230400, 256000, 460800 };

enum { NONE, ON_UART, UBLOX, MTK, LC76G };
// The I2C modules. Gaps in ms before the next read: after one that brought text, and after one that didn't. `talk`:
// how long one that answers has to say one good sentence.
static const struct { const char *name; uint8_t addr; uint16_t gap, idle, talk; } I2C_MODULES[] = {
    [UBLOX] = { "u-blox",        0x42, 0,  50,  3000 },
    [MTK]   = { "MediaTek",      0x10, 20, 200, 3000 },   // it needs 2 ms to put the next packet out
    [LC76G] = { "Quectel LC76G", 0x50, 20, 200, 8000 },   // it may have to be woken first
};

static int s_on = NONE;
static uart_port_t s_port;
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;           // the module; an LC76G's command address
static i2c_master_dev_handle_t s_lc_rd, s_lc_wr;   // and its other two
static uint32_t s_next;                         // the I2C module's next read is due then
static int s_empty;                             // LC76G: reads in a row that brought nothing
static bool s_behind;                           // see qwiic_gps_behind
static char s_name[40];
static int s_last_baud;                         // the module's, tried first when it has to be found again
static uint8_t s_buf[512];

static uint32_t ms_now(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

const char *qwiic_gps_name(void) { return s_on == NONE ? "" : s_name; }
bool qwiic_gps_behind(void) { return s_behind; }

/// Both signal wires as inputs with a pull-up, disconnected from every peripheral.
static void pins_idle(void) {
    gpio_reset_pin(QWIIC_TX_SDA);
    gpio_reset_pin(QWIIC_RX_SCL);
}

// ── UART ──

static void uart_listen_on(int rx, int baud) {
    pins_idle();
    uart_set_baudrate(s_port, (uint32_t)baud);
    uart_set_pin(s_port, UART_PIN_NO_CHANGE, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);   // never transmits
    gpio_pullup_en(rx);
    uart_flush_input(s_port);
}

/// Listens for up to `ms`: true at the first good NMEA sentence. `heard` counts every byte, good or not.
static bool uart_hears_nmea(uint32_t ms, size_t *heard) {
    nmea_line_t line = { .len = 0 };
    for (uint32_t t0 = ms_now(); ms_now() - t0 < ms;) {
        int n = uart_read_bytes(s_port, s_buf, 64, pdMS_TO_TICKS(50));
        if (n > 0) *heard += (size_t)n;
        for (int i = 0; i < n; i++) if (nmea_feed(&line, s_buf[i])) return true;
    }
    return false;
}

static bool uart_found(int rx, int baud) {
    s_on = ON_UART;
    s_last_baud = baud;
    snprintf(s_name, sizeof(s_name), "UART on GPIO %d, %d baud", rx, baud);
    return true;
}

/// `talking`: something uses the wires, so this isn't an I2C bus.
static bool uart_find(bool *talking) {
    *talking = false;
    const uart_config_t cfg = {
        .baud_rate = 9600, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
#if CONFIG_UART_ISR_IN_IRAM
    const int intr = ESP_INTR_FLAG_IRAM;
#else
    const int intr = 0;
#endif
    if (uart_driver_install(s_port, UART_RX_BUF, 0, 0, NULL, intr) != ESP_OK) { *talking = true; return false; }
    uart_param_config(s_port, &cfg);
    const int first = s_last_baud ? s_last_baud : BAUDS[0];
    const int pins[] = { QWIIC_RX_SCL, QWIIC_TX_SDA };
    for (size_t p = 0; p < 2; p++) {
        size_t heard = 0;
        uart_listen_on(pins[p], first);
        if (uart_hears_nmea(SILENT_MS, &heard)) return uart_found(pins[p], first);
        if (heard < NOISE_BYTES) continue;
        *talking = true;
        for (size_t b = 0; b < sizeof(BAUDS) / sizeof(BAUDS[0]); b++) {
            if (BAUDS[b] == first) continue;
            uart_listen_on(pins[p], BAUDS[b]);
            if (uart_hears_nmea(BAUD_MS, &heard)) return uart_found(pins[p], BAUDS[b]);
        }
    }
    uart_driver_delete(s_port);
    return false;
}

// ── I2C ── Each read function: bytes of text put in s_buf, 0 = nothing waiting, -1 = no answer.

static bool put(i2c_master_dev_handle_t d, const void *b, size_t n) { return i2c_master_transmit(d, b, n, I2C_XFER_MS) == ESP_OK; }
static bool get(i2c_master_dev_handle_t d, void *b, size_t n) { return i2c_master_receive(d, b, n, I2C_XFER_MS) == ESP_OK; }
static bool answers(uint8_t addr) { return i2c_master_probe(s_bus, addr, I2C_XFER_MS) == ESP_OK; }

/// Takes the filler byte out of the n bytes read.
static int unfill(size_t n, uint8_t filler) {
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (s_buf[i] != filler) s_buf[k++] = s_buf[i];
    return (int)k;
}

/// u-blox: how much text waits is at 0xFD-0xFE, high byte first; the text itself at 0xFF, with 0xFF when it runs out.
static int ublox_read(void) {
    static const uint8_t COUNT = 0xFD, STREAM = 0xFF;
    uint8_t c[2];
    if (i2c_master_transmit_receive(s_dev, &COUNT, 1, c, 2, I2C_XFER_MS) != ESP_OK) return -1;
    size_t n = (size_t)c[0] << 8 | c[1];
    if (!n) return 0;
    s_behind = n > sizeof(s_buf);
    if (s_behind) n = sizeof(s_buf);
    if (i2c_master_transmit_receive(s_dev, &STREAM, 1, s_buf, n, I2C_XFER_MS) != ESP_OK) return -1;
    return unfill(n, 0xFF);
}

/// MediaTek (PA1010D, XA1110, L76-L): plain reads of its 255-byte buffer, 0x0A where there is nothing to say. The
/// filler can land inside a sentence too, so every 0x0A goes; the CR before it ends the sentence. (Quectel L76-L&L96
/// I2C Application Note, 2.3.)
static int mtk_read(void) {
    if (!get(s_dev, s_buf, 255)) return -1;
    int n = unfill(255, 0x0A);
    s_behind = n > 200;   // a full packet, less its line ends
    return n;
}

// LC76G (Quectel LC26G(AB)&LC76G Series I2C Application Note): commands go to 0x50, answers come from 0x54, text for it
// goes to 0x58; every step is its own transfer (a repeated start upsets it) with 10 ms between them. The recovery and
// the wake-up are Waveshare's LC76G_RPI_I2C, by way of slickrick773's ESP32-C5-BSP (MIT), which ran them on hardware.
#define LC_RD  0x54
#define LC_WR  0x58
#define LC_STEP() vTaskDelay(pdMS_TO_TICKS(10) + 1)   // a delay of n ticks can be almost one tick short

static bool lc_cmd(uint32_t reg, uint32_t len) {
    const uint8_t b[8] = { (uint8_t)reg, (uint8_t)(reg >> 8), (uint8_t)(reg >> 16), (uint8_t)(reg >> 24),
                           (uint8_t)len, (uint8_t)(len >> 8), (uint8_t)(len >> 16), (uint8_t)(len >> 24) };
    LC_STEP();
    return put(s_dev, b, sizeof(b));
}

static bool lc_len(uint32_t reg, uint32_t *len) {
    uint8_t b[4];
    if (!lc_cmd(reg, 4)) return false;
    LC_STEP();
    if (!get(s_lc_rd, b, sizeof(b))) return false;
    *len = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    return true;
}

static const uint8_t LC_ZERO = 0;

static bool lc_hello(void) {
    LC_STEP();
    if (put(s_dev, &LC_ZERO, 1)) return true;
    (void)put(s_lc_rd, &LC_ZERO, 1);   // stuck in the middle of an answer or asleep: a touch at its other addresses
    (void)put(s_lc_wr, &LC_ZERO, 1);
    return false;
}

static int lc76g_read(void) {
    uint32_t len;
    if (!lc_hello() || !lc_len(0xAA510008, &len) || len >= 35 * 1024) return -1;   // how much waits? (more isn't a length)
    if (!len) {
        if (++s_empty >= 8) {   // its sending side sleeps when nobody read it in time; being sent a byte wakes it
            s_empty = 0;
            uint32_t room;
            if (lc_hello() && lc_len(0xAA510004, &room) && room && lc_cmd(0xAA531000, 1)) { LC_STEP(); (void)put(s_lc_wr, &LC_ZERO, 1); }
        }
        return 0;
    }
    s_empty = 0;
    s_behind = len > sizeof(s_buf);
    if (s_behind) len = sizeof(s_buf);
    if (!lc_cmd(0xAA512000, len)) return -1;    // send that many
    LC_STEP();
    return get(s_lc_rd, s_buf, len) ? (int)len : -1;
}

static bool i2c_add(uint8_t addr, i2c_master_dev_handle_t *d) {
    const i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = I2C_HZ,
                                     .scl_wait_us = I2C_WAIT_US };
    return i2c_master_bus_add_device(s_bus, &dc, d) == ESP_OK;
}

static void i2c_drop(i2c_master_dev_handle_t *d) {
    if (*d) i2c_master_bus_rm_device(*d);
    *d = NULL;
}

static void i2c_drop_all(void) { i2c_drop(&s_dev); i2c_drop(&s_lc_rd); i2c_drop(&s_lc_wr); }

static void i2c_close(void) {
    i2c_drop_all();
    if (s_bus) i2c_del_master_bus(s_bus);
    s_bus = NULL;
}

static bool i2c_there(int kind) {
    if (kind != LC76G) return answers(I2C_MODULES[kind].addr);
    // An LC76G answers at whichever of its addresses it is busy with. Its first command is a write, so not to 0x50 when
    // that is a memory chip: the ones with several banks answer at the next addresses too. A single-bank one can't be
    // told apart.
    for (uint8_t a = 0x51; a <= 0x53; a++) if (answers(a)) return false;
    return answers(I2C_MODULES[kind].addr) || answers(LC_RD) || answers(LC_WR);
}

static bool i2c_find(void) {
    pins_idle();
    gpio_input_enable(QWIIC_RX_SCL);
    vTaskDelay(pdMS_TO_TICKS(20));
    if (!gpio_get_level(QWIIC_RX_SCL)) return false;   // held low: no bus to use (a module without power, a short)
    const i2c_master_bus_config_t bc = {
        .i2c_port = I2C_NUM_0, .sda_io_num = QWIIC_TX_SDA, .scl_io_num = QWIIC_RX_SCL, .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,   // the board has none; Qwiic modules bring theirs
    };
    if (i2c_new_master_bus(&bc, &s_bus) != ESP_OK) { s_bus = NULL; return false; }
    i2c_master_bus_reset(s_bus);   // a reboot in the middle of a read leaves the module holding SDA for the rest of it
    for (int kind = UBLOX; kind <= LC76G; kind++) {
        if (!i2c_there(kind)) continue;
        if (i2c_add(I2C_MODULES[kind].addr, &s_dev) &&
            (kind != LC76G || (i2c_add(LC_RD, &s_lc_rd) && i2c_add(LC_WR, &s_lc_wr)))) {
            nmea_line_t line = { .len = 0 };
            s_on = kind;
            s_next = ms_now();
            s_empty = 0;
            for (uint32_t t0 = ms_now(); ms_now() - t0 < I2C_MODULES[kind].talk;) {
                const uint8_t *d;
                int n = qwiic_gps_read(&d, 200);
                for (int i = 0; i < n; i++) {
                    if (!nmea_feed(&line, d[i])) continue;
                    snprintf(s_name, sizeof(s_name), "%s on I2C 0x%02X", I2C_MODULES[kind].name, I2C_MODULES[kind].addr);
                    // It kept what it said while nobody read it: old positions, not to be taken for new ones.
                    for (t0 = ms_now(); ms_now() - t0 < I2C_DRAIN_MS && qwiic_gps_read(&d, 30) > 0;) {}
                    return true;
                }
            }
            s_on = NONE;
        }
        i2c_drop_all();   // something else that lives at this address
    }
    i2c_close();
    return false;
}

// ── both ──

bool qwiic_gps_find(int uart_port) {
    qwiic_gps_close();
    s_port = (uart_port_t)uart_port;
    esp_log_level_set("i2c.master", ESP_LOG_NONE);   // no answer is an answer here, not an error to log every time
    bool talking;
    if (uart_find(&talking)) return true;
    if (!talking && i2c_find()) return true;
    pins_idle();
    return false;
}

int qwiic_gps_read(const uint8_t **data, uint32_t ms) {
    *data = s_buf;
    s_behind = false;
    if (s_on == NONE) return -1;
    if (s_on == ON_UART) {   // the first byte, waiting for it, then what came with it
        if (uart_read_bytes(s_port, s_buf, 1, pdMS_TO_TICKS(ms)) != 1) return 0;
        int more = uart_read_bytes(s_port, s_buf + 1, sizeof(s_buf) - 1, 0);
        s_behind = more == (int)sizeof(s_buf) - 1;
        return 1 + (more > 0 ? more : 0);
    }
    for (uint32_t t0 = ms_now();; vTaskDelay(1)) {
        if ((int32_t)(ms_now() - s_next) >= 0) {
            int n = s_on == UBLOX ? ublox_read() : s_on == MTK ? mtk_read() : lc76g_read();
            bool more = n > 0 && (s_on != LC76G || s_behind);   // an LC76G says when that was all
            s_next = ms_now() + (more ? I2C_MODULES[s_on].gap : I2C_MODULES[s_on].idle);
            if (n) return n;
        }
        if (ms_now() - t0 >= ms) return 0;
    }
}

void qwiic_gps_close(void) {
    if (s_on == ON_UART) uart_driver_delete(s_port);
    i2c_close();
    s_on = NONE;
    s_name[0] = '\0';
    pins_idle();
}

#endif  // QWIIC_GPS
