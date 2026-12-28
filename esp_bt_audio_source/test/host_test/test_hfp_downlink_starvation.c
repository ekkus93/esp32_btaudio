/* PR #5 review, R4: playback starvation must reach the HFP downlink counters.
 *
 * Nothing between the playback ring and the SCO frame is faked here: the
 * real audio_processor_read.c reads the real playback ring, and the real
 * hfp_downlink.c converts and queues what it supplied. A synthetic reader
 * that returns an error cannot show the reviewed failure, which was a real
 * reader reporting its own zero padding as audio.
 *
 * tick() is the per-frame work of the device's sender task
 * (bt_hfp_downlink.c, which needs the Bluetooth stack): pump, take a frame,
 * poll the alert. The alert's effect on session health is the production
 * bt_hfp_downlink_alert.c. */
#include <string.h>

#include "unity.h"
#include "audio_processor.h"
#include "audio_processor_internal.h"
#include "audio_ringbuffer.h"
#include "bt_duplex_state.h"
#include "bt_hfp_downlink_alert.h"
#include "bt_hfp_event_command_stub.h"
#include "hfp_downlink.h"

uint32_t audio_processor_test_get_tag_miss_count(void) { return 0; }
void beep_overlay_hold(void) {}
void beep_overlay_restart(void) {}

#define PEER "AA:BB:CC:DD:EE:FF"
#define PLAYBACK_HZ 44100U
#define CVSD_HZ 8000U
#define MSBC_HZ 16000U
#define CVSD_FRAME 120U   /* 60 samples, 7.5 ms */
#define MSBC_FRAME 240U   /* 120 samples, 7.5 ms, before encoding */
#define PLAYBACK_RING_BYTES 16384U

static uint32_t s_gen;
static bool s_alert_owned;
static unsigned s_raised;
static unsigned s_recovered;
static uint8_t s_frame[HFP_DOWNLINK_MAX_FRAME_BYTES];
static size_t s_last_audio_bytes;

void setUp(void)
{
    if (s_audio_ring != NULL) audio_rb_deinit(s_audio_ring);
    s_audio_ring = NULL;
    TEST_ASSERT_EQUAL(ESP_OK,
                      audio_rb_init(&s_audio_ring, PLAYBACK_RING_BYTES, false));
    s_is_initialized = true;
    s_drop_ring_audio = false;
    s_volume_gain = 100;
    memset(&s_audio_stats, 0, sizeof(s_audio_stats));
    s_audio_config.sample_rate = AUDIO_SAMPLE_RATE_44K;
    s_audio_config.bit_depth = AUDIO_BIT_DEPTH_16;
    s_audio_config.channels = AUDIO_CHANNEL_STEREO;

    bt_duplex_state_deinit();
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_state_init());
    bt_duplex_test_reset();
    s_gen = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
                                  PEER, BT_DUPLEX_MODE_AUTO, &s_gen));

    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_init());
    hfp_downlink_stop();
    bt_hfp_downlink_alert_set_before_change_hook_for_test(NULL);
    bt_hfp_event_command_stub_reset();
    s_alert_owned = false;
    s_raised = 0U;
    s_recovered = 0U;
    s_last_audio_bytes = 0U;
}

void tearDown(void)
{
    hfp_downlink_stop();
    bt_duplex_state_deinit();
    audio_rb_deinit(s_audio_ring);
    s_audio_ring = NULL;
}

/* Put stereo playback frames of one sample value into the playback ring. */
static size_t play(size_t frames, int16_t value)
{
    int16_t chunk[2U * 64U];
    for (size_t i = 0; i < 2U * 64U; i++) chunk[i] = value;
    size_t done = 0U;
    while (done < frames) {
        size_t step = frames - done;
        if (step > 64U) step = 64U;
        const size_t bytes = step * 4U;
        if (audio_rb_available_to_write(s_audio_ring) < bytes) break;
        TEST_ASSERT_EQUAL_size_t(
            bytes, audio_rb_write(s_audio_ring, (const uint8_t *)chunk, bytes));
        done += step;
    }
    return done;
}

