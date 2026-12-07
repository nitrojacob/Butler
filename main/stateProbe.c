/**@file Routines to enable a module to respond to state-probe events from the user
 * State probing is a debug mechanism, through which the engineer can request the target
 * over an interface(like UART) to dump a set of textual information about the state

 * TODO: WHEN THE CALLBACK OCCURS ADD THE PREFIX TO THE COMPARISON
 */

#include "fixedTypes.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/event_groups.h>
#include <esp_log.h>
#include <driver/uart.h>
#include <mqtt_client.h>
#include "board_cfg.h"
#include "stateProbe.h"
#include <stdio.h>
#include <string.h>

#ifndef PROBE_STACK_SIZE_MAX
  #define PROBE_STACK_SIZE_MAX 0xA0
#endif /*PROBE_STACK_SIZE_MAX*/

#ifndef PROBE_TASK_PRIORITY
  #define PROBE_TASK_PRIORITY 1
#endif /*PROBE_TASK_PRIORITY*/

#define MQTT_CONNECTED 0x01
#define MQTT_LOST      0x02

#define MQTT_TOPIC_LEN_MAX 54

#define PROBE_PROV_DATA_MAX_LEN 256
#define PROBE_UART_PORT         UART_NUM_0
#define PROBE_UART_RX_BUF_SIZE  256
#define PROBE_UART_LINE_MAX     128

typedef struct {
  char * topic;
  uint16_t out_len;
  char outdata[PROBE_PROV_DATA_MAX_LEN];
}s_stateProbe_prov_out_context;

typedef struct {
  char topic[MQTT_TOPIC_LEN_MAX];
  uint16_t data_len;
  char data[PROBE_PROV_DATA_MAX_LEN];
}s_stateProbe_prov_context;

static const char TAG[] = "stateProbe.c";
static EventGroupHandle_t mqtt_event;
static stateProbe_probe *probeList = NULL;
static esp_mqtt_event_handle_t context = NULL;
static esp_mqtt_client_handle_t client;
static char* mqtt_name;
static uint8_t len_mqtt_name;
static char initDone = 0;
static s_stateProbe_prov_out_context provContext = {0};

static uint8_t uartReady = 0;
static uint8_t uartActive = 0;
static uint8_t uartWrote = 0;
static char uartLineBuf[PROBE_UART_LINE_MAX];
static uint16_t uartLineLen = 0;
static uint8_t uartLineOverflow = 0;

static void stateProbe_uartWriteStr(const char *s, int len)
{
  if (uartReady && s != NULL && len > 0)
  {
    uart_write_bytes(PROBE_UART_PORT, s, (size_t)len);
  }
}

static void stateProbe_uartWriteProbeData(const char *symbol, const char *buf, int len)
{
  char hdr[64];
  int hdrLen = snprintf(hdr, sizeof(hdr), "[%s] ", symbol);
  if (hdrLen > 0)
    stateProbe_uartWriteStr(hdr, hdrLen < (int)sizeof(hdr) ? hdrLen : (int)sizeof(hdr) - 1);

  if (buf == NULL || len <= 0)
  {
    stateProbe_uartWriteStr("\r\n", 2);
    return;
  }

  int isText = 1;
  for (int i = 0; i < len; i++)
  {
    unsigned char c = (unsigned char)buf[i];
    if (!((c >= 0x20 && c <= 0x7E) || c == '\r' || c == '\n' || c == '\t'))
    {
      isText = 0;
      break;
    }
  }

  if (isText)
  {
    stateProbe_uartWriteStr(buf, len);
    if (buf[len - 1] != '\n')
      stateProbe_uartWriteStr("\r\n", 2);
  }
  else
  {
    char num[4];
    for (int i = 0; i < len; i++)
    {
      int n = snprintf(num, sizeof(num), "%d ", (unsigned char)buf[i]);
      if (n > 0)
        stateProbe_uartWriteStr(num, n);
    }
    stateProbe_uartWriteStr("\r\n", 2);
  }
}

