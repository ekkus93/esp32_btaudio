#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bt_hfp_audio.h"
#include "bt_hfp_msbc.h"
#include "bt_hfp_plc.h"
#include "hfp_i2s_output.h"

#define PEER "AA:BB:CC:DD:EE:FF"
#define OTHER_PEER "11:22:33:44:55:66"
#define GENERATION 41U
#define SYNC_HANDLE 0x1234U

void mock_hfp_audio_i2s_reset(void);
void mock_hfp_audio_i2s_set_accept(bool accept);
void mock_hfp_audio_i2s_set_expected_generation(uint32_t generation);
unsigned mock_hfp_audio_i2s_calls(void);
unsigned mock_hfp_audio_i2s_pcm16k_calls(void);
uint32_t mock_hfp_audio_i2s_last_generation(void);
size_t mock_hfp_audio_i2s_last_samples(void);
const int16_t *mock_hfp_audio_i2s_last_pcm(void);

static esp_err_t s_register_result;
static unsigned s_register_calls;
static bool s_reenter_registration;
static esp_err_t s_nested_registration_result;
static int64_t s_now_values[16];
static size_t s_now_count;
static size_t s_now_index;

static esp_err_t mock_register_callback(void)
{
    s_register_calls++;
    if (s_reenter_registration) {
        s_reenter_registration = false;
        s_nested_registration_result = bt_hfp_audio_register_callback();
    }
    return s_register_result;
}

static int64_t mock_now_us(void)
{
    if (s_now_index < s_now_count) return s_now_values[s_now_index++];
    return (int64_t)(s_now_index++ * 100U);
}

static void install_ops(void)
{
    const bt_hfp_audio_platform_ops_t ops = {
        .register_callback = mock_register_callback,
        .now_us = mock_now_us,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_test_set_platform_ops(&ops));
}

static bt_duplex_snapshot_t ready_snapshot(void)
{
    bt_duplex_snapshot_t snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.peer_valid = true;
    memcpy(snapshot.peer_mac, PEER, sizeof(PEER));
    snapshot.session_generation = GENERATION;
    snapshot.hfp_profile_state = BT_HFP_PROFILE_SLC_CONNECTED;
    snapshot.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_CVSD;
    snapshot.codec = BT_HFP_CODEC_CVSD;
    snapshot.i2s_state = BT_HFP_I2S_RUNNING;
    return snapshot;
}

static void register_and_activate(void)
{
    bt_duplex_snapshot_t snapshot = ready_snapshot();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &snapshot, PEER, SYNC_HANDLE, 120U));
    mock_hfp_audio_i2s_set_expected_generation(GENERATION);
}

void setUp(void)
{
    bt_hfp_audio_test_reset();
    mock_hfp_audio_i2s_reset();
    s_register_result = ESP_OK;
    s_register_calls = 0U;
    s_reenter_registration = false;
    s_nested_registration_result = ESP_OK;
    memset(s_now_values, 0, sizeof(s_now_values));
    s_now_values[0] = 1000;
    s_now_values[1] = 1100;
    s_now_count = 2U;
    s_now_index = 0U;
    install_ops();
}

void tearDown(void)
{
    bt_hfp_audio_test_reset();
}

void test_callback_registration_success_and_failure_are_visible(void)
{
    bt_hfp_audio_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL_UINT(1, s_register_calls);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_TRUE(snapshot.callback_registered);
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.registration_failures);

    bt_hfp_audio_test_reset();
    s_register_result = ESP_FAIL;
    s_register_calls = 0U;
    install_ops();
    TEST_ASSERT_EQUAL(ESP_FAIL, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL_UINT(1, s_register_calls);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_FALSE(snapshot.callback_registered);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.registration_failures);
    TEST_ASSERT_EQUAL(ESP_FAIL, snapshot.last_error);
}

void test_callback_registration_reentry_is_rejected_until_success_is_published(void)
{
    bt_hfp_audio_snapshot_t snapshot;
    s_reenter_registration = true;

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, s_nested_registration_result);
    TEST_ASSERT_EQUAL_UINT(1U, s_register_calls);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_TRUE(snapshot.callback_registered);
    TEST_ASSERT_EQUAL(ESP_OK, snapshot.last_error);
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.registration_failures);

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL_UINT(1U, s_register_calls);
}

