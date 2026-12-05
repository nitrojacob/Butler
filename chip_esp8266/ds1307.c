#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <esp_log.h>
#include <esp_system.h>

#include <driver/i2c.h>

#include "board_cfg.h"
#include "ds1307.h"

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

static const char *TAG = "ds1307";

enum {
  DS1307_STATE_UNINIT = 0,
  DS1307_STATE_ABSENT,
  DS1307_STATE_PRESENT,
  DS1307_STATE_VALID,
};

static uint8_t ds1307_state = DS1307_STATE_UNINIT;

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

  registers[DS1307_SEC_ADDR] = DECIMAL_2_BCD(sec) & 0x7f;     /* Clear CH bit */
  registers[DS1307_MIN_ADDR] = DECIMAL_2_BCD(tm->tm_min);
  registers[DS1307_HR_ADDR] = DECIMAL_2_BCD(tm->tm_hour) & 0x3f; /* 24 hour mode */
  registers[DS1307_DAY_ADDR] = DECIMAL_2_BCD(wday);
  registers[DS1307_DATE_ADDR] = DECIMAL_2_BCD(tm->tm_mday);
  registers[DS1307_MONTH_ADDR] = DECIMAL_2_BCD(mon);
  registers[DS1307_YEAR_ADDR] = DECIMAL_2_BCD(year);
  return true;
}

static esp_err_t ds1307_set(unsigned char address, unsigned char data)
{
  unsigned char buff[] = {DS1307, address, data};
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();

  i2c_master_start(cmd);
  i2c_master_write(cmd, buff, sizeof(buff), 1);
  i2c_master_stop(cmd);

  esp_err_t ret = i2c_master_cmd_begin(I2C_NUM_0, cmd, DS1307_I2C_TIMEOUT_MS / portTICK_RATE_MS);
  i2c_cmd_link_delete(cmd);
  return ret;
}

static esp_err_t ds1307_read_regs(uint8_t registers[7])
{
  unsigned char buff[] = {DS1307, 0};
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();

  i2c_master_start(cmd);
  i2c_master_write(cmd, buff, sizeof(buff), 1);
  i2c_master_stop(cmd);
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, DS1307 | 0x01, 1);
  i2c_master_read(cmd, registers, 7, I2C_MASTER_LAST_NACK);
  i2c_master_stop(cmd);

  esp_err_t ret = i2c_master_cmd_begin(I2C_NUM_0, cmd, DS1307_I2C_TIMEOUT_MS / portTICK_RATE_MS);
  i2c_cmd_link_delete(cmd);
  return ret;
}

void ds1307_init(void)
{
  if (ds1307_state == DS1307_STATE_UNINIT) {
    i2c_config_t i2c_cfg = {0};
    ESP_ERROR_CHECK(i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER));
    i2c_cfg.mode = I2C_MODE_MASTER;
    i2c_cfg.scl_io_num = BOARD_CFG_GPIO_I2C_SCL;
    i2c_cfg.scl_pullup_en = 1;
    i2c_cfg.sda_io_num = BOARD_CFG_GPIO_I2C_SDA;
    i2c_cfg.sda_pullup_en = 1;
    i2c_cfg.clk_stretch_tick = 300;
    ESP_ERROR_CHECK(i2c_param_config(I2C_NUM_0, &i2c_cfg));
  }

  ds1307_state = DS1307_STATE_ABSENT;

  /* Disable square wave output; still attempt read in case first I2C op after pin init glitched */
  esp_err_t ctrl_ret = ds1307_set(DS1307_CONTROL_ADDR, 0x00);

  uint8_t regs[7] = {0};
  esp_err_t read_ret = ds1307_read_regs(regs);
  if (read_ret != ESP_OK) {
    ESP_LOGW(TAG, "DS1307 probe failed (ctrl=%d, read=%d)", ctrl_ret, read_ret);
    return;
  }

  if (ctrl_ret != ESP_OK) {
    ds1307_set(DS1307_CONTROL_ADDR, 0x00);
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

  unsigned char buff[9] = {DS1307, 0};
  if (!ds1307_encode_regs(tm, &(buff[2]))) {
    return ESP_ERR_INVALID_ARG;
  }

  i2c_cmd_handle_t cmd = i2c_cmd_link_create();

  i2c_master_start(cmd);
  i2c_master_write(cmd, buff, sizeof(buff), true);
  i2c_master_stop(cmd);

  esp_err_t ret = i2c_master_cmd_begin(I2C_NUM_0, cmd, DS1307_I2C_TIMEOUT_MS / portTICK_RATE_MS);
  i2c_cmd_link_delete(cmd);

  if (ret == ESP_OK) {
    ds1307_state = DS1307_STATE_VALID;
  }

  return ret;
}