static void keep_playing(int16_t value)
{
    (void)play(PLAYBACK_RING_BYTES / 4U, value);
}

static void tick(size_t frame_bytes)
{
    (void)hfp_downlink_pump(audio_processor_read_available, frame_bytes, s_gen);
    memset(s_frame, 0x55, sizeof(s_frame));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_read_frame(
                                  s_frame, frame_bytes, s_gen,
                                  &s_last_audio_bytes));
    switch (hfp_downlink_take_alert(s_gen)) {
    case HFP_DOWNLINK_ALERT_UNDERRUN:
        s_raised++;
        bt_hfp_downlink_alert_report(true, s_gen, &s_alert_owned);
        break;
    case HFP_DOWNLINK_ALERT_RECOVERED:
        s_recovered++;
        bt_hfp_downlink_alert_report(false, s_gen, &s_alert_owned);
        break;
    default:
        break;
    }
}

static hfp_downlink_stats_t stats(void)
{
    hfp_downlink_stats_t s;
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_get_stats(&s));
    return s;
}

static bt_duplex_snapshot_t session(void)
{
    static bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    return snapshot;
}

static bool frame_is_all(size_t frame_bytes, int16_t value)
{
    const int16_t *pcm = (const int16_t *)s_frame;
    for (size_t i = 0; i < frame_bytes / 2U; i++) {
        if (pcm[i] != value) return false;
    }
    return true;
}

/* The reviewed case: both rings empty. Before the fix this gave 20 full
 * frames, no underrun, no padding and no alert. */
static void empty_rings_are_counted(uint32_t codec_hz, size_t frame_bytes)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, codec_hz));
    for (unsigned i = 0; i < 19U; i++) tick(frame_bytes);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(19U, s.underrun_frames);
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT(0U, s_raised);

    tick(frame_bytes);
    s = stats();
    TEST_ASSERT_EQUAL_UINT64(20U, s.frames_read);
    TEST_ASSERT_EQUAL_UINT64(20U, s.silent_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.partial_frames);
    TEST_ASSERT_EQUAL_UINT64(20U * frame_bytes, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(20U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.skipped_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.voice_samples);
    TEST_ASSERT_EQUAL_UINT64(0U, s.source_errors);
    TEST_ASSERT_EQUAL_UINT64(1U, s.underrun_alerts);
    TEST_ASSERT_TRUE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);
    TEST_ASSERT_TRUE(frame_is_all(frame_bytes, 0));
    /* A dry source costs one read per frame, not the whole pull budget. */
    TEST_ASSERT_EQUAL_UINT64(20U, s.source_pulls);

    char line[192];
    TEST_ASSERT_GREATER_THAN_size_t(
        0U, hfp_downlink_format_underrun_stats(&s, line, sizeof(line)));
    TEST_ASSERT_EQUAL_STRING(
        "UNDERRUN_ALERT=ACTIVE,ALERTS=1,UNDERRUN_FRAMES=20,SKIPPED_FRAMES=0,"
        "CONSECUTIVE=20,MAX_CONSECUTIVE=20,ALERT_AT=20,CLEAR_AT=133",
        line);

    /* More starvation does not alert again. */
    for (unsigned i = 0; i < 30U; i++) tick(frame_bytes);
    TEST_ASSERT_EQUAL_UINT64(1U, stats().underrun_alerts);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);
}

static void test_20_empty_cvsd_frames_are_2400_padding_bytes_and_one_alert(void)
{
    empty_rings_are_counted(CVSD_HZ, CVSD_FRAME);
}

static void test_20_empty_msbc_frames_are_4800_padding_bytes_and_one_alert(void)
{
    empty_rings_are_counted(MSBC_HZ, MSBC_FRAME);
}