void test_activation_requires_same_peer_slc_cvsd_and_running_i2s(void)
{
    bt_hfp_audio_snapshot_t audio;
    bt_duplex_snapshot_t snapshot = ready_snapshot();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, OTHER_PEER, SYNC_HANDLE, 120U));
    snapshot.hfp_profile_state = BT_HFP_PROFILE_CONNECTING;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, PEER, SYNC_HANDLE, 120U));
    snapshot = ready_snapshot();
    snapshot.i2s_state = BT_HFP_I2S_STOPPED;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, PEER, SYNC_HANDLE, 120U));
    snapshot = ready_snapshot();
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, PEER,
                          BT_HFP_AUDIO_INVALID_SYNC_HANDLE, 120U));
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&audio));
    TEST_ASSERT_FALSE(audio.accepting_incoming);
    TEST_ASSERT_EQUAL_UINT64(4, audio.activation_failures);
}

void test_wrong_peer_event_does_not_disable_active_session(void)
{
    const int16_t pcm[] = {1, 2};
    bt_hfp_audio_snapshot_t audio;
    bt_duplex_snapshot_t snapshot = ready_snapshot();
    register_and_activate();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, OTHER_PEER, SYNC_HANDLE + 1U, 60U));
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&audio));
    TEST_ASSERT_TRUE(audio.accepting_incoming);
    TEST_ASSERT_EQUAL_UINT32(GENERATION, audio.generation);
    TEST_ASSERT_EQUAL_UINT32(SYNC_HANDLE, audio.sync_conn_handle);
    TEST_ASSERT_EQUAL_UINT64(1, audio.accepted_frames);
    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_calls());
}

void test_null_zero_odd_oversize_and_capacity_mismatch_are_rejected(void)
{
    uint8_t data[HFP_I2S_CVSD_MAX_INPUT_SAMPLES * sizeof(int16_t) + 2U] = {0};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();

    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, NULL, 2U, 2U, false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, data, 0U, sizeof(data), false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, data, 3U, sizeof(data), false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, data, sizeof(data),
                                      sizeof(data), false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, data, 4U, 2U, false);

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(5, snapshot.incoming_callbacks);
    TEST_ASSERT_EQUAL_UINT64(5, snapshot.invalid_frames);
    TEST_ASSERT_EQUAL_UINT64(5, snapshot.dropped_frames);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

void test_inactive_and_deactivated_callbacks_are_rejected(void)
{
    const int16_t pcm[] = {1, 2};
    bt_hfp_audio_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);

    bt_duplex_snapshot_t duplex = ready_snapshot();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &duplex, PEER, SYNC_HANDLE, 120U));
    bt_hfp_audio_profile_stopping();
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(2, snapshot.inactive_frames);
    TEST_ASSERT_EQUAL_UINT64(2, snapshot.dropped_frames);
    TEST_ASSERT_FALSE(snapshot.accepting_incoming);
}

void test_wrong_sync_handle_is_rejected(void)
{
    const int16_t pcm[] = {1, 2, 3};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    bt_hfp_audio_test_handle_incoming(
        (uint16_t)(SYNC_HANDLE + 1U), (const uint8_t *)pcm,
        sizeof(pcm), sizeof(pcm), false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.stale_handle_frames);
    TEST_ASSERT_EQUAL_UINT64(sizeof(pcm), snapshot.stale_handle_bytes);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

void test_bad_frame_is_rejected(void)
{
    const int16_t pcm[] = {1, 2, 3};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(sizeof(pcm), snapshot.bad_bytes);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

static void register_and_activate_msbc(void)
{
    bt_duplex_snapshot_t snapshot = ready_snapshot();
    snapshot.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_MSBC;
    snapshot.codec = BT_HFP_CODEC_MSBC;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &snapshot, PEER, SYNC_HANDLE, BT_HFP_MSBC_FRAME_BYTES));
    mock_hfp_audio_i2s_set_expected_generation(GENERATION);
}

/* A received mSBC payload as the stack delivers it: `lead` bytes the stack
 * failed to strip, the 57-byte frame (sync byte, then `tag`), then padding up
 * to `total` bytes. */
static size_t make_msbc_payload(uint8_t *out, size_t lead, uint8_t tag,
                                size_t total)
{
    memset(out, 0, BT_HFP_MSBC_RX_MAX_BYTES);
    out[lead] = BT_HFP_MSBC_SYNC_BYTE;
    out[lead + 1U] = tag;
    return total;
}

