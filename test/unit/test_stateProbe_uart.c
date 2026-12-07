#include <string.h>
#include <stdio.h>
#include "unity.h"
#include "stateProbe.h"
#include "stateProbe_mock.h"

static stateProbe_probe s_echoProbe;
static stateProbe_probe s_binProbe;
static stateProbe_probe s_ackProbe;

static int s_echoCalls = 0;
static int s_ackCalls = 0;
static char s_lastPayload[128];
static int s_lastPayloadLen = 0;

static void echo_cb(const char *data, int data_len)
{
    s_echoCalls++;
    s_lastPayloadLen = data_len;
    if (data != NULL && data_len > 0)
    {
        int n = data_len < (int)sizeof(s_lastPayload) - 1 ? data_len : (int)sizeof(s_lastPayload) - 1;
        memcpy(s_lastPayload, data, (size_t)n);
        s_lastPayload[n] = '\0';
    }
    else
    {
        s_lastPayload[0] = '\0';
    }

    char out[160];
    int outLen = snprintf(out, sizeof(out), "reply:%.*s", data_len, data ? data : "");
    stateProbe_write(&s_echoProbe, out, outLen);
}

static void bin_cb(const char *data, int data_len)
{
    (void)data;
    (void)data_len;
    char raw[4] = { 0x00, 0x1A, (char)0xFF, 0x05 };
    stateProbe_write(&s_binProbe, raw, sizeof(raw));
}

static void ack_cb(const char *data, int data_len)
{
    s_ackCalls++;
    s_lastPayloadLen = data_len;
    if (data != NULL && data_len > 0)
    {
        int n = data_len < (int)sizeof(s_lastPayload) - 1 ? data_len : (int)sizeof(s_lastPayload) - 1;
        memcpy(s_lastPayload, data, (size_t)n);
        s_lastPayload[n] = '\0';
    }
    else
    {
        s_lastPayload[0] = '\0';
    }
}

static void reset_test_probes(void)
{
    static int registered = 0;
    stateProbe_mock_reset();
    s_echoCalls = 0;
    s_ackCalls = 0;
    s_lastPayload[0] = '\0';
    s_lastPayloadLen = 0;
    if (!registered)
    {
        stateProbe_register(&s_echoProbe, "echo", echo_cb);
        stateProbe_register(&s_binProbe, "nvCron/rd", bin_cb);
        stateProbe_register(&s_ackProbe, "time/set", ack_cb);
        registered = 1;
    }
}

void setUp(void)
{
    reset_test_probes();
}

void tearDown(void)
{
}

void test_uart_init_installs_once_and_skips_if_installed(void)
{
    stateProbe_init("butler1", 7);
    TEST_ASSERT_EQUAL_INT(1, uart_mock_get_install_count());

    stateProbe_init("butler1", 7);
    TEST_ASSERT_EQUAL_INT(1, uart_mock_get_install_count());

    stateProbe_mock_reset();
    uart_mock_set_installed(true);
    stateProbe_init("butler1", 7);
    TEST_ASSERT_EQUAL_INT(0, uart_mock_get_install_count());
}

void test_uart_chunked_input_backspace_and_payload_dispatch(void)
{
    stateProbe_init("butler1", 7);

    uart_mock_feed_rx("ecX\bho ", 7);
    stateProbe_pollUart();
    TEST_ASSERT_EQUAL_INT(0, s_echoCalls);

    uart_mock_feed_rx("hello world\r\n", 13);
    stateProbe_pollUart();

    TEST_ASSERT_EQUAL_INT(1, s_echoCalls);
    TEST_ASSERT_EQUAL_INT(11, s_lastPayloadLen);
    TEST_ASSERT_EQUAL_STRING("hello world", s_lastPayload);
    TEST_ASSERT_EQUAL_STRING("[echo] reply:hello world\r\n", uart_mock_get_tx());
}

void test_uart_binary_response_formatted_as_hex(void)
{
    stateProbe_init("butler1", 7);

    uart_mock_feed_rx("nvCron/rd\n", 10);
    stateProbe_pollUart();

    TEST_ASSERT_EQUAL_STRING("[nvCron/rd] 00 1A FF 05 \r\n", uart_mock_get_tx());
}

void test_uart_matched_probe_without_write_prints_ok(void)
{
    stateProbe_init("butler1", 7);

    uart_mock_feed_rx("time/set 1700000000\n", 20);
    stateProbe_pollUart();

    TEST_ASSERT_EQUAL_INT(1, s_ackCalls);
    TEST_ASSERT_EQUAL_INT(10, s_lastPayloadLen);
    TEST_ASSERT_EQUAL_STRING("1700000000", s_lastPayload);
    TEST_ASSERT_EQUAL_STRING("[time/set] OK\r\n", uart_mock_get_tx());
}