static void stateProbe_dispatchTopic(const char *topic, int topic_len, char *data, int data_len)
{
  stateProbe_probe *pCurrent = probeList;
  if (topic == NULL || mqtt_name == NULL)
    return;
  if (topic_len <= (int)len_mqtt_name + 1)
    return;
  if (strncmp(topic, mqtt_name, len_mqtt_name) != 0 || topic[len_mqtt_name] != '/')
    return;

  while (pCurrent != NULL)
  {
    size_t symLen = strlen(pCurrent->probeSymbol);
    if (topic_len >= (int)(len_mqtt_name + 1 + symLen) &&
        strncmp(&topic[len_mqtt_name + 1], pCurrent->probeSymbol, symLen) == 0)
    {
      pCurrent->pProbeFn(data, data_len);
    }
    pCurrent = pCurrent->pNext;
  }
}

static void stateProbe_dispatchUartLine(char *line)
{
  char *cmd = line;
  while (*cmd == ' ' || *cmd == '\t')
    cmd++;
  if (*cmd == '\0')
    return;

  char *payload = cmd;
  while (*payload != '\0' && *payload != ' ' && *payload != '\t')
    payload++;

  int payloadLen = 0;
  if (*payload != '\0')
  {
    *payload++ = '\0';
    while (*payload == ' ' || *payload == '\t')
      payload++;
    payloadLen = (int)strlen(payload);
  }

  stateProbe_probe *pCurrent = probeList;
  while (pCurrent != NULL)
  {
    if (strcmp(cmd, pCurrent->probeSymbol) == 0)
    {
      uartActive = 1;
      uartWrote = 0;
      pCurrent->pProbeFn(payload, payloadLen);
      uartActive = 0;
      if (!uartWrote)
      {
        char ack[64];
        int n = snprintf(ack, sizeof(ack), "[%s] OK\r\n", pCurrent->probeSymbol);
        if (n > 0)
          stateProbe_uartWriteStr(ack, n < (int)sizeof(ack) ? n : (int)sizeof(ack) - 1);
      }
      return;
    }
    pCurrent = pCurrent->pNext;
  }

  char msg[80];
  int n = snprintf(msg, sizeof(msg), "[stateProbe] Unknown probe '%s'. Registered:", cmd);
  if (n > 0)
    stateProbe_uartWriteStr(msg, n < (int)sizeof(msg) ? n : (int)sizeof(msg) - 1);
  for (pCurrent = probeList; pCurrent != NULL; pCurrent = pCurrent->pNext)
  {
    stateProbe_uartWriteStr(" ", 1);
    stateProbe_uartWriteStr(pCurrent->probeSymbol, (int)strlen(pCurrent->probeSymbol));
  }
  stateProbe_uartWriteStr("\r\n", 2);
}

static void stateProbe_uartInit(void)
{
  if (!uart_is_driver_installed(PROBE_UART_PORT))
  {
    esp_err_t err = uart_driver_install(PROBE_UART_PORT, PROBE_UART_RX_BUF_SIZE, 0, 0, NULL, 0);
    if (err != ESP_OK)
    {
      ESP_LOGE(TAG, "UART driver install failed: %d", err);
      uartReady = 0;
      return;
    }
  }
  uartReady = 1;
  uartActive = 0;
  uartWrote = 0;
  uartLineLen = 0;
  uartLineOverflow = 0;
}

static void stateProbe_subscribePending(esp_mqtt_client_handle_t client)
{
  stateProbe_probe *pCurrent;
  char topic[MQTT_TOPIC_LEN_MAX] = {0};

  pCurrent = probeList;
  while(pCurrent != NULL)
  {
//Below line commented to fix "not subscribing to messages on re-connection to a broker after network loss"
//    if(pCurrent->subscribed == 0){
      snprintf(topic, MQTT_TOPIC_LEN_MAX, "%s/%s", mqtt_name, pCurrent->probeSymbol);
      esp_mqtt_client_subscribe(client, topic, 0);
      pCurrent->subscribed = 1;
//    }
    pCurrent = pCurrent->pNext;
    //yield();
  }
}