void test_msbc_route_activates(void)
{
    bt_hfp_audio_snapshot_t audio;
    register_and_activate_msbc();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&audio));
    TEST_ASSERT_TRUE(audio.accepting_incoming);
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_MSBC, audio.codec);
    TEST_ASSERT_EQUAL_UINT64(0, audio.activation_failures);
}

void test_mismatched_state_and_codec_do_not_activate(void)
{
    bt_hfp_audio_snapshot_t audio;
    bt_duplex_snapshot_t snapshot = ready_snapshot();
    snapshot.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_MSBC; /* codec: CVSD */
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_register_callback());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_hfp_audio_apply_duplex_state(
                          &snapshot, PEER, SYNC_HANDLE, 120U));
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&audio));
    TEST_ASSERT_FALSE(audio.accepting_incoming);
    TEST_ASSERT_EQUAL_UINT64(1, audio.activation_failures);
}

void test_msbc_frame_is_decoded_and_pushed_at_16k(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    /* 58 bytes: the frame plus one padding byte, as measured on hardware. */
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);

    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), false);

    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL_size_t(BT_HFP_MSBC_FRAME_SAMPLES,
                             mock_hfp_audio_i2s_last_samples());
    TEST_ASSERT_EACH_EQUAL_INT16(7, mock_hfp_audio_i2s_last_pcm(),
                                 BT_HFP_MSBC_FRAME_SAMPLES);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.accepted_frames);
    TEST_ASSERT_EQUAL_UINT64(len, snapshot.accepted_bytes);
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.dropped_frames);
}

void test_msbc_frame_is_found_after_an_unstripped_header_byte(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    register_and_activate_msbc();
    size_t len = make_msbc_payload(payload, 1U, 9U, 59U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EACH_EQUAL_INT16(9, mock_hfp_audio_i2s_last_pcm(),
                                 BT_HFP_MSBC_FRAME_SAMPLES);
}

void test_msbc_frame_without_sync_byte_counts_as_bad(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    memset(payload, 0x11, sizeof(payload));
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 58U,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(58, snapshot.bad_bytes);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

void test_msbc_frame_flagged_bad_by_the_stack_is_dropped(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), true);
    /* A lost packet can arrive with any length; it is still a bad frame. */
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 30U,
                                      sizeof(payload), true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(2, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.invalid_frames);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

/* Enough good frames to fill the concealment history with one value. */
static void feed_good_msbc_frames(uint8_t tag, unsigned frames)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    size_t len = make_msbc_payload(payload, 0U, tag, 58U);
    for (unsigned n = 0; n < frames; n++) {
        bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                          sizeof(payload), false);
    }
}

void test_msbc_lost_frame_after_audio_is_concealed(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), true);

    TEST_ASSERT_EQUAL_UINT(5, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL_size_t(BT_HFP_MSBC_FRAME_SAMPLES,
                             mock_hfp_audio_i2s_last_samples());
    /* After the cross-fade the substitute continues the last audio. */
    TEST_ASSERT_EACH_EQUAL_INT16(
        7, &mock_hfp_audio_i2s_last_pcm()[BT_HFP_PLC_OVERLAP],
        BT_HFP_MSBC_FRAME_SAMPLES - BT_HFP_PLC_OVERLAP);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.concealed_frames);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.dropped_frames);
    TEST_ASSERT_EQUAL_UINT64(4, snapshot.accepted_frames);
}

void test_msbc_every_kind_of_gap_is_concealed(void)
{
    uint8_t payload[2U * BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);

    /* A lost packet reported with no data at all. */
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, NULL, 0U, 0U, true);
    /* A payload the decoder rejects (no sync byte). */
    memset(payload, 0x11, sizeof(payload));
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 58U,
                                      sizeof(payload), false);
    /* A payload of the wrong size. */
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 56U,
                                      sizeof(payload), false);

    TEST_ASSERT_EQUAL_UINT(7, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(3, snapshot.concealed_frames);
    TEST_ASSERT_EQUAL_UINT64(2, snapshot.invalid_frames);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(4, snapshot.accepted_frames);
}

