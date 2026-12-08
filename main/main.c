/**
 * Entry point and misc. other functions for Project Butler
 */
#include <stdio.h>
#include <time.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_event.h>
#include <esp_log.h>

#include <esp_netif.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#ifndef CONFIG_IDF_TARGET_ESP8266
  #include <esp_mac.h>  /*In ESP8266 the function esp_efuse_mac_get_default() is defined in esp_system.h*/
#endif
#include <nvs_flash.h>
#include <mqtt_client.h>

#include <driver/gpio.h>
#include "stateProbe.h"
#include "actuator.h"
#include "fota.h"
#include "tmu.h"
#include "nvCron.h"
#include "nvLogRing.h"
#include "comm.h"
#include "board_cfg.h"
#include "trap.h"
#include "sysStat.h"
#include "version.h"

static const char TAG[] = "main.c";
static volatile int lateInitCompleted = 0;
char device_uname[] = "BUTLER_XXXXXX_XXXXXX"; /*Altering format requires multiple changes*/

static void compute_device_uname(void)
{
  /*Get MAC address for unique service name*/
  uint8_t mac[8] = {0};
  esp_efuse_mac_get_default(mac);
  snprintf(device_uname, sizeof(device_uname), "BUTLER_%02x%02x%02x_%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/**
 * @brief Convert reset reason to string for logging
 */
static const char* get_reset_reason_string(void)
{
  static const char * const reasons[] = {
    [ESP_RST_UNKNOWN]   = "UNK",   /* Unknown */
    [ESP_RST_POWERON]   = "PWR",   /* Power-on */
    [ESP_RST_EXT]       = "EXT",   /* External */
    [ESP_RST_SW]        = "SW",    /* Software */
    [ESP_RST_PANIC]     = "PANIC", /* Panic */
    [ESP_RST_INT_WDT]   = "IWDT",  /* Interrupt Watchdog */
    [ESP_RST_TASK_WDT]  = "TWDT",  /* Task Watchdog */
    [ESP_RST_WDT]       = "WDT",   /* Watchdog */
    [ESP_RST_DEEPSLEEP] = "DSLP",  /* Deep Sleep */
    [ESP_RST_BROWNOUT]  = "BRN",   /* Brownout */
    [ESP_RST_SDIO]      = "SDIO",  /* SDIO */
#ifdef CONFIG_IDF_TARGET_ESP8266
    [ESP_RST_FAST_SW]   = "FSW",   /* Fast Software */
#endif
  };

  unsigned int reason = (unsigned int)esp_reset_reason();
  if (reason < (sizeof(reasons) / sizeof(reasons[0])) && reasons[reason] != NULL) {
    return reasons[reason];
  }
  return reasons[ESP_RST_UNKNOWN];
}

static void sntp_sync_cb(struct timeval *tv)
{
  (void)tv;
  tmu_updateRTC();
}

static void lateInit(void * pvParameters)
{
  ESP_LOGI(TAG, "Resuming communication late init...");
  lateInitCompleted = 1;

  char ntpServer[BOARD_CFG_URL_SIZE] = {0};
  boardCfg_get_ntpServer(ntpServer, BOARD_CFG_URL_SIZE);

  sntp_setoperatingmode(SNTP_OPMODE_POLL);
  sntp_setservername(0, ntpServer);
  sntp_set_time_sync_notification_cb(sntp_sync_cb); /* Update RTC when called back */
  sntp_init();

  stateProbe_late_init();
  fota_init();

  /*Kill*/
  vTaskDelete(NULL);
}


static void gotIP_cb(void* self, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
  if(lateInitCompleted == 0){
    xTaskCreate(lateInit, "late-init", LATE_INIT_TASK_STACK_SIZE, NULL, LATE_INIT_TASK_PRIO, NULL);
  }
  esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, &gotIP_cb); /*Don't check return. No functional problem even if not deregistered*/
}

static void tick_loop( void * pvParameters )
{
  time_t now;
  struct tm lnow;
  actuator_init();
  time(&now);
  localtime_r(&now, &lnow);
  nvCron_init(lnow.tm_hour, lnow.tm_min);
  while(1)
  {
    vTaskDelay(1000 / portTICK_PERIOD_MS);
    time(&now);
    localtime_r(&now, &lnow);
    tmu_processRTC(&lnow);
    nvCron_tick(lnow.tm_hour, lnow.tm_min);
    stateProbe_pollUart();
    //printf("time:%d:%d\n", lnow.tm_hour, lnow.tm_min);
    //printf(asctime(&lnow));
  }
}

void app_main()
{
  compute_device_uname();
  stateProbe_init(device_uname, sizeof(device_uname)-1);
  version_init();
  sysStat_init();
  int rtc_present = tmu_init();

  ESP_ERROR_CHECK(nvs_flash_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &gotIP_cb, NULL));

  nvLogRing_init();
  BUTLER_LOG("BOOT! Reason: %s, RTC: %d", get_reset_reason_string(), rtc_present);
  
  lateInitCompleted = 0;
  trap_init();
  commInit();
  xTaskCreate(tick_loop, "tick", TICK_TASK_STACK_SIZE, NULL, TICK_TASK_PRIO, NULL);

  //printf("Restarting now.\n");
  //esp_restart();
}
