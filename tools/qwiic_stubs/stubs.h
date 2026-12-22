// The part of ESP-IDF that main/qwiic_gps.c uses, for tools/qwiic_gps_test.c, which plays the hardware behind it.
// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONFIG_WARDRIVEESP_BOARD_TDONGLE_C5 1
#define CONFIG_WARDRIVEESP_GPS_ENABLE 1

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NOT_FOUND = 0x105 };
#define ESP_INTR_FLAG_IRAM 0
#define ESP_LOG_NONE 0
#define esp_log_level_set(tag, level) ((void)0)

int64_t esp_timer_get_time(void);
#define pdMS_TO_TICKS(ms) ((ms) / 10)   // the 100 Hz tick
void vTaskDelay(uint32_t ticks);

esp_err_t gpio_reset_pin(int pin);
esp_err_t gpio_pullup_en(int pin);
esp_err_t gpio_input_enable(int pin);
int gpio_get_level(int pin);

typedef int uart_port_t;
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; } uart_config_t;
enum { UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1, UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT };
#define UART_PIN_NO_CHANGE (-1)
esp_err_t uart_driver_install(uart_port_t p, int rx, int tx, int q, void *qh, int flags);
esp_err_t uart_driver_delete(uart_port_t p);
esp_err_t uart_param_config(uart_port_t p, const uart_config_t *c);
esp_err_t uart_set_baudrate(uart_port_t p, uint32_t baud);
esp_err_t uart_set_pin(uart_port_t p, int tx, int rx, int rts, int cts);
esp_err_t uart_flush_input(uart_port_t p);
int uart_read_bytes(uart_port_t p, void *buf, uint32_t len, uint32_t ticks);

typedef struct bus *i2c_master_bus_handle_t;
typedef struct dev *i2c_master_dev_handle_t;
enum { I2C_NUM_0, I2C_CLK_SRC_DEFAULT, I2C_ADDR_BIT_LEN_7 };
typedef struct {
    int i2c_port, sda_io_num, scl_io_num, clk_source, glitch_ignore_cnt;
    struct { uint32_t enable_internal_pullup : 1; } flags;
} i2c_master_bus_config_t;
typedef struct { int dev_addr_length; uint16_t device_address; uint32_t scl_speed_hz, scl_wait_us; } i2c_device_config_t;
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *b);
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t b);
esp_err_t i2c_master_bus_reset(i2c_master_bus_handle_t b);
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t b, const i2c_device_config_t *c, i2c_master_dev_handle_t *d);
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t d);
esp_err_t i2c_master_probe(i2c_master_bus_handle_t b, uint16_t addr, int ms);
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t d, const uint8_t *b, size_t n, int ms);
esp_err_t i2c_master_receive(i2c_master_dev_handle_t d, uint8_t *b, size_t n, int ms);
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t d, const uint8_t *w, size_t wn, uint8_t *r, size_t rn, int ms);