static void test_a2dp_read_contract_is_unchanged(void)
{
    uint8_t buffer[64];
    size_t got = 0U;
    memset(buffer, 0xA5, sizeof(buffer));
    TEST_ASSERT_EQUAL(ESP_OK, audio_processor_read(buffer, sizeof(buffer), &got));
    TEST_ASSERT_EQUAL_size_t(sizeof(buffer), got);
    for (size_t i = 0; i < sizeof(buffer); i++) TEST_ASSERT_EQUAL_UINT8(0, buffer[i]);

    TEST_ASSERT_EQUAL_size_t(4U, play(4U, 1000));
    TEST_ASSERT_EQUAL(ESP_OK, audio_processor_read(buffer, sizeof(buffer), &got));
    TEST_ASSERT_EQUAL_size_t(sizeof(buffer), got);
    TEST_ASSERT_EQUAL_INT16(1000, ((int16_t *)buffer)[7]);
    TEST_ASSERT_EQUAL_INT16(0, ((int16_t *)buffer)[8]);
}

static void test_available_read_reports_whole_frames_and_keeps_alignment(void)
{
    /* Two and a half stereo frames: only the two whole ones are handed out;
     * the half stays for the read that follows its other half. */
    const int16_t pcm[5] = {11, 12, 21, 22, 31};
    TEST_ASSERT_EQUAL_size_t(
        10U, audio_rb_write(s_audio_ring, (const uint8_t *)pcm, 10U));
    int16_t out[8];
    size_t valid = 99U;
    memset(out, 0x55, sizeof(out));
    TEST_ASSERT_EQUAL(ESP_OK, audio_processor_read_available(
                                  (uint8_t *)out, sizeof(out), &valid));
    TEST_ASSERT_EQUAL_size_t(8U, valid);
    TEST_ASSERT_EQUAL_INT16(22, out[3]);
    TEST_ASSERT_EQUAL_INT16(0, out[4]);          /* padded, as before */
    TEST_ASSERT_EQUAL_size_t(2U, audio_rb_available_to_read(s_audio_ring));

    const int16_t rest = 32;
    (void)audio_rb_write(s_audio_ring, (const uint8_t *)&rest, 2U);
    TEST_ASSERT_EQUAL(ESP_OK, audio_processor_read_available(
                                  (uint8_t *)out, sizeof(out), &valid));
    TEST_ASSERT_EQUAL_size_t(4U, valid);
    TEST_ASSERT_EQUAL_INT16(31, out[0]);
    TEST_ASSERT_EQUAL_INT16(32, out[1]);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, audio_processor_read_available(
                                               (uint8_t *)out, sizeof(out), NULL));
}

