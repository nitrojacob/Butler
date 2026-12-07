#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "stateProbe_mock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#define MOCK_UART_RX_CAP 1024
#define MOCK_UART_TX_CAP 1024
#define MOCK_MQTT_BUF_CAP 256

static bool s_uart_installed = false;
static int s_uart_install_count = 0;
static char s_uart_rx[MOCK_UART_RX_CAP];
static size_t s_uart_rx_head = 0;
static size_t s_uart_rx_tail = 0;
static char s_uart_tx[MOCK_UART_TX_CAP];
static size_t s_uart_tx_len = 0;

static int s_fake_client = 0x1234;
static esp_event_handler_t s_data_handler = NULL;
static void *s_data_arg = NULL;
static int s_publish_count = 0;
static char s_last_topic[MOCK_MQTT_BUF_CAP];
static char s_last_data[MOCK_MQTT_BUF_CAP];
static int s_last_data_len = 0;
static EventBits_t s_event_bits = 0;

void stateProbe_mock_reset(void)
{
    s_uart_installed = false;
    s_uart_install_count = 0;
    s_uart_rx_head = 0;
    s_uart_rx_tail = 0;
    s_uart_tx_len = 0;
    s_uart_tx[0] = '\0';

    s_data_handler = NULL;
    s_data_arg = NULL;
    s_publish_count = 0;
    s_last_topic[0] = '\0';
    s_last_data[0] = '\0';
    s_last_data_len = 0;
    s_event_bits = 0;
}

void uart_mock_set_installed(bool installed)
{
    s_uart_installed = installed;
}

int uart_mock_get_install_count(void)
{
    return s_uart_install_count;
}

void uart_mock_feed_rx(const char *data, size_t len)
{
    for (size_t i = 0; i < len && s_uart_rx_tail < MOCK_UART_RX_CAP; i++)
    {
        s_uart_rx[s_uart_rx_tail++] = data[i];
    }
}

const char* uart_mock_get_tx(void)
{
    return s_uart_tx;
}

size_t uart_mock_get_tx_len(void)
{
    return s_uart_tx_len;
}

void uart_mock_clear_tx(void)
{
    s_uart_tx_len = 0;
    s_uart_tx[0] = '\0';
}

bool uart_is_driver_installed(uart_port_t uart_num)
{
    return (uart_num == UART_NUM_0) ? s_uart_installed : false;
}

esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size, QueueHandle_t *uart_queue, int intr_alloc_flags)
{
    (void)rx_buffer_size;
    (void)tx_buffer_size;
    (void)queue_size;
    (void)uart_queue;
    (void)intr_alloc_flags;
    if (uart_num != UART_NUM_0)
        return ESP_FAIL;
    s_uart_installed = true;
    s_uart_install_count++;
    return ESP_OK;
}

int uart_read_bytes(uart_port_t uart_num, void *buf, uint32_t length, TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (uart_num != UART_NUM_0 || !s_uart_installed)
        return -1;
    size_t avail = s_uart_rx_tail - s_uart_rx_head;
    size_t n = (avail < length) ? avail : length;
    if (n > 0)
    {
        memcpy(buf, &s_uart_rx[s_uart_rx_head], n);
        s_uart_rx_head += n;
        if (s_uart_rx_head == s_uart_rx_tail)
        {
            s_uart_rx_head = 0;
            s_uart_rx_tail = 0;
        }
    }
    return (int)n;
}

int uart_write_bytes(uart_port_t uart_num, const char *src, size_t size)
{
    if (uart_num != UART_NUM_0 || !s_uart_installed || src == NULL)
        return -1;
    size_t space = (MOCK_UART_TX_CAP - 1) - s_uart_tx_len;
    size_t n = (size < space) ? size : space;
    memcpy(&s_uart_tx[s_uart_tx_len], src, n);
    s_uart_tx_len += n;
    s_uart_tx[s_uart_tx_len] = '\0';
    return (int)n;
}

esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *config)
{
    (void)config;
    return (esp_mqtt_client_handle_t)&s_fake_client;
}

esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event, esp_event_handler_t event_handler, void *event_handler_arg)
{
    (void)client;
    if (event == MQTT_EVENT_DATA)
    {
        s_data_handler = event_handler;
        s_data_arg = event_handler_arg;
    }
    return ESP_OK;
}

esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t client)
{
    (void)client;
    return ESP_OK;
}

int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t client, const char *topic, int qos)
{
    (void)client;
    (void)topic;
    (void)qos;
    return 1;
}

int esp_mqtt_client_publish(esp_mqtt_client_handle_t client, const char *topic, const char *data, int len, int qos, int retain)
{
    (void)client;
    (void)qos;
    (void)retain;
    s_publish_count++;
    snprintf(s_last_topic, sizeof(s_last_topic), "%s", topic ? topic : "");
    s_last_data_len = len;
    int copyLen = (len < (int)sizeof(s_last_data) - 1) ? len : (int)sizeof(s_last_data) - 1;
    if (copyLen > 0 && data != NULL)
    {
        memcpy(s_last_data, data, (size_t)copyLen);
        s_last_data[copyLen] = '\0';
    }
    else
    {
        s_last_data[0] = '\0';
    }
    return 1;
}

int mqtt_mock_get_publish_count(void)
{
    return s_publish_count;
}

const char* mqtt_mock_get_last_topic(void)
{
    return s_last_topic;
}

const char* mqtt_mock_get_last_data(void)
{
    return s_last_data;
}

int mqtt_mock_get_last_data_len(void)
{
    return s_last_data_len;
}

void mqtt_mock_trigger_data_event(const char *topic, int topic_len, const char *data, int data_len)
{
    esp_mqtt_event_t evt;
    memset(&evt, 0, sizeof(evt));
    evt.event_id = MQTT_EVENT_DATA;
    evt.client = (esp_mqtt_client_handle_t)&s_fake_client;
    evt.topic = (char *)topic;
    evt.topic_len = topic_len;
    evt.data = (char *)data;
    evt.data_len = data_len;
    if (s_data_handler)
    {
        s_data_handler(s_data_arg, "MQTT_EVENTS", MQTT_EVENT_DATA, &evt);
    }
}

/* Supporting ESP / FreeRTOS / board_cfg stubs */
void boardCfg_get_mqttBroker(char *buf, unsigned int size)
{
    if (buf && size > 0)
        snprintf(buf, size, "mqtt://test-broker");
}

EventGroupHandle_t xEventGroupCreate(void)
{
    s_event_bits = 0;
    return (EventGroupHandle_t)&s_event_bits;
}

EventBits_t xEventGroupSetBits(EventGroupHandle_t xEventGroup, const EventBits_t uxBitsToSet)
{
    (void)xEventGroup;
    s_event_bits |= uxBitsToSet;
    return s_event_bits;
}

EventBits_t xEventGroupWaitBits(EventGroupHandle_t xEventGroup, const EventBits_t uxBitsToWaitFor, const BaseType_t xClearOnExit, const BaseType_t xWaitForAllBits, TickType_t xTicksToWait)
{
    (void)xEventGroup;
    (void)xClearOnExit;
    (void)xWaitForAllBits;
    (void)xTicksToWait;
    return s_event_bits | uxBitsToWaitFor;
}

int esp_log_write(int level, const char *tag, const char *format, ...)
{
    (void)level;
    (void)tag;
    (void)format;
    return 0;
}

void _esp_error_check_failed(esp_err_t rc, const char *file, int line, const char *function, const char *expression)
{
    fprintf(stderr, "ESP_ERROR_CHECK failed: rc=%d at %s:%d (%s) expr=%s\n", rc, file, line, function, expression);
    abort();
}
