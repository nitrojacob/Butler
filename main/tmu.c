/*
 * Time management unit (tmu) built on top of the time.h standard library
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <string.h>

#include <sys/time.h>
#include <esp_log.h>
#include "stateProbe.h"
#include "board_cfg.h"
#ifdef BOARD_CFG_USE_DS1307
  #include "ds1307.h"
#endif /*BOARD_CFG_USE_DS1307*/

#include "tmu.h"


#ifdef BOARD_CFG_USE_DS1307
static volatile uint8_t rtcUpdatePending = 0;
#endif /*BOARD_CFG_USE_DS1307*/

#define TOKEN_GET "time/get"
#define TOKEN_SET "time/set"

static const char TAG[] = "tmu.c";

stateProbe_probe get, set;

static void tmu_get(const char* buffer, int length)
{
  (void)buffer;
  (void)length;
  time_t now;
  struct tm lnow;
  char buf[32];
  int len;
  time(&now);
  localtime_r(&now, &lnow);
  len = snprintf(buf, 32, "%s", asctime(&lnow));
  stateProbe_write(&get, buf, len);
}

void tmu_set(const char* buffer, int length)
{
  struct tm new_time = {0};
  char buf[32];

  if (length < 0 || (size_t)length >= sizeof(buf)) {
    ESP_LOGE(TAG, "Input time string is too long");
    return;
  }
  strncpy(buf, buffer, length);
  buf[length] = 0x0;

  if (strptime(buf, "%a %b %d %H:%M:%S %Y", &new_time) == NULL) {
    ESP_LOGE(TAG, "Failed to parse time string: %s", buf);
    return;
  }

  /* Convert struct tm to time_t */
  time_t new_timestamp = mktime(&new_time);
  if (new_timestamp == (time_t)-1) {
    ESP_LOGE(TAG, "Failed to convert time to timestamp");
    return;
  }

  /* Set system time */
  struct timeval tv;
  tv.tv_sec = new_timestamp;
  tv.tv_usec = 0;

  if (settimeofday(&tv, NULL) != 0) {
    ESP_LOGE(TAG, "Failed to set system time");
    return;
  }

  ESP_LOGI(TAG, "System time successfully set to: %s", buf);
  tmu_updateRTC();
}

void tmu_updateRTC(void)
{
#ifdef BOARD_CFG_USE_DS1307
  rtcUpdatePending = 1;
#endif /*BOARD_CFG_USE_DS1307*/
}

void tmu_processRTC(const struct tm *lnow)
{
#ifdef BOARD_CFG_USE_DS1307
  if (!rtcUpdatePending || lnow == NULL) {
    return;
  }
  if (lnow->tm_year < 100) {
    rtcUpdatePending = 0;
    return;
  }

  rtcUpdatePending = 0;
  struct tm tm_copy = *lnow;
  esp_err_t ret = ds1307_set_time(&tm_copy);
  if (ret == ESP_OK) {
    ESP_LOGI(TAG, "DS1307 updated: %04d-%02d-%02d %02d:%02d:%02d",
             lnow->tm_year + 1900, lnow->tm_mon + 1, lnow->tm_mday,
             lnow->tm_hour, lnow->tm_min, lnow->tm_sec);
  } else if (ret != ESP_ERR_NOT_FOUND) {
    rtcUpdatePending = 1;
    ESP_LOGW(TAG, "DS1307 update failed (%d); will retry", ret);
  }
#else
  (void)lnow;
#endif /*BOARD_CFG_USE_DS1307*/
}

int tmu_init(void)
{
  int ret = 0;
  setenv("TZ", "UTC-05:30", 1);
  tzset();

#ifdef BOARD_CFG_USE_DS1307
  struct tm rtc_tm = {0};
  rtcUpdatePending = 0;
  ds1307_init();
  esp_err_t err = ds1307_get_time(&rtc_tm);
  if (err == ESP_OK) {
    time_t rtc_ts = mktime(&rtc_tm);
    if (rtc_ts != (time_t)-1) {
      struct timeval timeval;
      timeval.tv_sec = rtc_ts;
      timeval.tv_usec = 0;
      settimeofday(&timeval, NULL);
      ESP_LOGW(TAG, "DS1307 time: %04d-%02d-%02d %02d:%02d:%02d",
               rtc_tm.tm_year + 1900, rtc_tm.tm_mon + 1, rtc_tm.tm_mday,
               rtc_tm.tm_hour, rtc_tm.tm_min, rtc_tm.tm_sec);
    }
    ret = 1;
  } else if (err == ESP_ERR_NOT_FOUND) {
    ESP_LOGW(TAG, "DS1307 not found");
    ret = 0;
  } else {
    ESP_LOGW(TAG, "DS1307 time invalid/halted");
    ret = 1;
  }
#endif /*BOARD_CFG_USE_DS1307*/
  stateProbe_register(&get, TOKEN_GET, tmu_get);
  stateProbe_register(&set, TOKEN_SET, tmu_set);
  return ret;
}