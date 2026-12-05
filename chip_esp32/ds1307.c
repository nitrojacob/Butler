/*
 * esp32/ds1307.c
 * ESP32-specific implementation of the DS1307 RTC interface.
 * Mirrors the behaviour of chip_esp8266/ds1307.c using esp-idf's I2C API.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <esp_log.h>
#include <driver/i2c_master.h>
#include "board_cfg.h"
#include "ds1307.h"

static const char *TAG = "ds1307";

/* master bus and device handles for new i2c_master API */
static i2c_master_bus_handle_t i2c_bus = NULL;
static i2c_master_dev_handle_t i2c_dev = NULL;

enum {
    DS1307_STATE_UNINIT = 0,
    DS1307_STATE_ABSENT,
    DS1307_STATE_PRESENT,
    DS1307_STATE_VALID,
};

static uint8_t ds1307_state = DS1307_STATE_UNINIT;

#define DS1307                  0xd0
#define DS1307_SEC_ADDR         0x00
#define DS1307_MIN_ADDR         0x01
#define DS1307_HR_ADDR          0x02
#define DS1307_DAY_ADDR         0x03
#define DS1307_DATE_ADDR        0x04
#define DS1307_MONTH_ADDR       0x05
#define DS1307_YEAR_ADDR        0x06
#define DS1307_CONTROL_ADDR     0x07
#define DS1307_I2C_TIMEOUT_MS   100
#define BCD_2_DECIMAL(x)        (((x) >> 4) * 10 + ((x) & 0x0f))
#define DECIMAL_2_BCD(x)        ((((x) / 10) << 4) | ((x) % 10))
#define IS_VALID_BCD(x)         ((((x) >> 4) <= 9) && (((x) & 0x0f) <= 9))

static bool ds1307_decode_regs(const uint8_t registers[7], struct tm *tm)
{
    if ((registers[DS1307_SEC_ADDR] & 0x80) || (registers[DS1307_HR_ADDR] & 0x40)) {
        return false;
    }

    uint8_t sec_bcd = registers[DS1307_SEC_ADDR] & 0x7f;
    uint8_t min_bcd = registers[DS1307_MIN_ADDR] & 0x7f;
    uint8_t hr_bcd = registers[DS1307_HR_ADDR] & 0x3f;
    uint8_t day_bcd = registers[DS1307_DAY_ADDR] & 0x07;
    uint8_t date_bcd = registers[DS1307_DATE_ADDR] & 0x3f;
    uint8_t mon_bcd = registers[DS1307_MONTH_ADDR] & 0x1f;
    uint8_t year_bcd = registers[DS1307_YEAR_ADDR];

    if (!IS_VALID_BCD(sec_bcd) || !IS_VALID_BCD(min_bcd) || !IS_VALID_BCD(hr_bcd) ||
        !IS_VALID_BCD(day_bcd) || !IS_VALID_BCD(date_bcd) ||
        !IS_VALID_BCD(mon_bcd) || !IS_VALID_BCD(year_bcd)) {
        return false;
    }

    uint8_t sec = BCD_2_DECIMAL(sec_bcd);
    uint8_t min = BCD_2_DECIMAL(min_bcd);
    uint8_t hour = BCD_2_DECIMAL(hr_bcd);
    uint8_t wday = BCD_2_DECIMAL(day_bcd);
    uint8_t mday = BCD_2_DECIMAL(date_bcd);
    uint8_t mon = BCD_2_DECIMAL(mon_bcd);
    uint8_t year = BCD_2_DECIMAL(year_bcd);

    if (sec > 59 || min > 59 || hour > 23 ||
        wday < 1 || wday > 7 || mday < 1 || mday > 31 ||
        mon < 1 || mon > 12 || year > 99) {
        return false;
    }

    if (tm != NULL) {
        tm->tm_sec = sec;
        tm->tm_min = min;
        tm->tm_hour = hour;
        tm->tm_wday = wday - 1;
        tm->tm_mday = mday;
        tm->tm_mon = mon - 1;
        tm->tm_year = year + 100;
        tm->tm_yday = 0;
        tm->tm_isdst = 0;
    }
    return true;
}

