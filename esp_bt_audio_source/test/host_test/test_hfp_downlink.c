#include <math.h>
#include <string.h>

#include "hfp_downlink.h"
#include "unity.h"

#define GEN 7U
#define FRAME_BYTES 120U

void setUp(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_init());
    hfp_downlink_stop();
}

void tearDown(void) {}

static hfp_downlink_stats_t stats(void)
{
    hfp_downlink_stats_t out;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_get_stats(&out));
    return out;
}

static void fill_stereo(int16_t *dst, size_t frames, int16_t left,
                        int16_t right)
{
    for (size_t i = 0; i < frames; i++) {
        dst[2U * i] = left;
        dst[2U * i + 1U] = right;
    }
}

/* Playback source stubs. */
static unsigned s_source_calls;
static esp_err_t s_source_result;
static int16_t s_source_value;

static esp_err_t constant_source(uint8_t *buffer, size_t size,
                                 size_t *bytes_read)
{
    s_source_calls++;
    if (s_source_result != ESP_OK) return s_source_result;
    int16_t *out = (int16_t *)buffer;
    for (size_t i = 0; i < size / sizeof(int16_t); i++) out[i] = s_source_value;
    *bytes_read = size;
    return ESP_OK;
}

static void reset_source(int16_t value)
{
    s_source_calls = 0U;
    s_source_result = ESP_OK;
    s_source_value = value;
}

static void test_start_rejects_bad_arguments(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_start(0U, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_start(GEN, 48000U, 11025U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_start(GEN, 4000U, 8000U));
    TEST_ASSERT_FALSE(hfp_downlink_is_active(NULL));
}

static void test_inactive_session_rejects_work(void)
{
    int16_t in[4] = {0};
    uint8_t frame[FRAME_BYTES];
    reset_source(100);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_feed_stereo16(in, 2U, GEN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_pump(constant_source, FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    TEST_ASSERT_EQUAL_UINT(0U, s_source_calls);
}

static void test_downmix_and_rate_conversion_are_exact(void)
{
    /* 48 kHz -> 8 kHz: six input frames per output sample. */
    int16_t in[2U * 360U];
    fill_stereo(in, 360U, 1000, 3000);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 360U, GEN));

    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(360U, s.source_frames);
    TEST_ASSERT_EQUAL_UINT64(60U, s.voice_samples);
    TEST_ASSERT_EQUAL_UINT(FRAME_BYTES, s.ring_used);

    int16_t frame[FRAME_BYTES / 2U];
    size_t audio = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame((uint8_t *)frame, FRAME_BYTES, GEN, &audio));
    TEST_ASSERT_EQUAL_UINT(FRAME_BYTES, audio);
    for (size_t i = 0; i < FRAME_BYTES / 2U; i++) {
        TEST_ASSERT_EQUAL_INT16(2000, frame[i]);
    }
    s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
}

static void test_partial_window_carries_across_feeds(void)
{
    int16_t in[2U * 4U];
    fill_stereo(in, 4U, 600, 600);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 4U, GEN));
    TEST_ASSERT_EQUAL_UINT64(0U, stats().voice_samples);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 2U, GEN));
    TEST_ASSERT_EQUAL_UINT64(1U, stats().voice_samples);
}

static void test_empty_ring_gives_counted_silence(void)
{
    uint8_t frame[FRAME_BYTES];
    memset(frame, 0x55, sizeof(frame));
    size_t audio = 99U;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, &audio));
    TEST_ASSERT_EQUAL_UINT(0U, audio);
    for (size_t i = 0; i < FRAME_BYTES; i++) TEST_ASSERT_EQUAL_UINT8(0U, frame[i]);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.silent_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.partial_frames);
    TEST_ASSERT_EQUAL_UINT64(FRAME_BYTES, s.silence_bytes);
}

static void test_short_ring_is_padded_and_counted_partial(void)
{
    int16_t in[2U * 60U];
    fill_stereo(in, 60U, 500, 500); /* 10 voice samples */
    int16_t frame[FRAME_BYTES / 2U];
    size_t audio = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 60U, GEN));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame((uint8_t *)frame, FRAME_BYTES, GEN, &audio));
    TEST_ASSERT_EQUAL_UINT(20U, audio);
    for (size_t i = 0; i < 10U; i++) TEST_ASSERT_EQUAL_INT16(500, frame[i]);
    for (size_t i = 10U; i < FRAME_BYTES / 2U; i++) TEST_ASSERT_EQUAL_INT16(0, frame[i]);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.partial_frames);
    TEST_ASSERT_EQUAL_UINT64(FRAME_BYTES - 20U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT(0U, s.ring_used);
}

