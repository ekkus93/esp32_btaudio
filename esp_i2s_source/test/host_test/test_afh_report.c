/* afh_report: what Wi-Fi the S3 hears, as the WROOM32's AFH WIFI command. */
#include <string.h>

#include "unity.h"

#include "afh_report.h"

static afh_report_t s_r;

void setUp(void) { afh_report_init(&s_r); }
void tearDown(void) {}

static void scan(unsigned channel, int rssi)
{
    afh_report_scan_begin(&s_r);
    if (channel != 0U) afh_report_scan_add(&s_r, channel, rssi);
    afh_report_scan_end(&s_r);
}

static void test_strength_is_rssi_plus_100_within_1_to_100(void)
{
    TEST_ASSERT_EQUAL_UINT8(40, afh_report_strength(-60));
    TEST_ASSERT_EQUAL_UINT8(1, afh_report_strength(-99));
    TEST_ASSERT_EQUAL_UINT8(1, afh_report_strength(-120));   /* heard, so not 0 */
    TEST_ASSERT_EQUAL_UINT8(100, afh_report_strength(0));
    TEST_ASSERT_EQUAL_UINT8(100, afh_report_strength(10));
}

static void test_nothing_heard_reports_all_zero(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    memset(out, 0xff, sizeof(out));
    afh_report_get(&s_r, out);
    for (unsigned c = 0; c < AFH_REPORT_CHANNELS; ++c) {
        TEST_ASSERT_EQUAL_UINT8(0, out[c]);
    }
}

static void test_strongest_network_on_a_channel_counts(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    afh_report_scan_begin(&s_r);
    afh_report_scan_add(&s_r, 6, -70);
    afh_report_scan_add(&s_r, 6, -45);
    afh_report_scan_add(&s_r, 6, -80);
    afh_report_scan_add(&s_r, 1, -62);
    afh_report_scan_add(&s_r, 13, -90);
    afh_report_scan_end(&s_r);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(38, out[0]);
    TEST_ASSERT_EQUAL_UINT8(55, out[5]);
    TEST_ASSERT_EQUAL_UINT8(10, out[12]);
    TEST_ASSERT_EQUAL_UINT8(0, out[10]);
}

static void test_channels_outside_1_to_13_are_ignored(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    afh_report_scan_begin(&s_r);
    afh_report_scan_add(&s_r, 0, -40);
    afh_report_scan_add(&s_r, 14, -40);
    afh_report_scan_add(&s_r, 36, -40);
    afh_report_scan_end(&s_r);
    afh_report_get(&s_r, out);
    for (unsigned c = 0; c < AFH_REPORT_CHANNELS; ++c) {
        TEST_ASSERT_EQUAL_UINT8(0, out[c]);
    }
}

static void test_a_scan_not_yet_closed_does_not_show(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    afh_report_scan_begin(&s_r);
    afh_report_scan_add(&s_r, 6, -45);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(0, out[5]);
}

/* A network missed by one or two scans stays in the report; after three
 * scans without it, it is gone. */
static void test_a_network_is_kept_for_three_scans(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    scan(9, -40);
    scan(0, 0);
    scan(0, 0);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(60, out[8]);
    scan(0, 0);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(0, out[8]);
}

static void test_a_weaker_later_reading_does_not_lower_it_at_once(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    scan(9, -40);
    scan(9, -75);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(60, out[8]);
    scan(9, -75);
    scan(9, -75);
    afh_report_get(&s_r, out);
    TEST_ASSERT_EQUAL_UINT8(25, out[8]);
}

static void test_command_text(void)
{
    uint8_t strength[AFH_REPORT_CHANNELS] = {0};
    char cmd[AFH_REPORT_CMD_MAX];
    strength[0] = 77;
    strength[5] = 95;
    strength[8] = 100;
    strength[10] = 67;
    TEST_ASSERT_TRUE(afh_report_command(strength, cmd, sizeof(cmd)));
    TEST_ASSERT_EQUAL_STRING("AFH WIFI 4D000000005F00006400430000", cmd);
}

static void test_command_limits_a_strength_above_100_and_needs_room(void)
{
    uint8_t strength[AFH_REPORT_CHANNELS] = {0};
    char cmd[AFH_REPORT_CMD_MAX];
    char small[35];
    strength[12] = 200;
    TEST_ASSERT_TRUE(afh_report_command(strength, cmd, sizeof(cmd)));
    TEST_ASSERT_EQUAL_STRING("AFH WIFI 00000000000000000000000064", cmd);
    TEST_ASSERT_FALSE(afh_report_command(strength, small, sizeof(small)));
    TEST_ASSERT_FALSE(afh_report_command(NULL, cmd, sizeof(cmd)));
    TEST_ASSERT_FALSE(afh_report_command(strength, NULL, 64));
}

static void test_null_report_is_tolerated(void)
{
    uint8_t out[AFH_REPORT_CHANNELS];
    afh_report_init(NULL);
    afh_report_scan_begin(NULL);
    afh_report_scan_add(NULL, 6, -40);
    afh_report_scan_end(NULL);
    afh_report_get(NULL, out);
    TEST_ASSERT_EQUAL_UINT8(0, out[5]);
    afh_report_get(&s_r, NULL);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_strength_is_rssi_plus_100_within_1_to_100);
    RUN_TEST(test_nothing_heard_reports_all_zero);
    RUN_TEST(test_strongest_network_on_a_channel_counts);
    RUN_TEST(test_channels_outside_1_to_13_are_ignored);
    RUN_TEST(test_a_scan_not_yet_closed_does_not_show);
    RUN_TEST(test_a_network_is_kept_for_three_scans);
    RUN_TEST(test_a_weaker_later_reading_does_not_lower_it_at_once);
    RUN_TEST(test_command_text);
    RUN_TEST(test_command_limits_a_strength_above_100_and_needs_room);
    RUN_TEST(test_null_report_is_tolerated);
    return UNITY_END();
}
