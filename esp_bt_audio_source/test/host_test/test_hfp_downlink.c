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

/* ---- Underrun alert --------------------------------------------------- */

static void read_silent_frames(unsigned count)
{
    uint8_t frame[FRAME_BYTES];
    for (unsigned i = 0U; i < count; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    }
}

static void read_full_frames(unsigned count)
{
    /* 8 kHz in, 8 kHz out: 60 stereo frames make exactly one SCO frame. */
    int16_t in[2U * 60U];
    uint8_t frame[FRAME_BYTES];
    fill_stereo(in, 60U, 300, 300);
    for (unsigned i = 0U; i < count; i++) {
        size_t audio = 0U;
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 60U, GEN));
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, &audio));
        TEST_ASSERT_EQUAL_UINT(FRAME_BYTES, audio);
    }
}

static void test_isolated_underrun_is_counted_without_alert(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    read_full_frames(5U);
    read_silent_frames(1U);
    read_full_frames(5U);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT32(0U, s.consecutive_underruns);
    TEST_ASSERT_EQUAL_UINT32(1U, s.max_consecutive_underruns);
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_alerts);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));
}

static void test_alert_raises_exactly_at_threshold_and_once(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES - 1U);
    TEST_ASSERT_FALSE(stats().underrun_alert_active);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));

    read_silent_frames(1U);
    TEST_ASSERT_TRUE(stats().underrun_alert_active);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_UNDERRUN, hfp_downlink_take_alert(GEN));
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));

    /* A long underrun is still one alert. */
    read_silent_frames(500U);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.underrun_alerts);
    TEST_ASSERT_EQUAL_UINT32(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES + 500U,
                             s.max_consecutive_underruns);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));
}

static void test_broken_run_of_underruns_does_not_alert(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    for (unsigned i = 0U; i < 10U; i++) {
        read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES - 1U);
        read_full_frames(1U);
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_alerts);
    TEST_ASSERT_EQUAL_UINT64(10U * (HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES - 1U),
                             s.underrun_frames);
}

static void test_partial_frames_count_toward_the_alert(void)
{
    int16_t in[2U * 10U];
    uint8_t frame[FRAME_BYTES];
    fill_stereo(in, 10U, 300, 300);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    for (unsigned i = 0U; i < HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 10U, GEN));
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES, s.partial_frames);
    TEST_ASSERT_TRUE(s.underrun_alert_active);
}

static void test_skipped_frames_count_toward_the_alert(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_note_skipped_frames(
        HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES - 1U, GEN));
    TEST_ASSERT_FALSE(stats().underrun_alert_active);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_note_skipped_frames(1U, GEN));
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_TRUE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT64(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES, s.skipped_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      hfp_downlink_note_skipped_frames(1U, GEN + 1U));
}

static void test_alert_clears_only_after_sustained_clean_audio(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_UNDERRUN, hfp_downlink_take_alert(GEN));

    read_full_frames(HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES - 1U);
    TEST_ASSERT_TRUE(stats().underrun_alert_active);
    /* One more underrun restarts the clean count without a second alert. */
    read_silent_frames(1U);
    read_full_frames(HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES - 1U);
    TEST_ASSERT_TRUE(stats().underrun_alert_active);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));

    read_full_frames(1U);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT64(1U, s.underrun_alerts);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_RECOVERED, hfp_downlink_take_alert(GEN));
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));

    /* A second episode is a second alert. */
    read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
    TEST_ASSERT_EQUAL_UINT64(2U, stats().underrun_alerts);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_UNDERRUN, hfp_downlink_take_alert(GEN));
}

static void test_raise_and_clear_between_polls_cancel_out(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
    read_full_frames(HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES);
    TEST_ASSERT_EQUAL_UINT64(1U, stats().underrun_alerts);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));
}

static void test_new_session_starts_with_the_alert_clear(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    read_silent_frames(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_UNDERRUN, hfp_downlink_take_alert(GEN));

    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 8000U, 8000U));
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT32(0U, s.consecutive_underruns);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));
    /* A stale generation or a stopped session reports nothing. */
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN + 1U));
    hfp_downlink_stop();
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(GEN));
}

static void test_failing_source_raises_the_alert(void)
{
    uint8_t frame[FRAME_BYTES];
    reset_source(1);
    s_source_result = ESP_ERR_INVALID_STATE;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    for (unsigned i = 0U; i < HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES; i++) {
        (void)hfp_downlink_pump(constant_source, FRAME_BYTES, GEN);
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES, s.source_errors);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_UNDERRUN, hfp_downlink_take_alert(GEN));
}

/* ---- Timing ----------------------------------------------------------- */

