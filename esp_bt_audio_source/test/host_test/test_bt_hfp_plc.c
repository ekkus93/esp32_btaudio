#include "unity.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bt_hfp_plc.h"

#define FS BT_HFP_PLC_FRAME_SAMPLES
#define MAX_RUN BT_HFP_PLC_MAX_CONCEALED_FRAMES
#define RT BT_HFP_PLC_RECONVERGE
#define OLAL BT_HFP_PLC_OVERLAP
#define SENTINEL ((int16_t)0x5A5A)

static bt_hfp_plc_t s_plc;
static uint32_t s_position;

void setUp(void)
{
    bt_hfp_plc_reset(&s_plc);
    s_position = 0U;
}

void tearDown(void) {}

static int16_t tone_at(uint32_t position, double hz, double amplitude)
{
    const double pi = 3.14159265358979323846;
    return (int16_t)lround(amplitude *
                           sin(2.0 * pi * hz * (double)position / 16000.0));
}

/* The next frame of a continuous tone; advances the stream position. */
static void next_tone(int16_t *out, double hz, double amplitude)
{
    for (size_t i = 0; i < FS; i++) {
        out[i] = tone_at(s_position + (uint32_t)i, hz, amplitude);
    }
    s_position += FS;
}

static void feed_good_tone(unsigned frames, double hz, double amplitude)
{
    int16_t in[FS];
    int16_t out[FS];
    for (unsigned n = 0; n < frames; n++) {
        next_tone(in, hz, amplitude);
        bt_hfp_plc_good_frame(&s_plc, in, out);
        TEST_ASSERT_EQUAL_INT16_ARRAY(in, out, FS);
    }
}

static int32_t peak_of(const int16_t *pcm, size_t first, size_t count)
{
    int32_t peak = 0;
    for (size_t i = first; i < first + count; i++) {
        int32_t magnitude = pcm[i] < 0 ? -(int32_t)pcm[i] : pcm[i];
        if (magnitude > peak) peak = magnitude;
    }
    return peak;
}

static void test_nothing_is_concealed_before_the_first_good_frame(void)
{
    int16_t out[FS];
    for (size_t i = 0; i < FS; i++) out[i] = SENTINEL;
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_EACH_EQUAL_INT16(SENTINEL, out, FS);
}

static void test_null_arguments_are_ignored(void)
{
    int16_t pcm[FS] = {0};
    bt_hfp_plc_reset(NULL);
    bt_hfp_plc_good_frame(NULL, pcm, pcm);
    bt_hfp_plc_good_frame(&s_plc, NULL, pcm);
    bt_hfp_plc_good_frame(&s_plc, pcm, NULL);
    TEST_ASSERT_FALSE(s_plc.primed);
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(NULL, NULL, pcm));
    feed_good_tone(1, 400.0, 1000.0);
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, NULL));
}

static void test_good_frames_pass_through_unchanged(void)
{
    feed_good_tone(12, 440.0, 12000.0);
    TEST_ASSERT_TRUE(s_plc.primed);
    TEST_ASSERT_EQUAL_UINT16(0, s_plc.bad_run);
}

static void test_good_frame_may_be_processed_in_place(void)
{
    int16_t expected[FS];
    int16_t pcm[FS];
    next_tone(expected, 440.0, 9000.0);
    memcpy(pcm, expected, sizeof(pcm));
    bt_hfp_plc_good_frame(&s_plc, pcm, pcm);
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, pcm, FS);
}

/* One lost frame of a steady tone is rebuilt closely enough that the gap is
 * a small error rather than 7.5 ms of silence. */
static void check_single_loss_is_rebuilt(double hz, double amplitude)
{
    int16_t truth[FS];
    int16_t out[FS];
    bt_hfp_plc_reset(&s_plc);
    s_position = 0U;
    feed_good_tone(6, hz, amplitude);
    next_tone(truth, hz, amplitude); /* the frame that is lost */
    /* Stand in for the decoder's tail with the true signal. */
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, truth, out));
    const int16_t tolerance = (int16_t)(amplitude * 0.08 + 2.0);
    for (size_t i = 0; i < FS; i++) {
        TEST_ASSERT_INT16_WITHIN(tolerance, truth[i], out[i]);
    }

    /* The frame after it starts on the substitute and ends on the input. */
    next_tone(truth, hz, amplitude);
    bt_hfp_plc_good_frame(&s_plc, truth, out);
    for (size_t i = 0; i < FS; i++) {
        TEST_ASSERT_INT16_WITHIN(tolerance, truth[i], out[i]);
    }
    TEST_ASSERT_EQUAL_INT16_ARRAY(&truth[RT + OLAL], &out[RT + OLAL],
                                  FS - RT - OLAL);
    TEST_ASSERT_EQUAL_UINT16(0, s_plc.bad_run);
}