static void mqtt_cb(void* self, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
    esp_mqtt_client_handle_t client = event->client;
    // your_context_t *context = event->context;
    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT_EVENT_CONNECTED");
            stateProbe_subscribePending(client);
            xEventGroupSetBits(mqtt_event, MQTT_CONNECTED);
            break;
        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGI(TAG, "MQTT_EVENT_DISCONNECTED");
            xEventGroupSetBits(mqtt_event, MQTT_LOST);
            break;
        case MQTT_EVENT_SUBSCRIBED:
            ESP_LOGI(TAG, "MQTT_EVENT_SUBSCRIBED, msg_id=%d", event->msg_id);
            break;
        case MQTT_EVENT_UNSUBSCRIBED:
            ESP_LOGI(TAG, "MQTT_EVENT_UNSUBSCRIBED, msg_id=%d", event->msg_id);
            break;
        case MQTT_EVENT_PUBLISHED:
            ESP_LOGI(TAG, "MQTT_EVENT_PUBLISHED, msg_id=%d", event->msg_id);
            break;
        case MQTT_EVENT_DATA:
            ESP_LOGI(TAG, "MQTT_EVENT_DATA");
            ESP_LOGD(TAG, "TOPIC=%.*s\r\n", event->topic_len, event->topic);
            ESP_LOGD(TAG, "DATA=%.*s\r\n", event->data_len, event->data);
            break;
        case MQTT_EVENT_ERROR:
            ESP_LOGI(TAG, "MQTT_EVENT_ERROR");
            break;
        case MQTT_EVENT_BEFORE_CONNECT:
            ESP_LOGI(TAG, "MQTT_EVENT_BEFORE_CONNECT");
            break;
        default:
            ESP_LOGI(TAG, "Other event id:%d", event->event_id);
            break;
    }
}

static void stateProbe_probeCb(void* self, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
  context = (esp_mqtt_event_handle_t)event_data;
  if (context != NULL)
  {
    stateProbe_dispatchTopic(context->topic, context->topic_len, context->data, context->data_len);
  }
  context = NULL;
}

void stateProbe_init(const char* device_uname, uint8_t uname_len)
{
  mqtt_name = (char*)device_uname;
  len_mqtt_name = uname_len;
  initDone = 0;
  context = NULL;
  provContext.topic = NULL;
  ESP_LOGI(TAG, "MQTT NAME=%s", mqtt_name);
  stateProbe_uartInit();
}

void stateProbe_late_init(void)
{
  mqtt_event = xEventGroupCreate();
  char mqttBroker[BOARD_CFG_URL_SIZE] = {0};
  boardCfg_get_mqttBroker(mqttBroker, BOARD_CFG_URL_SIZE);
#ifdef CONFIG_IDF_TARGET_ESP8266
  esp_mqtt_client_config_t mqtt_cfg = {
    .host = mqttBroker,
    .transport = MQTT_TRANSPORT_OVER_TCP,
    .client_id = mqtt_name,
  };
#else
  esp_mqtt_client_config_t mqtt_cfg = {
    .broker = {
      .address = {
        .hostname = mqttBroker,
        .transport = MQTT_TRANSPORT_OVER_TCP,
      }
    },
    .credentials = {
      .client_id = mqtt_name,
    }
  };
#endif

  client = esp_mqtt_client_init(&mqtt_cfg);
  esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_cb, client);
  esp_mqtt_client_register_event(client, MQTT_EVENT_DATA, stateProbe_probeCb, client);
  esp_mqtt_client_start(client);

  xEventGroupWaitBits(mqtt_event, MQTT_CONNECTED, pdFALSE, pdFALSE, portMAX_DELAY);
  stateProbe_subscribePending(client);
  initDone = 1;
}

void stateProbe_startTask(void)
{
}

void stateProbe_register(stateProbe_probe* pProbe, const char* probeSymbol, probeFn pProbeFunction)
{
  pProbe->pNext = probeList;
  pProbe->probeSymbol = probeSymbol;
  pProbe->pProbeFn = pProbeFunction;
  pProbe->subscribed = 0;
  probeList = pProbe;
  if(initDone)
    stateProbe_subscribePending(client);
}