void test_msbc_concealment_stops_after_the_limit_and_fades_back_in(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    for (unsigned n = 0; n < BT_HFP_PLC_MAX_CONCEALED_FRAMES + 2U; n++) {
        bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                          sizeof(payload), true);
    }
    TEST_ASSERT_EQUAL_UINT(4U + BT_HFP_PLC_MAX_CONCEALED_FRAMES,
                           mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(BT_HFP_PLC_MAX_CONCEALED_FRAMES,
                             snapshot.concealed_frames);
    TEST_ASSERT_EQUAL_UINT64(BT_HFP_PLC_MAX_CONCEALED_FRAMES + 2U,
                             snapshot.bad_frames);

    feed_good_msbc_frames(7U, 1U);
    const int16_t *pcm = mock_hfp_audio_i2s_last_pcm();
    TEST_ASSERT_EACH_EQUAL_INT16(0, pcm, BT_HFP_PLC_RECONVERGE);
    TEST_ASSERT_EQUAL_INT16(7, pcm[BT_HFP_MSBC_FRAME_SAMPLES - 1U]);
}

void test_msbc_new_call_starts_with_no_concealment_history(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);

    bt_hfp_audio_profile_stopping();
    bt_duplex_snapshot_t msbc = ready_snapshot();
    msbc.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_MSBC;
    msbc.codec = BT_HFP_CODEC_MSBC;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &msbc, PEER, SYNC_HANDLE, BT_HFP_MSBC_FRAME_BYTES));
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), true);

    TEST_ASSERT_EQUAL_UINT(4, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.concealed_frames);
}

void test_msbc_gap_on_another_handle_is_not_concealed(void)
{
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE + 1U, NULL, 0U, 0U, true);
    TEST_ASSERT_EQUAL_UINT(4, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.concealed_frames);
}

void test_msbc_concealed_frame_the_output_rejects_is_not_counted(void)
{
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    feed_good_msbc_frames(7U, 4U);
    mock_hfp_audio_i2s_set_accept(false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, NULL, 0U, 0U, true);
    TEST_ASSERT_EQUAL_UINT(5, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.concealed_frames);
}

void test_cvsd_short_frames_are_not_concealed(void)
{
    const int16_t pcm[] = {1, 2, 3, 4};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    for (unsigned n = 0; n < 4U; n++) {
        bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                          sizeof(pcm), sizeof(pcm), false);
    }
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm), sizeof(pcm), true);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, NULL, 0U, 0U, true);
    TEST_ASSERT_EQUAL_UINT(4, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.concealed_frames);
}

#define CVSD_FRAME BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES

/* One 7.5 ms CVSD frame of a 400 Hz tone at 8 kHz, continuing from `*pos`. */
static void cvsd_tone_frame(int16_t *pcm, unsigned *pos)
{
    /* 400 Hz at 8 kHz repeats every 20 samples. */
    static const int16_t cycle[20] = {
        0, 2472, 4702, 6472, 7608, 8000, 7608, 6472, 4702, 2472,
        0, -2472, -4702, -6472, -7608, -8000, -7608, -6472, -4702, -2472,
    };
    for (unsigned i = 0; i < CVSD_FRAME; i++) pcm[i] = cycle[(*pos)++ % 20U];
}

static void feed_cvsd_tone(unsigned frames, unsigned *pos)
{
    int16_t pcm[CVSD_FRAME];
    for (unsigned n = 0; n < frames; n++) {
        cvsd_tone_frame(pcm, pos);
        bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                          sizeof(pcm), sizeof(pcm), false);
    }
}

void test_cvsd_lost_frame_is_concealed(void)
{
    int16_t expected[CVSD_FRAME];
    bt_hfp_audio_snapshot_t snapshot;
    unsigned pos = 0U;
    register_and_activate();
    feed_cvsd_tone(6U, &pos);
    TEST_ASSERT_EQUAL_UINT(6, mock_hfp_audio_i2s_calls());

    /* The lost frame is replaced by a continuation of the tone. */
    cvsd_tone_frame(expected, &pos);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)expected,
                                      sizeof(expected), sizeof(expected),
                                      true);
    TEST_ASSERT_EQUAL_UINT(7, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL_UINT(CVSD_FRAME, mock_hfp_audio_i2s_last_samples());
    const int16_t *out = mock_hfp_audio_i2s_last_pcm();
    for (unsigned i = 0; i < CVSD_FRAME; i++) {
        TEST_ASSERT_INT16_WITHIN(400, expected[i], out[i]);
    }

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.bad_frames);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.concealed_frames);
    TEST_ASSERT_EQUAL_UINT64(6, snapshot.accepted_frames);
}