static void test_single_lost_frame_of_a_tone_is_rebuilt(void)
{
    check_single_loss_is_rebuilt(400.0, 8000.0);
    check_single_loss_is_rebuilt(1000.0, 8000.0);
    check_single_loss_is_rebuilt(250.0, 20000.0);
    check_single_loss_is_rebuilt(800.0, 60.0); /* quiet: full precision */
}

static void test_concealed_frame_may_reuse_the_tail_buffer(void)
{
    int16_t separate[FS];
    int16_t shared[FS];
    int16_t tail[FS];
    bt_hfp_plc_t copy;
    feed_good_tone(6, 400.0, 8000.0);
    next_tone(tail, 400.0, 8000.0);
    copy = s_plc;
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, tail, separate));
    memcpy(shared, tail, sizeof(shared));
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&copy, shared, shared));
    TEST_ASSERT_EQUAL_INT16_ARRAY(separate, shared, FS);
}

static void test_a_run_of_losses_fades_out_then_stops(void)
{
    int16_t out[FS];
    int32_t previous_peak = INT32_MAX;
    feed_good_tone(6, 400.0, 10000.0);
    for (unsigned run = 1; run <= MAX_RUN; run++) {
        TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
        /* Compare the last tone period (40 samples) of each frame. */
        int32_t peak = peak_of(out, FS - 40U, 40U);
        if (run == 1U) {
            TEST_ASSERT_INT32_WITHIN(800, 10000, peak);
        } else {
            TEST_ASSERT_LESS_THAN_INT32(previous_peak, peak);
        }
        previous_peak = peak;
    }
    TEST_ASSERT_EQUAL_INT16(0, out[FS - 1U]);

    for (size_t i = 0; i < FS; i++) out[i] = SENTINEL;
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_EACH_EQUAL_INT16(SENTINEL, out, FS);
}

static void test_audio_fades_in_from_silence_after_a_long_gap(void)
{
    int16_t in[FS];
    int16_t out[FS];
    feed_good_tone(6, 400.0, 10000.0);
    for (unsigned run = 0; run < MAX_RUN + 3U; run++) {
        (void)bt_hfp_plc_bad_frame(&s_plc, NULL, out);
    }
    next_tone(in, 400.0, 10000.0);
    bt_hfp_plc_good_frame(&s_plc, in, out);
    TEST_ASSERT_EACH_EQUAL_INT16(0, out, RT);
    TEST_ASSERT_EQUAL_INT16_ARRAY(&in[RT + OLAL], &out[RT + OLAL],
                                  FS - RT - OLAL);

    /* A loss straight after must not replay audio from before the gap: the
     * only history is the one frame just played. */
    bt_hfp_plc_t before = s_plc;
    for (size_t i = 0; i + FS < BT_HFP_PLC_HISTORY; i++) {
        TEST_ASSERT_EQUAL_INT16(0, before.hist[i]);
    }
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
}

static void test_recovery_after_a_partial_fade_starts_at_the_faded_level(void)
{
    int16_t in[FS];
    int16_t out[FS];
    feed_good_tone(6, 400.0, 10000.0);
    for (unsigned run = 0; run < 5U; run++) {
        TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    }
    int32_t faded_peak = peak_of(out, FS - 40U, 40U);
    memset(in, 0, sizeof(in));
    bt_hfp_plc_good_frame(&s_plc, in, out);
    /* No jump back to full level while the decoder settles. */
    TEST_ASSERT_LESS_OR_EQUAL_INT32(faded_peak, peak_of(out, 0U, RT));
    TEST_ASSERT_EACH_EQUAL_INT16(0, &out[RT + OLAL], FS - RT - OLAL);
}

