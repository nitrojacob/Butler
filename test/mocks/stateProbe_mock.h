#ifndef STATEPROBE_MOCK_H
#define STATEPROBE_MOCK_H

#include <stdbool.h>
#include <stddef.h>
#include "driver/uart.h"
#include "mqtt_client.h"

void stateProbe_mock_reset(void);

/* UART mock controls */
void uart_mock_set_installed(bool installed);
int uart_mock_get_install_count(void);
void uart_mock_feed_rx(const char *data, size_t len);
const char* uart_mock_get_tx(void);
size_t uart_mock_get_tx_len(void);
void uart_mock_clear_tx(void);

/* MQTT mock controls */
int mqtt_mock_get_publish_count(void);
const char* mqtt_mock_get_last_topic(void);
const char* mqtt_mock_get_last_data(void);
int mqtt_mock_get_last_data_len(void);
void mqtt_mock_trigger_data_event(const char *topic, int topic_len, const char *data, int data_len);

#endif /* STATEPROBE_MOCK_H */