void test_cvsd_every_kind_of_gap_is_concealed(void)
{
    int16_t pcm[CVSD_FRAME] = {0};
    bt_hfp_audio_snapshot_t snapshot;
    unsigned pos = 0U;
    register_and_activate();
    feed_cvsd_tone(6U, &pos);

    /* Flagged bad, empty callback, odd byte count. */
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm), sizeof(pcm), true);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, NULL, 0U, 0U, true);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm) - 1U, sizeof(pcm), false);
    TEST_ASSERT_EQUAL_UINT(9, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(3, snapshot.concealed_frames);
}

void test_cvsd_concealment_stops_after_the_limit(void)
{
    int16_t pcm[CVSD_FRAME] = {0};
    bt_hfp_audio_snapshot_t snapshot;
    unsigned pos = 0U;
    register_and_activate();
    feed_cvsd_tone(6U, &pos);
    for (unsigned n = 0; n < BT_HFP_PLC_MAX_CONCEALED_FRAMES + 3U; n++) {
        bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                          sizeof(pcm), sizeof(pcm), true);
    }
    TEST_ASSERT_EQUAL_UINT(6U + BT_HFP_PLC_MAX_CONCEALED_FRAMES,
                           mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(BT_HFP_PLC_MAX_CONCEALED_FRAMES,
                             snapshot.concealed_frames);
    TEST_ASSERT_EQUAL_UINT64(BT_HFP_PLC_MAX_CONCEALED_FRAMES + 3U,
                             snapshot.bad_frames);
}

void test_cvsd_frame_of_another_length_restarts_concealment(void)
{
    int16_t pcm[CVSD_FRAME] = {0};
    bt_hfp_audio_snapshot_t snapshot;
    unsigned pos = 0U;
    register_and_activate();
    feed_cvsd_tone(6U, &pos);

    /* A 30-sample frame passes through untouched and clears the history. */
    cvsd_tone_frame(pcm, &pos);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm) / 2U, sizeof(pcm), false);
    TEST_ASSERT_EQUAL_UINT(CVSD_FRAME / 2U,
                           mock_hfp_audio_i2s_last_samples());
    TEST_ASSERT_EQUAL_INT16_ARRAY(pcm, mock_hfp_audio_i2s_last_pcm(),
                                  CVSD_FRAME / 2U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm), sizeof(pcm), true);
    TEST_ASSERT_EQUAL_UINT(7, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.concealed_frames);
}

void test_msbc_frame_of_wrong_length_is_invalid(void)
{
    uint8_t payload[2U * BT_HFP_MSBC_RX_MAX_BYTES];
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate_msbc();
    (void)make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 56U,
                                      sizeof(payload), false);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, 61U,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(2, snapshot.invalid_frames);
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_calls());
}

void test_cvsd_session_does_not_decode_msbc(void)
{
    /* Same 58-byte payload on a CVSD session is 29 PCM samples, pushed
     * through the 8 kHz path and never through the 16 kHz one. */
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    register_and_activate();
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL_UINT(0, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL_size_t(29U, mock_hfp_audio_i2s_last_samples());
}

void test_codec_change_between_calls_switches_the_route(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES];
    const int16_t pcm[] = {1, 2, 3};
    register_and_activate_msbc();
    size_t len = make_msbc_payload(payload, 0U, 7U, 58U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_pcm16k_calls());

    /* The next call on the same link negotiates CVSD. */
    bt_hfp_audio_profile_stopping();
    bt_duplex_snapshot_t cvsd = ready_snapshot();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &cvsd, PEER, SYNC_HANDLE, 120U));
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, (const uint8_t *)pcm,
                                      sizeof(pcm), sizeof(pcm), false);
    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_pcm16k_calls());
    TEST_ASSERT_EQUAL_UINT(2, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL_size_t(3U, mock_hfp_audio_i2s_last_samples());

    /* And back to mSBC: an odd-length frame is valid again. */
    bt_hfp_audio_profile_stopping();
    bt_duplex_snapshot_t msbc = ready_snapshot();
    msbc.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_MSBC;
    msbc.codec = BT_HFP_CODEC_MSBC;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_apply_duplex_state(
        &msbc, PEER, SYNC_HANDLE, BT_HFP_MSBC_FRAME_BYTES));
    len = make_msbc_payload(payload, 1U, 5U, 59U);
    bt_hfp_audio_test_handle_incoming(SYNC_HANDLE, payload, len,
                                      sizeof(payload), false);
    TEST_ASSERT_EQUAL_UINT(2, mock_hfp_audio_i2s_pcm16k_calls());
}