static void test_silence_is_concealed_with_silence(void)
{
    int16_t zeros[FS] = {0};
    int16_t out[FS];
    for (unsigned n = 0; n < 4U; n++) {
        bt_hfp_plc_good_frame(&s_plc, zeros, out);
    }
    for (size_t i = 0; i < FS; i++) out[i] = SENTINEL;
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_EACH_EQUAL_INT16(0, out, FS);
}

/* Full-scale input in both directions: nothing may overflow (the sanitizer
 * build checks the arithmetic) and the output stays in range. */
static void test_full_scale_input_does_not_overflow(void)
{
    int16_t in[FS];
    int16_t out[FS];
    int16_t tail[FS];
    for (unsigned n = 0; n < 6U; n++) {
        for (size_t i = 0; i < FS; i++) {
            in[i] = ((i / 20U) % 2U) == 0U ? INT16_MAX : INT16_MIN;
        }
        bt_hfp_plc_good_frame(&s_plc, in, out);
    }
    for (size_t i = 0; i < FS; i++) tail[i] = (i % 2U) ? INT16_MIN : INT16_MAX;
    for (unsigned run = 0; run < MAX_RUN; run++) {
        TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, tail, out));
    }
    bt_hfp_plc_good_frame(&s_plc, in, out);

    bt_hfp_plc_reset(&s_plc);
    for (size_t i = 0; i < FS; i++) in[i] = INT16_MIN;
    for (unsigned n = 0; n < 6U; n++) bt_hfp_plc_good_frame(&s_plc, in, out);
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, in, out));
    TEST_ASSERT_EQUAL_INT16(INT16_MIN, out[FS - 1U]);
}

static void test_reset_forgets_everything(void)
{
    int16_t out[FS];
    feed_good_tone(6, 400.0, 10000.0);
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    bt_hfp_plc_reset(&s_plc);
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_EACH_EQUAL_INT16(0, s_plc.hist, BT_HFP_PLC_BUFFER_SAMPLES);
}

/* ---- 8 kHz (CVSD) ---- */

#define NFS BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES
#define NRT (BT_HFP_PLC_RECONVERGE / 2U)
#define NOLAL (BT_HFP_PLC_OVERLAP / 2U)

static void next_tone_8k(int16_t *out, double hz, double amplitude)
{
    const double pi = 3.14159265358979323846;
    for (size_t i = 0; i < NFS; i++) {
        out[i] = (int16_t)lround(amplitude * sin(
            2.0 * pi * hz * (double)(s_position + (uint32_t)i) / 8000.0));
    }
    s_position += NFS;
}

static void feed_good_tone_8k(unsigned frames, double hz, double amplitude)
{
    int16_t in[NFS];
    int16_t out[NFS];
    for (unsigned n = 0; n < frames; n++) {
        next_tone_8k(in, hz, amplitude);
        bt_hfp_plc_good_frame(&s_plc, in, out);
        TEST_ASSERT_EQUAL_INT16_ARRAY(in, out, NFS);
    }
}

static void check_single_loss_is_rebuilt_8k(double hz, double amplitude)
{
    /* Guard samples prove a narrowband frame writes 60 samples, not 120. */
    int16_t truth[NFS];
    int16_t out[NFS + 8U];
    for (size_t i = 0; i < 8U; i++) out[NFS + i] = SENTINEL;
    bt_hfp_plc_reset_narrowband(&s_plc);
    s_position = 0U;
    feed_good_tone_8k(8, hz, amplitude);
    next_tone_8k(truth, hz, amplitude); /* the frame that is lost */
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    const int16_t tolerance = (int16_t)(amplitude * 0.08 + 2.0);
    for (size_t i = 0; i < NFS; i++) {
        TEST_ASSERT_INT16_WITHIN(tolerance, truth[i], out[i]);
    }

    next_tone_8k(truth, hz, amplitude);
    bt_hfp_plc_good_frame(&s_plc, truth, out);
    for (size_t i = 0; i < NFS; i++) {
        TEST_ASSERT_INT16_WITHIN(tolerance, truth[i], out[i]);
    }
    TEST_ASSERT_EQUAL_INT16_ARRAY(&truth[NRT + NOLAL], &out[NRT + NOLAL],
                                  NFS - NRT - NOLAL);
    TEST_ASSERT_EACH_EQUAL_INT16(SENTINEL, &out[NFS], 8);
}

