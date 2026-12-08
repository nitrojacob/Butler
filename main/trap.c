/* 
 * Implementation of trap module.
 * Most of the system debug infrastructure which is not large enough to be indedpendent file will be caputred here.
 */

#include <stdio.h>
#include <stdarg.h>
#include <time.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_system.h>
#include <nvs_flash.h>
#include <esp_err.h>

#include "trap.h"
#include "clearButton.h"
#include "nvLogRing.h"
#include "stateProbe.h"

static const char TAG[] = "trap.c";
/**
 * @brief State probe structure for clear button functionality
 */
static stateProbe_probe clearButtonProbe;

/**
 * @brief Original clear button reset implementation
 * This function performs the actual reset logic
 */
static void cfg_reset(void)
{
    BUTLER_LOG("---------Resetting provisioned state----------");
    ESP_ERROR_CHECK(nvs_flash_deinit());
    ESP_ERROR_CHECK(nvs_flash_erase());
    ESP_ERROR_CHECK(nvs_flash_init());
    
    // Delay a bit to allow log to be printed
    vTaskDelay(1000 / portTICK_PERIOD_MS);
    
    // Reset the device
    ESP_LOGE(TAG, "---------Resetting device----------");
    esp_restart();
}

/**
 * @brief Wrapper function for stateProbe callback
 * This matches the signature expected by stateProbe_register (probeFn)
 * Trigger cfg reset through MQTT message
 */
static void cfgReset_probe_cb(const char* data, int length)
{
    cfg_reset();
}

/**
 * @brief Wrapper function for GPIO event handler
 * This matches the signature expected by esp_event_handler_register
 * Trigger cfg reset through GPIO 0 button press-release
 */
static void clearButton_cb(void* self, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    cfg_reset();
}

/**
 * @brief Initialize trap module and register clearButton_cb with stateProbe
 */
void trap_init(void)
{
    clearButton_init();
    ESP_ERROR_CHECK(esp_event_handler_register(GPIO_INTERRUPT_EVENTS, GPIO_0_INTERRUPT_EVENT, &clearButton_cb, NULL));
    stateProbe_register(&clearButtonProbe, "cfgReset", &cfgReset_probe_cb);
}

/**
 * @brief Internal logging helper that prefixes a timestamp and forwards
 * the message to nvLogRing and stateProbe.
 *
 * The final message will be truncated to NVLOGRING_MAX_ENTRY_LENGTH bytes
 * (not including the implicit NUL) to fit nvLogRing.
 */
void trap_butler_log(const char* fmt, ...)
{
    char msgbuf[NVLOGRING_MAX_ENTRY_LENGTH + 1];
    time_t now = time(NULL);
    struct tm tm = {0};

    /* Get local time; if not available, fall back to Unix epoch */
    if (localtime_r(&now, &tm) == NULL) {
        tm.tm_year = 70;
        tm.tm_mday = 1;
    }

    /* Format timestamp directly into msgbuf: "yyyy-mm-dd HH:MM " */
    int prefix_len = snprintf(msgbuf, sizeof(msgbuf), "%04d-%02d-%02d %02d:%02d ",
                              tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                              tm.tm_hour, tm.tm_min);
    size_t offset = (prefix_len > 0 && (size_t)prefix_len < sizeof(msgbuf)) ? (size_t)prefix_len : 0;

    /* Format the user message directly into the remaining buffer space */
    va_list ap;
    va_start(ap, fmt);
    if (vsnprintf(msgbuf + offset, sizeof(msgbuf) - offset, fmt, ap) < 0) {
        msgbuf[offset] = '\0';
    }
    va_end(ap);

    /* Write to non-volatile ring and state probe. stateProbe_log expects char* */
    nvLogRing_write(msgbuf);
    stateProbe_log(msgbuf);
    ESP_LOGW("PLOG", "%s", msgbuf);
}