#include "unity.h"

#include <string.h>

#include "bt_duplex_state.h"

#define PEER "AA:BB:CC:DD:EE:FF"

static uint32_t prepare_slc_session(void)
{
    uint32_t generation = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
        PEER, BT_DUPLEX_MODE_AUTO, &generation));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_CONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_audio_state(
        generation, PEER, BT_A2DP_AUDIO_STARTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_SLC_CONNECTED));
    return generation;
}

void test_audio_generation_rotation_preserves_session_state_and_telemetry(void)
{
    uint32_t first = prepare_slc_session();
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_record_incoming(first, PEER, 12U, true));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_health(
        first, PEER, BT_AUDIO_HEALTH_DEGRADED,
        ESP_ERR_TIMEOUT, "preserve this diagnostic"));

    bt_duplex_snapshot_t before;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&before));

    uint32_t second = 0U;
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_duplex_audio_session_begin(PEER, &second));
    TEST_ASSERT_NOT_EQUAL(first, second);

    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_TRUE(snapshot.peer_valid);
    TEST_ASSERT_EQUAL_STRING(before.peer_mac, snapshot.peer_mac);
    TEST_ASSERT_EQUAL_UINT32(second, snapshot.session_generation);
    TEST_ASSERT_EQUAL(before.requested_mode, snapshot.requested_mode);
    TEST_ASSERT_EQUAL(before.effective_mode, snapshot.effective_mode);
    TEST_ASSERT_EQUAL(before.a2dp_profile_state,
                      snapshot.a2dp_profile_state);
    TEST_ASSERT_EQUAL(before.a2dp_audio_state, snapshot.a2dp_audio_state);
    TEST_ASSERT_EQUAL(before.hfp_profile_state,
                      snapshot.hfp_profile_state);
    TEST_ASSERT_EQUAL(BT_HFP_AUDIO_DISCONNECTED,
                      snapshot.hfp_audio_state);
    TEST_ASSERT_EQUAL(BT_HFP_I2S_STOPPED, snapshot.i2s_state);
    TEST_ASSERT_EQUAL(before.health, snapshot.health);
    TEST_ASSERT_EQUAL(before.last_error, snapshot.last_error);
    TEST_ASSERT_EQUAL_STRING(before.last_error_text,
                             snapshot.last_error_text);
    TEST_ASSERT_EQUAL_UINT64(before.counters.incoming_frames,
                             snapshot.counters.incoming_frames);
    TEST_ASSERT_EQUAL_UINT64(before.counters.incoming_bytes,
                             snapshot.counters.incoming_bytes);
}

void test_audio_generation_rotation_rejects_invalid_transient_states(void)
{
    uint32_t generation = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
        PEER, BT_DUPLEX_MODE_AUTO, &generation));
    uint32_t next = 0U;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_duplex_audio_session_begin(PEER, &next));

    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_SLC_CONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_duplex_audio_session_begin(PEER, &next));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_DISCONNECTED));

    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_i2s_state(
        generation, PEER, BT_HFP_I2S_STARTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_i2s_state(
        generation, PEER, BT_HFP_I2S_RUNNING));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_duplex_audio_session_begin(PEER, &next));
}

void test_rejected_health_report_is_retained_without_mutating_health(void)
{
    uint32_t generation = prepare_slc_session();

    bt_duplex_snapshot_t before;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&before));
    TEST_ASSERT_EQUAL(BT_AUDIO_HEALTH_OK, before.health);

    bt_duplex_test_set_health_report_result(ESP_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, bt_duplex_set_health(
        generation, PEER, BT_AUDIO_HEALTH_DEGRADED,
        ESP_FAIL, "injected report failure"));

    bt_duplex_snapshot_t after;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&after));
    TEST_ASSERT_EQUAL(before.health, after.health);
    TEST_ASSERT_EQUAL(before.last_error, after.last_error);
    TEST_ASSERT_EQUAL_STRING(before.last_error_text, after.last_error_text);

    uint64_t failures = 0U;
    esp_err_t last_error = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_health_report_diagnostics(
        &failures, &last_error));
    TEST_ASSERT_EQUAL_UINT64(1U, failures);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, last_error);

    bt_duplex_test_set_health_report_result(ESP_OK);
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_health(
        generation, PEER, BT_AUDIO_HEALTH_DEGRADED,
        ESP_FAIL, "visible health update"));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_health_report_diagnostics(
        &failures, &last_error));
    TEST_ASSERT_EQUAL_UINT64(1U, failures);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, last_error);
}

void test_prelock_health_rejection_is_visible_without_state_mutation(void)
{
    const uint32_t generation = prepare_slc_session();
    bt_duplex_snapshot_t before;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&before));

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_duplex_set_health(
        generation, PEER, (bt_audio_health_t)BT_AUDIO_HEALTH_COUNT,
        ESP_FAIL, "invalid enum"));

    uint64_t failures = 0U;
    esp_err_t last_error = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_health_report_diagnostics(
        &failures, &last_error));
    TEST_ASSERT_EQUAL_UINT64(1U, failures);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, last_error);

    bt_duplex_snapshot_t after;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&after));
    TEST_ASSERT_EQUAL(before.health, after.health);
    TEST_ASSERT_EQUAL(before.last_error, after.last_error);
    TEST_ASSERT_EQUAL_STRING(before.last_error_text, after.last_error_text);
}

/* A profile that is gone carries no stream. The stack can close the profile
 * without an audio stop event (a local disconnect straight after a suspend
 * request does), and the session lives on while HFP stays connected. */
void test_a2dp_profile_disconnect_stops_a2dp_audio(void)
{
    const uint32_t generation = prepare_slc_session();
    bt_duplex_snapshot_t snap;

    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_DISCONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snap));
    TEST_ASSERT_EQUAL(BT_A2DP_AUDIO_STARTED, snap.a2dp_audio_state);

    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snap));
    TEST_ASSERT_EQUAL(BT_A2DP_AUDIO_STOPPED, snap.a2dp_audio_state);
    TEST_ASSERT_EQUAL(BT_HFP_PROFILE_SLC_CONNECTED, snap.hfp_profile_state);
    TEST_ASSERT_EQUAL(generation, snap.session_generation);
}

void test_rejected_a2dp_profile_disconnect_leaves_a2dp_audio(void)
{
    const uint32_t generation = prepare_slc_session();
    bt_duplex_snapshot_t snap;

    /* Wrong session: nothing may change. */
    TEST_ASSERT_NOT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation + 1U, PEER, BT_A2DP_PROFILE_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snap));
    TEST_ASSERT_EQUAL(BT_A2DP_PROFILE_CONNECTED, snap.a2dp_profile_state);
    TEST_ASSERT_EQUAL(BT_A2DP_AUDIO_STARTED, snap.a2dp_audio_state);
}
