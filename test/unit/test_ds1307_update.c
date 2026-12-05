#include "unity.h"
#include "../unity_config.h"
#include "../mocks/clock_sim.h"
#include "../mocks/ds1307_i2c_sim.h"
#include "../mocks/freertos_mock.h"
#include "esp_err.h"
#include "ds1307.h"
#include "tmu.h"

#include <string.h>
#include <time.h>

static void __attribute__((noinline)) dirty_stack(void)
{
    volatile uint8_t buf[256];
    for (size_t i = 0; i < sizeof(buf); i++) {
        buf[i] = 0xA5;
    }
}

static void sim_power_cycle_boot(void)
{
    /* Lose volatile MCU system clock while DS1307 register bank persists */
    clock_sim_set(0);
    dirty_stack();
    tmu_init();
}

static void sim_tick_once(void)
{
    time_t now = time(NULL);
    struct tm lnow = {0};
    localtime_r(&now, &lnow);
    tmu_processRTC(&lnow);
}

void setUp(void)
{
    clock_sim_reset();
    ds1307_sim_reset();
    freertos_mock_reset();
}

void tearDown(void)
{
}

/*
 * REQ-TIME-03 / REQ-TIME-05:
 * Setting a 2026 date in standalone mode (tmu_set) must persist in DS1307
 * across a power cycle via tick_loop (no separate FreeRTOS task created).
 */
void test_ds1307_update_2026_persists_across_power_cycle(void)
{
    /* First boot with valid running RTC at 2026-01-01 00:00:00 */
    const uint8_t initial_regs[8] = {0x00, 0x00, 0x00, 0x05, 0x01, 0x01, 0x26, 0x00};
    ds1307_sim_set_regs(initial_regs);
    sim_power_cycle_boot();

    const char *time_str = "Wed Dec 02 13:00:00 2026";
    tmu_set(time_str, (int)strlen(time_str));
    sim_tick_once();

    /* Piggybacked on tick_loop: no separate FreeRTOS task should be spawned */
    TEST_ASSERT_EQUAL_INT(0, freertos_mock_get_task_create_count());

    uint8_t regs[8] = {0};
    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_HEX8(0x26, regs[6]);          /* Year 26 (2026) */
    TEST_ASSERT_EQUAL_HEX8(0x12, regs[5]);          /* Month 12 */
    TEST_ASSERT_EQUAL_HEX8(0x02, regs[4]);          /* Date 02 */
    TEST_ASSERT_EQUAL_HEX8(0x13, regs[2]);          /* 13:00 in 24hr mode (bit 6 == 0) */
    TEST_ASSERT_EQUAL_UINT8(0, regs[0] & 0x80);     /* CH bit cleared */

    /* Power cycle MCU and verify time restored from DS1307 */
    sim_power_cycle_boot();

    time_t now = time(NULL);
    struct tm lnow = {0};
    localtime_r(&now, &lnow);
    TEST_ASSERT_EQUAL_INT(126, lnow.tm_year);
    TEST_ASSERT_EQUAL_INT(11, lnow.tm_mon);
    TEST_ASSERT_EQUAL_INT(2, lnow.tm_mday);
    TEST_ASSERT_EQUAL_INT(13, lnow.tm_hour);
}

/*
 * REQ-TIME-05:
 * If tmu_updateRTC() already ran on the same day of month, a subsequent
 * explicit tmu_set() on that same day must still update the DS1307 RTC.
 */
