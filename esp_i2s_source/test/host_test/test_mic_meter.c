/*
 * test_mic_meter — host tests for the pure microphone tone meter: level,
 * dominant frequency and the share of energy at an expected tone.
 */
#include "unity.h"
#include "mic_meter.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 16000U
#define N  16000U

static int16_t s_buf[N];
static mic_meter_t s_meter;
static mic_meter_report_t s_report;

void setUp(void)
{
    memset(s_buf, 0, sizeof(s_buf));
    memset(&s_report, 0, sizeof(s_report));
}

void tearDown(void) {}

static void fill_sine(double hz, double amplitude)
{
    for (unsigned i = 0; i < N; i++) {
        double v = amplitude * sin(2.0 * M_PI * hz * (double)i / (double)FS);
        s_buf[i] = (int16_t)lround(v);
    }
}

static void measure(uint32_t expect_hz, size_t count)
{
    mic_meter_reset(&s_meter, FS, expect_hz);
    mic_meter_feed(&s_meter, s_buf, count);
    mic_meter_report(&s_meter, &s_report);
}

static void test_empty_window_reports_nothing(void)
{
    measure(1000U, 0U);
    TEST_ASSERT_EQUAL_UINT64(0U, s_report.samples);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.rms);
    TEST_ASSERT_EQUAL_INT32(-999, s_report.dbfs_x10);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.est_hz);
    TEST_ASSERT_EQUAL_INT32(-1, s_report.tone_pct);
}

static void test_silence_has_no_level_or_frequency(void)
{
    measure(1000U, N);
    TEST_ASSERT_EQUAL_UINT64(N, s_report.samples);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.rms);
    TEST_ASSERT_EQUAL_INT32(-999, s_report.dbfs_x10);
    TEST_ASSERT_EQUAL_INT32(0, s_report.peak);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.est_hz);
    TEST_ASSERT_EQUAL_INT32(-1, s_report.tone_pct);
}

static void test_pure_tone_level_frequency_and_share(void)
{
    fill_sine(1000.0, 16384.0);            /* -6 dBFS peak, -9 dBFS RMS */
    measure(1000U, N);
    TEST_ASSERT_UINT32_WITHIN(20U, 11585U, s_report.rms);
    TEST_ASSERT_INT32_WITHIN(1, -90, s_report.dbfs_x10);
    TEST_ASSERT_INT32_WITHIN(1, 16384, s_report.peak);
    TEST_ASSERT_EQUAL_UINT64(0U, s_report.clipped);
    TEST_ASSERT_UINT32_WITHIN(2U, 1000U, s_report.est_hz);
    TEST_ASSERT_EQUAL_UINT32(1000U, s_report.expect_hz);
    TEST_ASSERT_GREATER_OR_EQUAL_INT32(99, s_report.tone_pct);
}

static void test_other_frequency_has_low_share(void)
{
    fill_sine(700.0, 16384.0);
    measure(1000U, N);
    TEST_ASSERT_UINT32_WITHIN(2U, 700U, s_report.est_hz);
    TEST_ASSERT_LESS_OR_EQUAL_INT32(2, s_report.tone_pct);
}

static void test_noise_added_to_tone_lowers_share(void)
{
    fill_sine(1000.0, 8000.0);
    uint32_t lcg = 12345U;
    for (unsigned i = 0; i < N; i++) {
        lcg = lcg * 1664525U + 1013904223U;
        int32_t noise = (int32_t)((lcg >> 16) % 8001U) - 4000;
        s_buf[i] = (int16_t)(s_buf[i] + noise);
    }
    measure(1000U, N);
    /* Zero crossings over-count in noise this strong, so est_hz is only
     * checked to stay at or above the tone; the tone share is the robust
     * measure. */
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(1000U, s_report.est_hz);
    TEST_ASSERT_INT32_WITHIN(8, 86, s_report.tone_pct);   /* 32e6 / (32e6 + 5.3e6) */
}

static void test_clipping_is_counted(void)
{
    for (unsigned i = 0; i < N; i++) s_buf[i] = (i % 16U) < 8U ? INT16_MAX : INT16_MIN;
    measure(0U, N);
    TEST_ASSERT_EQUAL_UINT64(N, s_report.clipped);
    TEST_ASSERT_EQUAL_INT32(32768, s_report.peak);
    TEST_ASSERT_UINT32_WITHIN(2U, 1000U, s_report.est_hz);
}

static void test_no_expected_tone_reports_unknown_share(void)
{
    fill_sine(1000.0, 16384.0);
    measure(0U, N);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.expect_hz);
    TEST_ASSERT_EQUAL_INT32(-1, s_report.tone_pct);
    measure(8000U, N);                      /* at Nyquist: rejected */
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.expect_hz);
    TEST_ASSERT_EQUAL_INT32(-1, s_report.tone_pct);
}

static void test_small_wobble_below_hysteresis_is_not_a_frequency(void)
{
    fill_sine(1000.0, 100.0);               /* under MIC_METER_HYST */
    measure(0U, N);
    TEST_ASSERT_EQUAL_UINT32(0U, s_report.est_hz);
    TEST_ASSERT_UINT32_WITHIN(2U, 71U, s_report.rms);
}

static void test_feeding_in_pieces_matches_one_call(void)
{
    fill_sine(440.0, 12000.0);
    measure(440U, N);
    mic_meter_report_t whole = s_report;
    mic_meter_reset(&s_meter, FS, 440U);
    for (size_t off = 0; off < N; off += 320U) mic_meter_feed(&s_meter, s_buf + off, 320U);
    mic_meter_report(&s_meter, &s_report);
    TEST_ASSERT_EQUAL_UINT32(whole.rms, s_report.rms);
    TEST_ASSERT_EQUAL_UINT32(whole.est_hz, s_report.est_hz);
    TEST_ASSERT_EQUAL_INT32(whole.tone_pct, s_report.tone_pct);
    TEST_ASSERT_EQUAL_UINT64(whole.samples, s_report.samples);
}

static void test_share_unknown_before_first_block(void)
{
    fill_sine(1000.0, 16384.0);
    measure(1000U, MIC_METER_BLOCK - 1U);
    TEST_ASSERT_EQUAL_INT32(-1, s_report.tone_pct);
    measure(1000U, MIC_METER_BLOCK);
    TEST_ASSERT_GREATER_OR_EQUAL_INT32(99, s_report.tone_pct);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_empty_window_reports_nothing);
    RUN_TEST(test_silence_has_no_level_or_frequency);
    RUN_TEST(test_pure_tone_level_frequency_and_share);
    RUN_TEST(test_other_frequency_has_low_share);
    RUN_TEST(test_noise_added_to_tone_lowers_share);
    RUN_TEST(test_clipping_is_counted);
    RUN_TEST(test_no_expected_tone_reports_unknown_share);
    RUN_TEST(test_small_wobble_below_hysteresis_is_not_a_frequency);
    RUN_TEST(test_feeding_in_pieces_matches_one_call);
    RUN_TEST(test_share_unknown_before_first_block);
    return UNITY_END();
}