void stateProbe_write(stateProbe_probe* probe, char* buf, int len)
{
  if (initDone && context != NULL){
    char topic[MQTT_TOPIC_LEN_MAX+4];
    esp_mqtt_client_handle_t mqttClient = context->client;
    snprintf(topic, sizeof(topic), "%s/%sData", mqtt_name, probe->probeSymbol);
    esp_mqtt_client_publish(mqttClient, topic, buf, len, 0, 0);
  }
  /* If this call has come from within the nesting of stateProbe_prov_handler, provContext-> topic
  will be non null */
  if(provContext.topic != NULL && strncmp(&provContext.topic[len_mqtt_name+1], probe->probeSymbol, strlen(probe->probeSymbol)) == 0)
  {
    provContext.out_len = len;
    if(provContext.out_len > PROBE_PROV_DATA_MAX_LEN)
      provContext.out_len = PROBE_PROV_DATA_MAX_LEN;
    memcpy(provContext.outdata, buf, provContext.out_len);
  }
  if (uartActive)
  {
    uartWrote = 1;
    stateProbe_uartWriteProbeData(probe->probeSymbol, buf, len);
  }
}

void stateProbe_log(char* log)
{
  char topic[MQTT_TOPIC_LEN_MAX];
  if(initDone){
    /* Initialization done client variable has valid content*/
    snprintf(topic, sizeof(topic), "%s/log", mqtt_name);
    esp_mqtt_client_publish(client, topic, log, strlen(log), 0, 0);
  }
}

  
/* sProbe endpoint handler */
esp_err_t stateProbe_prov_handler(uint32_t session_id, const uint8_t *inbuf, ssize_t inlen,
                                       uint8_t **outbuf, ssize_t *outlen, void *priv_data)
{
  s_stateProbe_prov_context* provReq = (s_stateProbe_prov_context*)inbuf;

  ESP_LOGI(TAG, "sProbe provisioning handler called with topic: %s, data_len: %d", provReq->topic, provReq->data_len);
    
  // Check if we have enough data for the fixed structure
  if (inlen < sizeof(char) * MQTT_TOPIC_LEN_MAX + sizeof(uint16_t)+ sizeof(char)) {
    ESP_LOGE(TAG, "sProbe data too short");
    return ESP_FAIL;
  }
  
  provContext.topic = provReq->topic;
  provContext.out_len = 0;

  stateProbe_dispatchTopic(provReq->topic, (int)strnlen(provReq->topic, MQTT_TOPIC_LEN_MAX), provReq->data, provReq->data_len);
  
  // Return success
  ESP_LOGI(TAG, "sProbe handler writing %d data", provContext.out_len);
  *outlen = provContext.out_len;  /* Data retained until next provisioning endpoint call */
  *outbuf = (uint8_t*)provContext.outdata;
  provContext.topic = NULL;
  return ESP_OK;
}

void stateProbe_pollUart(void)
{
  if (!uartReady)
    return;

  uint8_t chunk[32];
  int n;
  while ((n = uart_read_bytes(PROBE_UART_PORT, chunk, sizeof(chunk), 0)) > 0)
  {
    for (int i = 0; i < n; i++)
    {
      char c = (char)chunk[i];
      if (c == '\r' || c == '\n')
      {
        if (uartLineOverflow)
        {
          static const char ovfMsg[] = "[stateProbe] line too long\r\n";
          stateProbe_uartWriteStr(ovfMsg, (int)(sizeof(ovfMsg) - 1));
        }
        else if (uartLineLen > 0)
        {
          uartLineBuf[uartLineLen] = '\0';
          stateProbe_dispatchUartLine(uartLineBuf);
        }
        uartLineLen = 0;
        uartLineOverflow = 0;
      }
      else if (c == '\b' || c == 0x7F)
      {
        if (!uartLineOverflow && uartLineLen > 0)
          uartLineLen--;
      }
      else if (!uartLineOverflow)
      {
        if (uartLineLen < PROBE_UART_LINE_MAX - 1)
          uartLineBuf[uartLineLen++] = c;
        else
          uartLineOverflow = 1;
      }
    }
  }
}