void test_ds1307_standalone_repeated_tmu_set_same_day_updates_rtc(void)
{
    const uint8_t initial_regs[8] = {0x00, 0x00, 0x08, 0x05, 0x02, 0x01, 0x00, 0x00}; /* 2000-01-02 08:00 */
    ds1307_sim_set_regs(initial_regs);
    sim_power_cycle_boot();

    /* Simulate an earlier RTC update on day 2 */
    tmu_updateRTC();
    sim_tick_once();

    /* Standalone user now sets the real 2026 date on day 2 */
    const char *time_str = "Wed Dec 02 14:45:00 2026";
    tmu_set(time_str, (int)strlen(time_str));
    sim_tick_once();

    /* Power cycle and verify DS1307 holds the updated 2026 time */
    sim_power_cycle_boot();

    time_t now = time(NULL);
    struct tm lnow = {0};
    localtime_r(&now, &lnow);
    TEST_ASSERT_EQUAL_INT(126, lnow.tm_year);
    TEST_ASSERT_EQUAL_INT(11, lnow.tm_mon);
    TEST_ASSERT_EQUAL_INT(2, lnow.tm_mday);
    TEST_ASSERT_EQUAL_INT(14, lnow.tm_hour);
    TEST_ASSERT_EQUAL_INT(45, lnow.tm_min);
}

/*
 * REQ-TIME-01, REQ-TIME-02, REQ-TIME-04:
 * If RTC is halted (CH == 1) and/or has invalid zeroed registers on first boot,
 * firmware must NOT load invalid time (which rolls mktime() back to 1999),
 * and must start the RTC (clear CH bit) in 24hr mode.
 */
void test_ds1307_halted_rtc_first_boot_no_1999_and_starts_clock(void)
{
    const uint8_t halted_zero_regs[8] = {0x80, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00};
    ds1307_sim_set_regs(halted_zero_regs);

    sim_power_cycle_boot();

    time_t now = time(NULL);
    struct tm lnow = {0};
    localtime_r(&now, &lnow);

    /* Must not poison system clock with 1999 (tm_year == 99) */
    TEST_ASSERT_NOT_EQUAL_INT(99, lnow.tm_year);

    /* REQ-TIME-04 & REQ-TIME-01: Halted RTC must be started (CH==0) in 24hr mode on first boot */
    uint8_t regs[8] = {0};
    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_UINT8(0, regs[0] & 0x80);
    TEST_ASSERT_EQUAL_UINT8(0, regs[2] & 0x40);
}

/*
 * REQ-TIME-01:
 * RTC must always be maintained in 24hr mode; if RTC was in 12hr mode on boot,
 * its date/time must not be trusted, and the RTC must be placed into 24hr mode.
 */
void test_ds1307_maintains_24hr_mode(void)
{
    /* 12-hr mode: bit6=1, bit5(PM)=1, hour=05 on 2026-12-02 */
    const uint8_t regs_12hr[8] = {0x00, 0x30, 0x65, 0x04, 0x02, 0x12, 0x26, 0x00};
    ds1307_sim_set_regs(regs_12hr);

    sim_power_cycle_boot();

    uint8_t regs[8] = {0};
    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_UINT8(0, regs[2] & 0x40);

    struct tm tmp = {0};
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, ds1307_get_time(&tmp));

    time_t now = time(NULL);
    struct tm lnow = {0};
    localtime_r(&now, &lnow);
    TEST_ASSERT_NOT_EQUAL_INT(126, lnow.tm_year);

    /* Setting 24hr time subsequently stores and restores 17:30 in 24hr mode */
    const char *time_str = "Wed Dec 02 17:30:00 2026";
    tmu_set(time_str, (int)strlen(time_str));
    sim_tick_once();
    sim_power_cycle_boot();

    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_UINT8(0, regs[2] & 0x40);
    now = time(NULL);
    localtime_r(&now, &lnow);
    TEST_ASSERT_EQUAL_INT(17, lnow.tm_hour);
}

/*
 * Driver correctness: ds1307_set_time() must not mutate caller's struct tm.
 */
void test_ds1307_set_time_does_not_mutate_caller_tm(void)
{
    dirty_stack();
    ds1307_init();

    struct tm t = {
        .tm_sec = 20,
        .tm_min = 15,
        .tm_hour = 13,
        .tm_mday = 2,
        .tm_mon = 11,
        .tm_year = 126,
        .tm_wday = 3,
    };

    esp_err_t err = ds1307_set_time(&t);
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    TEST_ASSERT_EQUAL_INT(126, t.tm_year);
    TEST_ASSERT_EQUAL_INT(11, t.tm_mon);
    TEST_ASSERT_EQUAL_INT(3, t.tm_wday);
}