/* One sender tick: top the ring up, then take one SCO frame. Returns the
 * number of source pulls the tick made. */
static unsigned tick(hfp_downlink_source_read_fn source)
{
    uint8_t frame[FRAME_BYTES];
    const unsigned before = s_source_calls;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(source, FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, FRAME_BYTES, GEN, NULL));
    return s_source_calls - before;
}

static void test_first_frame_after_start_is_full_at_every_input_rate(void)
{
    static const uint32_t rates[] = {8000U, 16000U, 22050U, 32000U, 44100U, 48000U, 96000U};
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        reset_source(77);
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, rates[r], 8000U));
        const unsigned pulls = tick(constant_source);
        hfp_downlink_stats_t s = stats();
        TEST_ASSERT_EQUAL_UINT64_MESSAGE(1U, s.full_frames, "first frame must be full");
        TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
        TEST_ASSERT_TRUE_MESSAGE(pulls <= HFP_DOWNLINK_MAX_PULLS_PER_PUMP, "pull cap");
        TEST_ASSERT_TRUE(pulls >= 1U);
    }
}

static void test_steady_state_consumes_the_source_in_real_time(void)
{
    /* 10000 ticks are 75 s of call. The source must be read at its own rate:
     * 44100 * 0.0075 = 330.75 stereo frames per tick, no faster and no
     * slower, or the playback ring upstream would overflow or underrun. */
    enum { TICKS = 10000 };
    reset_source(500);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    for (int i = 0; i < TICKS; i++) (void)tick(constant_source);

    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(TICKS, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(0U, s.overflow_samples);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
    const double expected = (double)TICKS * 44100.0 * 0.0075;
    /* Within what the ring may hold ahead: the fill target plus one pull. */
    const double slack = 3.0 * HFP_DOWNLINK_SOURCE_CHUNK_FRAMES +
                         2.0 * 60.0 * 44100.0 / 8000.0;
    TEST_ASSERT_TRUE((double)s.source_frames >= expected);
    TEST_ASSERT_TRUE((double)s.source_frames <= expected + slack);
}

/* mSBC: the sender takes 240-byte frames (120 samples of 16 kHz PCM) every
 * 7.5 ms and encodes each into one 57-byte frame. */
static unsigned tick_wideband(hfp_downlink_source_read_fn source)
{
    enum { WB_FRAME_BYTES = 240 };
    uint8_t frame[WB_FRAME_BYTES];
    const unsigned before = s_source_calls;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(source, WB_FRAME_BYTES, GEN));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, WB_FRAME_BYTES, GEN, NULL));
    return s_source_calls - before;
}

static void test_wideband_frames_are_full_and_consume_in_real_time(void)
{
    static const uint32_t rates[] = {16000U, 22050U, 44100U, 48000U};
    enum { TICKS = 4000 };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        reset_source(500);
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, rates[r], 16000U));
        for (int i = 0; i < TICKS; i++) {
            TEST_ASSERT_TRUE(tick_wideband(constant_source) <=
                             HFP_DOWNLINK_MAX_PULLS_PER_PUMP);
        }
        hfp_downlink_stats_t s = stats();
        TEST_ASSERT_EQUAL_UINT64(TICKS, s.full_frames);
        TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
        TEST_ASSERT_EQUAL_UINT64(0U, s.overflow_samples);
        TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
        const double expected = (double)TICKS * (double)rates[r] * 0.0075;
        const double slack = 3.0 * HFP_DOWNLINK_SOURCE_CHUNK_FRAMES +
                             2.0 * 120.0 * (double)rates[r] / 16000.0;
        TEST_ASSERT_TRUE((double)s.source_frames >= expected);
        TEST_ASSERT_TRUE((double)s.source_frames <= expected + slack);
    }
}

static void test_codec_change_restart_drops_old_rate_audio(void)
{
    /* A call at 8 kHz ends with audio still queued; the next one on the same
     * generation runs at 16 kHz. Nothing converted for the old rate may be
     * played at the new one. */
    uint8_t frame[240];
    size_t audio = 0U;
    reset_source(900);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_pump(constant_source, FRAME_BYTES, GEN));
    TEST_ASSERT_TRUE(stats().ring_used > 0U);

    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 16000U));
    TEST_ASSERT_EQUAL_size_t(0U, stats().ring_used);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(frame, sizeof(frame), GEN, &audio));
    TEST_ASSERT_EQUAL_size_t(0U, audio);
    TEST_ASSERT_EACH_EQUAL_UINT8(0, frame, sizeof(frame));
}