static void test_short_playback_gives_one_partial_frame_counted_once(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    /* 200 playback frames are about 36 voice samples: less than one frame. */
    TEST_ASSERT_EQUAL_size_t(200U, play(200U, 1200));
    tick(CVSD_FRAME);
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(200U, s.source_frames);
    TEST_ASSERT_GREATER_THAN_UINT64(30U, s.voice_samples);
    TEST_ASSERT_LESS_THAN_UINT64(40U, s.voice_samples);
    TEST_ASSERT_EQUAL_size_t((size_t)s.voice_samples * 2U, s_last_audio_bytes);
    TEST_ASSERT_EQUAL_UINT64(1U, s.partial_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silent_frames);
    TEST_ASSERT_EQUAL_UINT64(CVSD_FRAME - s_last_audio_bytes, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(1U, s.underrun_frames);
    const int16_t *pcm = (const int16_t *)s_frame;
    TEST_ASSERT_EQUAL_INT16(1200, pcm[s_last_audio_bytes / 2U - 1U]);
    TEST_ASSERT_EQUAL_INT16(0, pcm[s_last_audio_bytes / 2U]);

    /* The next frame finds nothing at all: its 120 bytes are counted, and
     * the first frame's padding is not counted a second time. */
    const uint64_t first = s.silence_bytes;
    tick(CVSD_FRAME);
    s = stats();
    TEST_ASSERT_EQUAL_UINT64(1U, s.silent_frames);
    TEST_ASSERT_EQUAL_UINT64(first + CVSD_FRAME, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(2U, s.underrun_frames);
}

static void test_zero_valued_playback_is_audio_not_starvation(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    for (unsigned i = 0; i < 60U; i++) {
        keep_playing(0);
        tick(CVSD_FRAME);
        TEST_ASSERT_TRUE(frame_is_all(CVSD_FRAME, 0));
    }
    const hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(60U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_alerts);
    TEST_ASSERT_EQUAL_UINT(0U, s_raised);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);
}

static void test_muted_playback_is_audio_not_starvation(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    s_volume_gain = 0;
    for (unsigned i = 0; i < 60U; i++) {
        keep_playing(9000);
        tick(CVSD_FRAME);
        TEST_ASSERT_TRUE(frame_is_all(CVSD_FRAME, 0));
    }
    const hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(60U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT(0U, s_raised);
}

static void starve_until_alert(void)
{
    for (unsigned i = 0; i < 20U; i++) tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);
}

static void test_recovery_needs_133_clean_frames_and_reports_once(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);
    TEST_ASSERT_EQUAL_STRING(BT_HFP_DOWNLINK_UNDERRUN_TEXT,
                             session().last_error_text);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, session().last_error);

    for (unsigned i = 0; i < 132U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(132U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(20U, s.underrun_frames);
    TEST_ASSERT_TRUE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT(0U, s_recovered);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);

    keep_playing(500);
    tick(CVSD_FRAME);
    s = stats();
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);

    char line[192];
    (void)hfp_downlink_format_underrun_stats(&s, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING(
        "UNDERRUN_ALERT=CLEAR,ALERTS=1,UNDERRUN_FRAMES=20,SKIPPED_FRAMES=0,"
        "CONSECUTIVE=0,MAX_CONSECUTIVE=20,ALERT_AT=20,CLEAR_AT=133",
        line);

    for (unsigned i = 0; i < 200U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);
}

static void test_one_starved_frame_restarts_the_recovery_count(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    for (unsigned i = 0; i < 100U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    /* Run the playback ring dry: the frames queued in the downlink ring go
     * out first, then one comes up short. */
    unsigned guard = 0U;
    while (stats().underrun_frames == 20U && guard++ < 40U) tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT64(21U, stats().underrun_frames);
    for (unsigned i = 0; i < 132U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_TRUE(stats().underrun_alert_active);
    keep_playing(500);
    tick(CVSD_FRAME);
    TEST_ASSERT_FALSE(stats().underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
}

static void test_skipped_slots_are_counted_once_and_apart_from_padding(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_note_skipped_frames(3U, s_gen));
    tick(CVSD_FRAME);
    const hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(3U, s.skipped_frames);
    TEST_ASSERT_EQUAL_UINT64(1U, s.silent_frames);
    TEST_ASSERT_EQUAL_UINT64(4U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(CVSD_FRAME, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(1U, s.frames_read);
}

static void test_stale_generation_touches_neither_ring_nor_counters(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    TEST_ASSERT_EQUAL_size_t(400U, play(400U, 700));
    const size_t queued = audio_rb_available_to_read(s_audio_ring);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      hfp_downlink_pump(audio_processor_read_available,
                                        CVSD_FRAME, s_gen + 1U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      hfp_downlink_read_frame(s_frame, CVSD_FRAME, s_gen + 1U,
                                              NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      hfp_downlink_note_skipped_frames(50U, s_gen + 1U));
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE,
                      hfp_downlink_take_alert(s_gen + 1U));
    TEST_ASSERT_EQUAL_size_t(queued, audio_rb_available_to_read(s_audio_ring));
    const hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(3U, s.stale_operations);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL_UINT64(0U, s.source_pulls);
}

static void test_alert_for_an_old_generation_leaves_health_alone(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    bool owned = true;
    bt_hfp_downlink_alert_report(true, s_gen + 1U, &owned);
    TEST_ASSERT_FALSE(owned);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);
}

static void test_session_end_clears_its_own_alert(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);

    /* What the sender does when it finds its session gone. */
    hfp_downlink_stop();
    bt_hfp_downlink_alert_report(false, s_gen, &s_alert_owned);
    TEST_ASSERT_FALSE(s_alert_owned);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      hfp_downlink_read_frame(s_frame, CVSD_FRAME, s_gen, NULL));

    /* A restart begins clear, with its own counters. */
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    hfp_downlink_stats_t s = stats();
    TEST_ASSERT_FALSE(s.underrun_alert_active);
    TEST_ASSERT_EQUAL_UINT64(0U, s.underrun_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.silence_bytes);
    TEST_ASSERT_EQUAL(HFP_DOWNLINK_ALERT_NONE, hfp_downlink_take_alert(s_gen));
    for (unsigned i = 0; i < 19U; i++) tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);
    tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT(2U, s_raised);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);
}