static void test_pump_fills_to_target_and_stops(void)
{
    reset_source(1234);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(constant_source, FRAME_BYTES, GEN));
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_TRUE(s.ring_used >= FRAME_BYTES * HFP_DOWNLINK_TARGET_FILL_FRAMES);
    TEST_ASSERT_TRUE(s_source_calls <= HFP_DOWNLINK_MAX_PULLS_PER_PUMP);
    TEST_ASSERT_EQUAL_UINT64(s_source_calls, s.source_pulls);

    /* Already at target: a second pump must not pull again. */
    const unsigned calls = s_source_calls;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(constant_source, FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL_UINT(calls, s_source_calls);

    int16_t frame[FRAME_BYTES / 2U];
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame((uint8_t *)frame, FRAME_BYTES, GEN, NULL));
    for (size_t i = 0; i < FRAME_BYTES / 2U; i++) TEST_ASSERT_EQUAL_INT16(1234, frame[i]);
}

static void test_pump_reports_source_error(void)
{
    reset_source(1);
    s_source_result = ESP_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, hfp_downlink_pump(constant_source, FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL_UINT(1U, s_source_calls);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.source_errors);
    TEST_ASSERT_EQUAL_UINT64(0U, s.source_pulls);
}

static void test_pump_and_read_reject_bad_frame_sizes(void)
{
    uint8_t frame[HFP_DOWNLINK_MAX_FRAME_BYTES + 2U];
    reset_source(1);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_pump(constant_source, 0U, GEN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_pump(constant_source, 121U, GEN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_pump(NULL, FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      hfp_downlink_read_frame(frame, HFP_DOWNLINK_MAX_FRAME_BYTES + 2U, GEN, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, hfp_downlink_read_frame(NULL, FRAME_BYTES, GEN, NULL));
    TEST_ASSERT_EQUAL_UINT(0U, s_source_calls);
}

static void test_overflow_drops_new_audio_and_counts_it(void)
{
    /* 8 kHz -> 8 kHz keeps every sample, so 256 frames are 512 ring bytes. */
    int16_t in[2U * HFP_DOWNLINK_SOURCE_CHUNK_FRAMES];
    fill_stereo(in, HFP_DOWNLINK_SOURCE_CHUNK_FRAMES, 10, 10);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    for (unsigned i = 0U; i < 12U; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, HFP_DOWNLINK_SOURCE_CHUNK_FRAMES, GEN));
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_TRUE(s.ring_used <= HFP_DOWNLINK_RING_BYTES);
    TEST_ASSERT_TRUE(s.overflow_samples > 0U);
    TEST_ASSERT_EQUAL_UINT64(12U * HFP_DOWNLINK_SOURCE_CHUNK_FRAMES, s.voice_samples);
    TEST_ASSERT_EQUAL_UINT64(s.voice_samples * 2U, s.ring_used + s.overflow_samples * 2U);
}

static void test_wrong_generation_is_rejected_and_counted(void)
{
    int16_t in[2U * 6U];
    uint8_t frame[FRAME_BYTES];
    fill_stereo(in, 6U, 1, 1);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_feed_stereo16(in, 6U, GEN + 1U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN - 1U, NULL));
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(2U, s.stale_operations);
    TEST_ASSERT_EQUAL_UINT64(0U, s.voice_samples);
    TEST_ASSERT_EQUAL_UINT64(0U, s.frames_read);
}

static void test_restart_discards_old_session_audio(void)
{
    int16_t in[2U * 360U];
    fill_stereo(in, 360U, 4000, 4000);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 360U, GEN));
    /* Leave a partial converter window behind as well. */
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 3U, GEN));

    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN + 1U, 48000U, 8000U));
    uint32_t generation = 0U;
    TEST_ASSERT_TRUE(hfp_downlink_is_active(&generation));
    TEST_ASSERT_EQUAL_UINT32(GEN + 1U, generation);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT(0U, s.ring_used);
    TEST_ASSERT_EQUAL_UINT64(0U, s.voice_samples);
    TEST_ASSERT_TRUE(s.sessions_started >= 2U);

    /* A clean phase: exactly six new frames make one sample of the new value. */
    fill_stereo(in, 6U, -700, -700);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 6U, GEN + 1U));
    int16_t frame[FRAME_BYTES / 2U];
    size_t audio = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame((uint8_t *)frame, FRAME_BYTES, GEN + 1U, &audio));
    TEST_ASSERT_EQUAL_UINT(2U, audio);
    TEST_ASSERT_EQUAL_INT16(-700, frame[0]);
    /* The old generation can no longer read. */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_read_frame((uint8_t *)frame, FRAME_BYTES, GEN, NULL));
}