static void test_queued_audio_stays_within_the_latency_bound(void)
{
    /* Latency added by the ring: never more than the fill target plus what
     * one source pull converts to (under 45 ms at 8 kHz). */
    reset_source(500);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    for (int i = 0; i < 4000; i++) (void)tick(constant_source);
    hfp_downlink_stats_t s = stats();
    const size_t one_pull_bytes =
        ((HFP_DOWNLINK_SOURCE_CHUNK_FRAMES * 8000U) / 44100U + 1U) * 2U;
    const size_t bound =
        FRAME_BYTES * HFP_DOWNLINK_TARGET_FILL_FRAMES + one_pull_bytes;
    TEST_ASSERT_TRUE_MESSAGE(s.ring_peak_used <= bound, "ring latency bound");
    TEST_ASSERT_TRUE(bound * 1000U / (8000U * 2U) < 45U);
}

static void test_pulls_per_tick_are_bounded_and_even(void)
{
    reset_source(500);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    (void)tick(constant_source); /* start-up fill */
    unsigned max_pulls = 0U;
    for (int i = 0; i < 2000; i++) {
        const unsigned pulls = tick(constant_source);
        if (pulls > max_pulls) max_pulls = pulls;
    }
    /* 330.75 frames per tick from 256-frame pulls: one or two pulls. */
    TEST_ASSERT_TRUE_MESSAGE(max_pulls <= 2U, "steady-state pulls per tick");
}

static void test_missed_ticks_do_not_cause_a_catch_up_burst(void)
{
    /* The sender skips late frames. After a gap the next ticks must look
     * like any others: no extra source reads to make up for lost time. */
    reset_source(500);
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    for (int i = 0; i < 200; i++) (void)tick(constant_source);
    const hfp_downlink_stats_t before = stats();

    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_note_skipped_frames(5U, GEN));
    unsigned max_pulls = 0U;
    for (int i = 0; i < 200; i++) {
        const unsigned pulls = tick(constant_source);
        if (pulls > max_pulls) max_pulls = pulls;
    }
    const hfp_downlink_stats_t after = stats();
    TEST_ASSERT_TRUE(max_pulls <= 2U);
    TEST_ASSERT_EQUAL_UINT64(before.full_frames + 200U, after.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, after.overflow_samples);
    TEST_ASSERT_EQUAL_UINT64(5U, after.skipped_frames);
    TEST_ASSERT_EQUAL_UINT64(5U, after.underrun_frames);
    TEST_ASSERT_FALSE(after.underrun_alert_active);
    const double per_tick =
        (double)(after.source_frames - before.source_frames) / 200.0;
    TEST_ASSERT_TRUE(per_tick > 325.0 && per_tick < 337.0);
}

static void test_conversion_has_no_long_run_drift(void)
{
    /* Ten minutes of 44.1 kHz playback must give ten minutes of 8 kHz voice
     * to within one sample: any drift would grow into audible latency. */
    static int16_t in[2U * 441U];
    fill_stereo(in, 441U, 100, 100);
    uint8_t sink[HFP_DOWNLINK_MAX_FRAME_BYTES];
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(GEN, 44100U, 8000U));
    for (int i = 0; i < 60000; i++) { /* 60000 * 10 ms */
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_feed_stereo16(in, 441U, GEN));
        TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(sink, 160U, GEN, NULL));
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(60000ULL * 441ULL, s.source_frames);
    TEST_ASSERT_UINT64_WITHIN(1U, 600ULL * 8000ULL, s.voice_samples);
    TEST_ASSERT_EQUAL_UINT64(0U, s.overflow_samples);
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
    RUN_TEST(test_isolated_underrun_is_counted_without_alert);
    RUN_TEST(test_alert_raises_exactly_at_threshold_and_once);
    RUN_TEST(test_broken_run_of_underruns_does_not_alert);
    RUN_TEST(test_partial_frames_count_toward_the_alert);
    RUN_TEST(test_skipped_frames_count_toward_the_alert);
    RUN_TEST(test_alert_clears_only_after_sustained_clean_audio);
    RUN_TEST(test_raise_and_clear_between_polls_cancel_out);
    RUN_TEST(test_new_session_starts_with_the_alert_clear);
    RUN_TEST(test_failing_source_raises_the_alert);
    RUN_TEST(test_first_frame_after_start_is_full_at_every_input_rate);
    RUN_TEST(test_steady_state_consumes_the_source_in_real_time);
    RUN_TEST(test_queued_audio_stays_within_the_latency_bound);
    RUN_TEST(test_pulls_per_tick_are_bounded_and_even);
    RUN_TEST(test_missed_ticks_do_not_cause_a_catch_up_burst);
    RUN_TEST(test_conversion_has_no_long_run_drift);
    RUN_TEST(test_wideband_frames_are_full_and_consume_in_real_time);
    RUN_TEST(test_codec_change_restart_drops_old_rate_audio);
    return UNITY_END();
}