/*
 * Driver + TMU robustness:
 * 1) Pre-2000 system time (e.g. 1970) must not be written to DS1307.
 * 2) Failed ds1307_set_time() must not latch rtcLastUpdatedDay and must retry on next tick.
 */
void test_ds1307_update_guards_invalid_year_and_write_failures(void)
{
    const uint8_t valid_2026[8] = {0x00, 0x00, 0x12, 0x04, 0x02, 0x12, 0x26, 0x00};
    ds1307_sim_set_regs(valid_2026);
    dirty_stack();
    tmu_init();

    /* Force invalid 1970 system clock and call tmu_updateRTC() */
    clock_sim_set(0);
    tmu_updateRTC();
    sim_tick_once();

    uint8_t regs[8] = {0};
    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_HEX8(0x26, regs[6]); /* Must not overwrite 2026 with 1970's '70' */

    /* Now set valid 2026 system clock, simulate transient I2C write failure, then next tick retries */
    struct tm target_tm = {
        .tm_sec = 0, .tm_min = 30, .tm_hour = 15,
        .tm_mday = 2, .tm_mon = 11, .tm_year = 126, .tm_wday = 3
    };
    clock_sim_set(mktime(&target_tm));

    ds1307_sim_fail_next_write(true);
    tmu_updateRTC();
    sim_tick_once();

    /* Next tick automatically retries after I2C recovers */
    sim_tick_once();
    ds1307_sim_get_regs(regs);
    TEST_ASSERT_EQUAL_HEX8(0x15, regs[2]);
    TEST_ASSERT_EQUAL_HEX8(0x30, regs[1]);
    TEST_ASSERT_EQUAL_HEX8(0x26, regs[6]);
}

/*
 * Skip I2C when no DS1307 is detected on boot:
 * After ds1307_init() fails probe, subsequent tmu_set/tmu_updateRTC/get_time/set_time
 * must perform zero I2C transfers.
 */
void test_ds1307_absent_skips_subsequent_i2c(void)
{
    ds1307_sim_set_present(false);
    sim_power_cycle_boot();

    int xfers_after_init = ds1307_sim_get_xfer_count();
    TEST_ASSERT_GREATER_THAN_INT(0, xfers_after_init);

    const char *time_str = "Wed Dec 02 15:00:00 2026";
    tmu_set(time_str, (int)strlen(time_str));
    sim_tick_once();

    struct tm tmp = {0};
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, ds1307_get_time(&tmp));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, ds1307_set_time(&tmp));
    TEST_ASSERT_EQUAL_INT(xfers_after_init, ds1307_sim_get_xfer_count());
}

#ifdef TEST_TARGET_ESP32
void test_ds1307_esp32_init_initializes_bus_cfg_clk_source(void)
{
    dirty_stack();
    ds1307_init();
    TEST_ASSERT_TRUE(ds1307_sim_esp32_init_ok());
}
#endif

int main(void)
{
    UNITY_BEGIN();

#ifdef TEST_TARGET_ESP32
    RUN_TEST(test_ds1307_esp32_init_initializes_bus_cfg_clk_source);
#endif
    RUN_TEST(test_ds1307_update_2026_persists_across_power_cycle);
    RUN_TEST(test_ds1307_standalone_repeated_tmu_set_same_day_updates_rtc);
    RUN_TEST(test_ds1307_halted_rtc_first_boot_no_1999_and_starts_clock);
    RUN_TEST(test_ds1307_maintains_24hr_mode);
    RUN_TEST(test_ds1307_set_time_does_not_mutate_caller_tm);
    RUN_TEST(test_ds1307_update_guards_invalid_year_and_write_failures);
    RUN_TEST(test_ds1307_absent_skips_subsequent_i2c);

    return UNITY_END();
}