static void test_narrowband_single_lost_frame_is_rebuilt(void)
{
    check_single_loss_is_rebuilt_8k(400.0, 8000.0);
    check_single_loss_is_rebuilt_8k(1000.0, 8000.0);
    check_single_loss_is_rebuilt_8k(250.0, 20000.0);
    check_single_loss_is_rebuilt_8k(800.0, 60.0);
}

static void test_narrowband_concealment_starts_without_a_dip(void)
{
    /* There is no decoder tail at 8 kHz. Starting the substitute by fading
     * up from nothing would notch the first millisecond. */
    int16_t truth[NFS];
    int16_t out[NFS];
    bt_hfp_plc_reset_narrowband(&s_plc);
    feed_good_tone_8k(8, 500.0, 10000.0);
    next_tone_8k(truth, 500.0, 10000.0);
    TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    for (size_t i = 0; i < NOLAL; i++) {
        TEST_ASSERT_INT16_WITHIN(800, truth[i], out[i]);
    }
}

static void test_narrowband_run_of_losses_fades_out_then_stops(void)
{
    int16_t out[NFS];
    int32_t previous_peak = INT32_MAX;
    bt_hfp_plc_reset_narrowband(&s_plc);
    feed_good_tone_8k(8, 400.0, 10000.0);
    for (unsigned run = 1; run <= MAX_RUN; run++) {
        TEST_ASSERT_TRUE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
        int32_t peak = peak_of(out, NFS - 20U, 20U); /* one tone period */
        if (run == 1U) {
            TEST_ASSERT_INT32_WITHIN(800, 10000, peak);
        } else {
            TEST_ASSERT_LESS_THAN_INT32(previous_peak, peak);
        }
        previous_peak = peak;
    }
    TEST_ASSERT_EQUAL_INT16(0, out[NFS - 1U]);
    for (size_t i = 0; i < NFS; i++) out[i] = SENTINEL;
    TEST_ASSERT_FALSE(bt_hfp_plc_bad_frame(&s_plc, NULL, out));
    TEST_ASSERT_EACH_EQUAL_INT16(SENTINEL, out, NFS);

    /* The next good frame fades in from silence, not from old audio. */
    int16_t in[NFS];
    next_tone_8k(in, 400.0, 10000.0);
    bt_hfp_plc_good_frame(&s_plc, in, out);
    TEST_ASSERT_EACH_EQUAL_INT16(0, out, NRT);
    TEST_ASSERT_EQUAL_INT16_ARRAY(&in[NRT + NOLAL], &out[NRT + NOLAL],
                                  NFS - NRT - NOLAL);
}

static void test_reset_selects_the_rate(void)
{
    bt_hfp_plc_reset_narrowband(&s_plc);
    TEST_ASSERT_TRUE(s_plc.narrowband);
    TEST_ASSERT_FALSE(s_plc.primed);
    bt_hfp_plc_reset(&s_plc);
    TEST_ASSERT_FALSE(s_plc.narrowband);
    bt_hfp_plc_reset_narrowband(NULL);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_is_concealed_before_the_first_good_frame);
    RUN_TEST(test_null_arguments_are_ignored);
    RUN_TEST(test_good_frames_pass_through_unchanged);
    RUN_TEST(test_good_frame_may_be_processed_in_place);
    RUN_TEST(test_single_lost_frame_of_a_tone_is_rebuilt);
    RUN_TEST(test_concealed_frame_may_reuse_the_tail_buffer);
    RUN_TEST(test_a_run_of_losses_fades_out_then_stops);
    RUN_TEST(test_audio_fades_in_from_silence_after_a_long_gap);
    RUN_TEST(test_recovery_after_a_partial_fade_starts_at_the_faded_level);
    RUN_TEST(test_silence_is_concealed_with_silence);
    RUN_TEST(test_full_scale_input_does_not_overflow);
    RUN_TEST(test_reset_forgets_everything);
    RUN_TEST(test_narrowband_single_lost_frame_is_rebuilt);
    RUN_TEST(test_narrowband_concealment_starts_without_a_dip);
    RUN_TEST(test_narrowband_run_of_losses_fades_out_then_stops);
    RUN_TEST(test_reset_selects_the_rate);
    return UNITY_END();
}