static void unrelated_health_survives(bt_audio_health_t health)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_health(s_gen, PEER, health,
                                                   ESP_FAIL, "something else"));
    starve_until_alert();
    TEST_ASSERT_FALSE(s_alert_owned);
    TEST_ASSERT_EQUAL(health, session().health);
    TEST_ASSERT_EQUAL_STRING("something else", session().last_error_text);

    for (unsigned i = 0; i < 133U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
    TEST_ASSERT_EQUAL(health, session().health);
    TEST_ASSERT_EQUAL_STRING("something else", session().last_error_text);
}

static void test_alert_and_recovery_leave_an_unrelated_degraded_state(void)
{
    unrelated_health_survives(BT_AUDIO_HEALTH_DEGRADED);
}

static void test_alert_and_recovery_leave_an_unrelated_fault(void)
{
    unrelated_health_survives(BT_AUDIO_HEALTH_FAULTED);
}

static void test_recovery_does_not_clear_a_reason_that_replaced_the_alert(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    TEST_ASSERT_TRUE(s_alert_owned);
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_set_health(s_gen, PEER, BT_AUDIO_HEALTH_DEGRADED,
                                           ESP_FAIL, "something else"));
    for (unsigned i = 0; i < 133U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);
    TEST_ASSERT_EQUAL_STRING("something else", session().last_error_text);
}

/* ---- PR #5 audit, F6: another report arriving at the same moment ---- */

static bt_audio_health_t s_other_health;
static uint32_t s_new_gen;
static size_t s_events_after_replacement;

/* Another task reports its own reason, on the current session. */
static void another_report_arrives(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_set_health(s_gen, PEER, s_other_health,
                                           ESP_FAIL, "something else"));
}

static uint64_t health_report_failures(void)
{
    uint64_t failures = 0U;
    esp_err_t last = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_get_health_report_diagnostics(&failures, &last));
    return failures;
}

static void assert_the_other_report_stands(void)
{
    const bt_duplex_snapshot_t now = session();
    TEST_ASSERT_EQUAL(s_other_health, now.health);
    TEST_ASSERT_EQUAL(ESP_FAIL, now.last_error);
    TEST_ASSERT_EQUAL_STRING("something else", now.last_error_text);
    /* The alert's own change was not attempted and refused: it was never
     * the alert's to make. */
    TEST_ASSERT_EQUAL_UINT64(0U, now.counters.illegal_transitions);
    TEST_ASSERT_EQUAL_UINT64(0U, now.counters.stale_generation_events);
    TEST_ASSERT_EQUAL_UINT64(0U, health_report_failures());
}

static void recover(void)
{
    for (unsigned i = 0; i < 133U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_EQUAL_UINT(1U, s_recovered);
}

static void another_report_as_the_alert_clears(bt_audio_health_t other)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    TEST_ASSERT_TRUE(s_alert_owned);
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());

    /* 132 clean frames; the 133rd brings the recovery, and at that moment
     * another reason is reported. */
    s_other_health = other;
    bt_hfp_downlink_alert_set_before_change_hook_for_test(another_report_arrives);
    recover();

    TEST_ASSERT_FALSE(s_alert_owned);
    assert_the_other_report_stands();
    /* One event for the alert, and one more only if the other report
     * changed the severity. No "back to OK" that was not true. */
    TEST_ASSERT_EQUAL_size_t(other == BT_AUDIO_HEALTH_DEGRADED ? 1U : 2U,
                             bt_hfp_event_command_stub_count());
}