void test_uart_unknown_probe_lists_registered_and_recovers(void)
{
    stateProbe_init("butler1", 7);

    uart_mock_feed_rx("badCmd\n", 7);
    stateProbe_pollUart();

    TEST_ASSERT_NOT_NULL(strstr(uart_mock_get_tx(), "[stateProbe] Unknown probe 'badCmd'. Registered:"));
    TEST_ASSERT_NOT_NULL(strstr(uart_mock_get_tx(), "echo"));
    TEST_ASSERT_NOT_NULL(strstr(uart_mock_get_tx(), "time/set"));

    uart_mock_clear_tx();
    uart_mock_feed_rx("   \r\necho ping\n", 15);
    stateProbe_pollUart();
    TEST_ASSERT_EQUAL_STRING("[echo] reply:ping\r\n", uart_mock_get_tx());
}

void test_uart_line_overflow_discards_until_newline(void)
{
    stateProbe_init("butler1", 7);

    char longLine[150];
    memset(longLine, 'a', sizeof(longLine));
    longLine[149] = '\n';
    uart_mock_feed_rx(longLine, sizeof(longLine));
    stateProbe_pollUart();

    TEST_ASSERT_EQUAL_INT(0, s_echoCalls);
    TEST_ASSERT_EQUAL_STRING("[stateProbe] line too long\r\n", uart_mock_get_tx());

    uart_mock_clear_tx();
    uart_mock_feed_rx("echo ok\n", 8);
    stateProbe_pollUart();
    TEST_ASSERT_EQUAL_INT(1, s_echoCalls);
    TEST_ASSERT_EQUAL_STRING("[echo] reply:ok\r\n", uart_mock_get_tx());
}

void test_uart_and_prov_do_not_publish_mqtt_when_initDone_and_context_null(void)
{
    stateProbe_init("butler1", 7);
    stateProbe_late_init();

    /* UART probe after MQTT init must NOT crash or publish to MQTT */
    uart_mock_feed_rx("echo via_uart\n", 14);
    stateProbe_pollUart();

    TEST_ASSERT_EQUAL_INT(0, mqtt_mock_get_publish_count());
    TEST_ASSERT_EQUAL_STRING("[echo] reply:via_uart\r\n", uart_mock_get_tx());

    /* Provisioning endpoint after MQTT init must write outbuf without MQTT publish */
    uart_mock_clear_tx();
    typedef struct {
        char topic[54];
        uint16_t data_len;
        char data[256];
    } s_prov_req;
    s_prov_req req;
    memset(&req, 0, sizeof(req));
    snprintf(req.topic, sizeof(req.topic), "butler1/echo");
    snprintf(req.data, sizeof(req.data), "via_prov");
    req.data_len = 8;

    uint8_t *outbuf = NULL;
    ssize_t outlen = 0;
    esp_err_t rc = stateProbe_prov_handler(1, (const uint8_t *)&req, sizeof(req), &outbuf, &outlen, NULL);
    TEST_ASSERT_EQUAL_INT(ESP_OK, rc);
    TEST_ASSERT_EQUAL_INT(14, (int)outlen);
    TEST_ASSERT_EQUAL_MEMORY("reply:via_prov", outbuf, 14);
    TEST_ASSERT_EQUAL_INT(0, mqtt_mock_get_publish_count());
    TEST_ASSERT_EQUAL_UINT32(0, uart_mock_get_tx_len());

    /* MQTT probe event publishes to MQTT and does NOT print to UART */
    mqtt_mock_trigger_data_event("butler1/echo", 12, "via_mqtt", 8);
    TEST_ASSERT_EQUAL_INT(1, mqtt_mock_get_publish_count());
    TEST_ASSERT_EQUAL_STRING("butler1/echoData", mqtt_mock_get_last_topic());
    TEST_ASSERT_EQUAL_STRING("reply:via_mqtt", mqtt_mock_get_last_data());
    TEST_ASSERT_EQUAL_UINT32(0, uart_mock_get_tx_len());

    /* stateProbe_log publishes to <device>/log safely */
    stateProbe_log("booted");
    TEST_ASSERT_EQUAL_INT(2, mqtt_mock_get_publish_count());
    TEST_ASSERT_EQUAL_STRING("butler1/log", mqtt_mock_get_last_topic());
    TEST_ASSERT_EQUAL_STRING("booted", mqtt_mock_get_last_data());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_uart_init_installs_once_and_skips_if_installed);
    RUN_TEST(test_uart_chunked_input_backspace_and_payload_dispatch);
    RUN_TEST(test_uart_binary_response_formatted_as_hex);
    RUN_TEST(test_uart_matched_probe_without_write_prints_ok);
    RUN_TEST(test_uart_unknown_probe_lists_registered_and_recovers);
    RUN_TEST(test_uart_line_overflow_discards_until_newline);
    RUN_TEST(test_uart_and_prov_do_not_publish_mqtt_when_initDone_and_context_null);
    return UNITY_END();
}