static void test_restart_with_same_generation_starts_empty(void)
{
    /* The downlink pauses and resumes inside one call when A2DP streams. */
    int16_t in[2U * 360U];
    fill_stereo(in, 360U, 4000, 4000);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 360U, GEN));
    hfp_downlink_stop();
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    TEST_ASSERT_EQUAL_UINT(0U, stats().ring_used);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 6U, GEN));
    TEST_ASSERT_EQUAL_UINT(2U, stats().ring_used);
}

static void test_stop_ends_the_session(void)
{
    uint8_t frame[FRAME_BYTES];
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 48000U, 8000U));
    hfp_downlink_stop();
    TEST_ASSERT_FALSE(hfp_downlink_is_active(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    TEST_ASSERT_FALSE(stats().active);
}

/* 1 kHz at 44.1 kHz stereo must come out as 1 kHz at 8 kHz: 8 samples per
 * cycle, so two rising zero crossings are 8 samples apart on average. */
static double s_tone_phase;
static esp_err_t tone_source(uint8_t *buffer, size_t size, size_t *bytes_read)
{
    int16_t *out = (int16_t *)buffer;
    for (size_t i = 0; i < size / (2U * sizeof(int16_t)); i++) {
        int16_t v = (int16_t)(12000.0 * sin(s_tone_phase));
        s_tone_phase += 2.0 * M_PI * 1000.0 / 44100.0;
        out[2U * i] = v;
        out[2U * i + 1U] = v;
    }
    *bytes_read = size;
    return ESP_OK;
}

static void test_44k1_tone_keeps_its_frequency_and_level(void)
{
    s_tone_phase = 0.0;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    enum { FRAMES = 200, SAMPLES = FRAMES * (FRAME_BYTES / 2) };
    static int16_t voice[SAMPLES];
    for (int f = 0; f < FRAMES; f++) {
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(tone_source, FRAME_BYTES, GEN));
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(
            (uint8_t *)&voice[f * (FRAME_BYTES / 2)], FRAME_BYTES, GEN, NULL));
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(FRAMES, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(0U, s.overflow_samples);

    int crossings = 0;
    int peak = 0;
    for (int i = 1; i < SAMPLES; i++) {
        if (voice[i - 1] < 0 && voice[i] >= 0) crossings++;
        if (voice[i] > peak) peak = voice[i];
    }
    /* 12000 samples at 8 kHz are 1.5 s: 1500 cycles of 1 kHz. */
    TEST_ASSERT_INT_WITHIN(3, 1500, crossings);
    /* The boxcar average costs a little level at 1 kHz, not much. */
    TEST_ASSERT_TRUE(peak > 9000);
    TEST_ASSERT_TRUE(peak <= 12000);
    /* Output sample count tracks the rate ratio. */
    TEST_ASSERT_INT_WITHIN(60, (int)((double)s.source_frames * 8000.0 / 44100.0),
                           (int)s.voice_samples);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_rejects_bad_arguments);
    RUN_TEST(test_inactive_session_rejects_work);
    RUN_TEST(test_downmix_and_rate_conversion_are_exact);
    RUN_TEST(test_partial_window_carries_across_feeds);
    RUN_TEST(test_empty_ring_gives_counted_silence);
    RUN_TEST(test_short_ring_is_padded_and_counted_partial);
    RUN_TEST(test_pump_fills_to_target_and_stops);
    RUN_TEST(test_pump_reports_source_error);
    RUN_TEST(test_pump_and_read_reject_bad_frame_sizes);
    RUN_TEST(test_overflow_drops_new_audio_and_counts_it);
    RUN_TEST(test_wrong_generation_is_rejected_and_counted);
    RUN_TEST(test_restart_discards_old_session_audio);
    RUN_TEST(test_restart_with_same_generation_starts_empty);
    RUN_TEST(test_stop_ends_the_session);
    RUN_TEST(test_44k1_tone_keeps_its_frequency_and_level);
    return UNITY_END();
}