void test_msbc_find_frame_rules(void)
{
    uint8_t payload[BT_HFP_MSBC_RX_MAX_BYTES + 1U];
    memset(payload, 0, sizeof(payload));
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(NULL, 58U));
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(payload, 58U)); /* no sync */
    payload[0] = BT_HFP_MSBC_SYNC_BYTE;
    TEST_ASSERT_EQUAL_PTR(payload, bt_hfp_msbc_find_frame(payload, 57U));
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(payload, 56U)); /* too short */
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(
        payload, BT_HFP_MSBC_RX_MAX_BYTES + 1U));           /* too long */
    payload[0] = 0U;
    payload[2] = BT_HFP_MSBC_SYNC_BYTE;
    TEST_ASSERT_EQUAL_PTR(&payload[2], bt_hfp_msbc_find_frame(payload, 59U));
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(payload, 58U)); /* frame cut */
    payload[2] = 0U;
    payload[3] = BT_HFP_MSBC_SYNC_BYTE;                     /* too far in */
    TEST_ASSERT_NULL(bt_hfp_msbc_find_frame(payload, 60U));
}

void test_valid_unaligned_cvsd_frame_is_copied_whole(void)
{
    const int16_t expected[] = {1, -2, 32767, -32768};
    uint8_t raw[sizeof(expected) + 1U];
    bt_hfp_audio_snapshot_t snapshot;
    memcpy(raw + 1U, expected, sizeof(expected));
    register_and_activate();

    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, raw + 1U, sizeof(expected), sizeof(expected), false);

    TEST_ASSERT_EQUAL_UINT(1, mock_hfp_audio_i2s_calls());
    TEST_ASSERT_EQUAL_UINT32(GENERATION,
                             mock_hfp_audio_i2s_last_generation());
    TEST_ASSERT_EQUAL_UINT(sizeof(expected) / sizeof(expected[0]),
                           mock_hfp_audio_i2s_last_samples());
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, mock_hfp_audio_i2s_last_pcm(),
                                  sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.accepted_frames);
    TEST_ASSERT_EQUAL_UINT64(sizeof(expected), snapshot.accepted_bytes);
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.dropped_frames);
}

void test_ring_rejection_counts_exact_frame_and_bytes(void)
{
    const int16_t pcm[] = {1, 2, 3, 4};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    mock_hfp_audio_i2s_set_accept(false);
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.ring_rejected_frames);
    TEST_ASSERT_EQUAL_UINT64(sizeof(pcm), snapshot.ring_rejected_bytes);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.dropped_frames);
    TEST_ASSERT_EQUAL_UINT64(sizeof(pcm), snapshot.dropped_bytes);
}

void test_stale_generation_is_rejected_by_generation_bound_i2s(void)
{
    const int16_t pcm[] = {1, 2, 3, 4};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    mock_hfp_audio_i2s_set_expected_generation(GENERATION + 1U);
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);
    TEST_ASSERT_EQUAL_UINT32(GENERATION,
                             mock_hfp_audio_i2s_last_generation());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.ring_rejected_frames);
    TEST_ASSERT_EQUAL_UINT64(0, snapshot.accepted_frames);
}

void test_callback_timing_tracks_last_max_and_budget(void)
{
    const int16_t pcm[] = {1, 2};
    bt_hfp_audio_snapshot_t snapshot;
    register_and_activate();
    s_now_values[0] = 100U;
    s_now_values[1] = 100U + BT_HFP_AUDIO_CALLBACK_BUDGET_US + 1U;
    s_now_count = 2U;
    s_now_index = 0U;
    bt_hfp_audio_test_handle_incoming(
        SYNC_HANDLE, (const uint8_t *)pcm, sizeof(pcm), sizeof(pcm), false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_audio_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL_UINT32(BT_HFP_AUDIO_CALLBACK_BUDGET_US + 1U,
                             snapshot.callback_last_us);
    TEST_ASSERT_EQUAL_UINT32(BT_HFP_AUDIO_CALLBACK_BUDGET_US + 1U,
                             snapshot.callback_max_us);
    TEST_ASSERT_EQUAL_UINT64(1, snapshot.callback_over_budget);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.active_callbacks);
}