static bool ds1307_encode_regs(const struct tm *tm, uint8_t registers[7])
{
    if (tm == NULL) {
        return false;
    }
    if (tm->tm_year < 100 || tm->tm_year > 199 ||
        tm->tm_mon < 0 || tm->tm_mon > 11 ||
        tm->tm_mday < 1 || tm->tm_mday > 31 ||
        tm->tm_hour < 0 || tm->tm_hour > 23 ||
        tm->tm_min < 0 || tm->tm_min > 59 ||
        tm->tm_sec < 0 || tm->tm_sec > 60 ||
        tm->tm_wday < 0 || tm->tm_wday > 6) {
        return false;
    }

    int sec = (tm->tm_sec > 59) ? 59 : tm->tm_sec;
    int year = tm->tm_year - 100;
    int mon = tm->tm_mon + 1;
    int wday = tm->tm_wday + 1;

    registers[DS1307_SEC_ADDR] = DECIMAL_2_BCD(sec) & 0x7f;         /* Clear CH bit */
    registers[DS1307_MIN_ADDR] = DECIMAL_2_BCD(tm->tm_min);
    registers[DS1307_HR_ADDR] = DECIMAL_2_BCD(tm->tm_hour) & 0x3f;  /* 24 hour mode */
    registers[DS1307_DAY_ADDR] = DECIMAL_2_BCD(wday);
    registers[DS1307_DATE_ADDR] = DECIMAL_2_BCD(tm->tm_mday);
    registers[DS1307_MONTH_ADDR] = DECIMAL_2_BCD(mon);
    registers[DS1307_YEAR_ADDR] = DECIMAL_2_BCD(year);
    return true;
}

static esp_err_t ds1307_set(unsigned char address, unsigned char data)
{
    if (i2c_dev == NULL) {
        ESP_LOGW(TAG, "ds1307_set: i2c device not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t out[2] = { address, data };
    esp_err_t ret = i2c_master_transmit(i2c_dev, out, sizeof(out), DS1307_I2C_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "ds1307_set: i2c_master_transmit returned %d", ret);
    }
    return ret;
}

static esp_err_t ds1307_read_regs(uint8_t registers[7])
{
    if (i2c_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t start_addr = 0x00;
    return i2c_master_transmit_receive(i2c_dev, &start_addr, 1, registers, 7, DS1307_I2C_TIMEOUT_MS);
}

void ds1307_init(void)
{
    if (ds1307_state == DS1307_STATE_UNINIT) {
        i2c_master_bus_config_t bus_cfg = {0};
        bus_cfg.i2c_port = I2C_NUM_0;
        /* Use board-configured SDA/SCL pins */
        bus_cfg.sda_io_num = BOARD_CFG_GPIO_I2C_SDA;
        bus_cfg.scl_io_num = BOARD_CFG_GPIO_I2C_SCL;
        bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
        bus_cfg.glitch_ignore_cnt = 7;
        bus_cfg.intr_priority = 0;
        bus_cfg.trans_queue_depth = 0;
        bus_cfg.flags.enable_internal_pullup = 1;
        bus_cfg.flags.allow_pd = 0;

        esp_err_t err = i2c_new_master_bus(&bus_cfg, &i2c_bus);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "i2c_new_master_bus failed: %d", err);
            return;
        }

        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = (DS1307 >> 1),
            .scl_speed_hz = 100000,
            .scl_wait_us = 0,
            .flags.disable_ack_check = 0,
        };

        err = i2c_master_bus_add_device(i2c_bus, &dev_cfg, &i2c_dev);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "i2c_master_bus_add_device failed: %d", err);
            i2c_del_master_bus(i2c_bus);
            i2c_bus = NULL;
            return;
        }
    }

    ds1307_state = DS1307_STATE_ABSENT;

    /* Probe device and disable square wave output; skip further I2C if absent */
    if (ds1307_set(DS1307_CONTROL_ADDR, 0x00) != ESP_OK) {
        return;
    }

    uint8_t regs[7] = {0};
    if (ds1307_read_regs(regs) != ESP_OK) {
        return;
    }

    ds1307_state = ds1307_decode_regs(regs, NULL) ? DS1307_STATE_VALID : DS1307_STATE_PRESENT;

    /* Ensure 24-hour mode on first boot (12-hr time is not trusted) */
    if (regs[DS1307_HR_ADDR] & 0x40) {
        ds1307_set(DS1307_HR_ADDR, 0x00);
    }

    /* Start RTC oscillator on first boot even if halted (CH == 1) */
    if (regs[DS1307_SEC_ADDR] & 0x80) {
        ds1307_set(DS1307_SEC_ADDR, 0x00);
        ds1307_state = DS1307_STATE_PRESENT;
    }
}

esp_err_t ds1307_get_time(struct tm *tm)
{
    if (tm == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (ds1307_state < DS1307_STATE_PRESENT) {
        return ESP_ERR_NOT_FOUND;
    }
    if (ds1307_state != DS1307_STATE_VALID) {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t registers[7] = {0};
    esp_err_t ret = ds1307_read_regs(registers);
    if (ret != ESP_OK) {
        return ret;
    }

    if (!ds1307_decode_regs(registers, tm)) {
        ds1307_state = DS1307_STATE_PRESENT;
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

esp_err_t ds1307_set_time(struct tm *tm)
{
    if (ds1307_state < DS1307_STATE_PRESENT) {
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t out[8] = {0};
    if (!ds1307_encode_regs(tm, &(out[1]))) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = i2c_master_transmit(i2c_dev, out, sizeof(out), DS1307_I2C_TIMEOUT_MS);
    if (ret == ESP_OK) {
        ds1307_state = DS1307_STATE_VALID;
    }
    return ret;
}