static void test_f6_another_degraded_reason_as_the_alert_clears_survives(void)
{
    another_report_as_the_alert_clears(BT_AUDIO_HEALTH_DEGRADED);
}

static void test_f6_a_fault_as_the_alert_clears_survives_without_a_refused_report(void)
{
    another_report_as_the_alert_clears(BT_AUDIO_HEALTH_FAULTED);
}

static void another_report_as_the_alert_is_raised(bt_audio_health_t other)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    for (unsigned i = 0; i < 19U; i++) tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT(0U, s_raised);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);

    /* The 20th starved frame raises the alert; at that moment another
     * reason is reported. */
    s_other_health = other;
    bt_hfp_downlink_alert_set_before_change_hook_for_test(another_report_arrives);
    tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_UINT(1U, s_raised);

    TEST_ASSERT_FALSE(s_alert_owned);          /* the health is not the alert's */
    assert_the_other_report_stands();
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());

    /* And the recovery leaves it alone as well. */
    recover();
    assert_the_other_report_stands();
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());
}

static void test_f6_another_degraded_reason_as_the_alert_is_raised_survives(void)
{
    another_report_as_the_alert_is_raised(BT_AUDIO_HEALTH_DEGRADED);
}

static void test_f6_a_fault_as_the_alert_is_raised_survives(void)
{
    another_report_as_the_alert_is_raised(BT_AUDIO_HEALTH_FAULTED);
}

/* The session ends and the same headset begins a new one, which has a
 * report of its own. */
static void the_session_is_replaced(void)
{
    hfp_downlink_stop();
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_release_idle(s_gen, PEER));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
                                  PEER, BT_DUPLEX_MODE_AUTO, &s_new_gen));
    TEST_ASSERT_NOT_EQUAL(s_gen, s_new_gen);
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_set_health(s_new_gen, PEER,
                                           BT_AUDIO_HEALTH_DEGRADED, ESP_FAIL,
                                           "something else"));
    s_events_after_replacement = bt_hfp_event_command_stub_count();
}

static void test_f6_an_alert_of_a_session_that_was_replaced_changes_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    starve_until_alert();
    TEST_ASSERT_TRUE(s_alert_owned);

    /* The old session's sender clears its alert just as the new session
     * appears. */
    bt_hfp_downlink_alert_set_before_change_hook_for_test(the_session_is_replaced);
    bt_hfp_downlink_alert_report(false, s_gen, &s_alert_owned);
    TEST_ASSERT_FALSE(s_alert_owned);
    bt_duplex_snapshot_t now = session();
    TEST_ASSERT_EQUAL_UINT32(s_new_gen, now.session_generation);
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, now.health);
    TEST_ASSERT_EQUAL_STRING("something else", now.last_error_text);
    TEST_ASSERT_EQUAL_UINT64(0U, health_report_failures());
    /* Whatever the replacement emitted, the old alert added nothing. */
    TEST_ASSERT_EQUAL_size_t(s_events_after_replacement,
                             bt_hfp_event_command_stub_count());

    /* Nor can the old session raise one on the new. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_health(s_new_gen, PEER,
                                                   BT_AUDIO_HEALTH_OK, ESP_OK,
                                                   NULL));
    bool owned = false;
    bt_hfp_downlink_alert_report(true, s_gen, &owned);
    TEST_ASSERT_FALSE(owned);
    now = session();
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, now.health);
    TEST_ASSERT_EQUAL_UINT64(0U, health_report_failures());
}

static void test_f6_alert_and_recovery_emit_one_health_event_each(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    for (unsigned i = 0; i < 19U; i++) tick(CVSD_FRAME);
    TEST_ASSERT_EQUAL_size_t(0U, bt_hfp_event_command_stub_count());
    tick(CVSD_FRAME);                                   /* the 20th */
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, session().last_error);
    TEST_ASSERT_EQUAL_STRING(BT_HFP_DOWNLINK_UNDERRUN_TEXT,
                             session().last_error_text);

    for (unsigned i = 0; i < 132U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
    }
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_DEGRADED, session().health);
    keep_playing(500);
    tick(CVSD_FRAME);                                   /* the 133rd */
    TEST_ASSERT_EQUAL_size_t(2U, bt_hfp_event_command_stub_count());
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, session().health);
    TEST_ASSERT_EQUAL(ESP_OK, session().last_error);
    TEST_ASSERT_EQUAL_STRING("", session().last_error_text);
}

static void test_steady_playback_is_paced_and_bounded(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, hfp_downlink_start(s_gen, PLAYBACK_HZ, CVSD_HZ));
    uint64_t pulls_before = 0U;
    for (unsigned i = 0; i < 400U; i++) {
        keep_playing(500);
        tick(CVSD_FRAME);
        const hfp_downlink_stats_t s = stats();
        TEST_ASSERT_LESS_OR_EQUAL_UINT64(HFP_DOWNLINK_MAX_PULLS_PER_PUMP,
                                         s.source_pulls - pulls_before);
        pulls_before = s.source_pulls;
        TEST_ASSERT_LESS_OR_EQUAL_size_t(4U * CVSD_FRAME, s.ring_used);
    }
    const hfp_downlink_stats_t s = stats();
    TEST_ASSERT_EQUAL_UINT64(400U, s.full_frames);
    TEST_ASSERT_EQUAL_UINT64(0U, s.overflow_samples);
    /* 400 frames of 7.5 ms are 3 s: 132,300 playback frames, give or take
     * what is queued ahead. */
    TEST_ASSERT_UINT64_WITHIN(1024U, 132300U, s.source_frames);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_20_empty_cvsd_frames_are_2400_padding_bytes_and_one_alert);
    RUN_TEST(test_20_empty_msbc_frames_are_4800_padding_bytes_and_one_alert);
    RUN_TEST(test_a2dp_read_contract_is_unchanged);
    RUN_TEST(test_available_read_reports_whole_frames_and_keeps_alignment);
    RUN_TEST(test_short_playback_gives_one_partial_frame_counted_once);
    RUN_TEST(test_zero_valued_playback_is_audio_not_starvation);
    RUN_TEST(test_muted_playback_is_audio_not_starvation);
    RUN_TEST(test_recovery_needs_133_clean_frames_and_reports_once);
    RUN_TEST(test_one_starved_frame_restarts_the_recovery_count);
    RUN_TEST(test_skipped_slots_are_counted_once_and_apart_from_padding);
    RUN_TEST(test_stale_generation_touches_neither_ring_nor_counters);
    RUN_TEST(test_alert_for_an_old_generation_leaves_health_alone);
    RUN_TEST(test_session_end_clears_its_own_alert);
    RUN_TEST(test_alert_and_recovery_leave_an_unrelated_degraded_state);
    RUN_TEST(test_alert_and_recovery_leave_an_unrelated_fault);
    RUN_TEST(test_recovery_does_not_clear_a_reason_that_replaced_the_alert);
    RUN_TEST(test_f6_another_degraded_reason_as_the_alert_clears_survives);
    RUN_TEST(test_f6_a_fault_as_the_alert_clears_survives_without_a_refused_report);
    RUN_TEST(test_f6_another_degraded_reason_as_the_alert_is_raised_survives);
    RUN_TEST(test_f6_a_fault_as_the_alert_is_raised_survives);
    RUN_TEST(test_f6_an_alert_of_a_session_that_was_replaced_changes_nothing);
    RUN_TEST(test_f6_alert_and_recovery_emit_one_health_event_each);
    RUN_TEST(test_steady_playback_is_paced_and_bounded);
    return UNITY_END();
}
