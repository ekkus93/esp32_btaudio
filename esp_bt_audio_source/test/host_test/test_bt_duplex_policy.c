#include <inttypes.h>
#include <string.h>

#include "unity.h"

#include "bt_duplex_policy.h"
#include "bt_duplex_policy_manager_stub.h"
#include "bt_duplex_state.h"
#include "bt_hfp_event_command_stub.h"

#define PEER "11:22:33:44:55:66"

static bool s_state_initialized;

/* Spy for the A2DP media requests the playback handoff makes. order records
 * them: 'P' for suspend (pause), 'S' for start. */
static struct {
    unsigned starts;
    unsigned suspends;
    esp_err_t start_result;
    esp_err_t suspend_result;
    char order[32];
    size_t order_len;
} s_media;

static esp_err_t media_spy(bool start)
{
    if (start) s_media.starts++; else s_media.suspends++;
    if (s_media.order_len + 1U < sizeof(s_media.order)) {
        s_media.order[s_media.order_len++] = start ? 'S' : 'P';
        s_media.order[s_media.order_len] = '\0';
    }
    return start ? s_media.start_result : s_media.suspend_result;
}

void setUp(void)
{
    memset(&s_media, 0, sizeof(s_media));
    bt_manager_hfp_policy_set_media_request_for_test(media_spy);
    bt_hfp_event_command_stub_reset();
    bt_duplex_policy_manager_stub_reset(BT_DUPLEX_MODE_AUTO);
    bt_manager_hfp_policy_runtime_reset();
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_state_init());
    s_state_initialized = true;
}

void tearDown(void)
{
    if (s_state_initialized) {
        bt_duplex_state_deinit();
        s_state_initialized = false;
    }
}

static bt_duplex_policy_input_t ready_input(bt_duplex_mode_t mode)
{
    const bt_duplex_policy_input_t input = {
        .requested = mode,
        .current_effective = mode == BT_DUPLEX_MODE_AUTO
            ? BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC : mode,
        .a2dp_connected = true,
        .a2dp_streaming = true,
        .hfp_slc_connected = true,
        .sco_connected = true,
        .a2dp_interrupted_during_sco = false,
        .interruption_reason = BT_DUPLEX_POLICY_REASON_REQUESTED_MODE,
    };
    return input;
}

static uint32_t begin_session(bt_duplex_mode_t configured_mode)
{
    bt_duplex_policy_manager_stub_reset(configured_mode);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        0U, PEER, BT_A2DP_PROFILE_CONNECTED));
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_TRUE(snapshot.peer_valid);
    return snapshot.session_generation;
}

static void start_a2dp(uint32_t generation)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_STARTED));
}

static void connect_hfp(uint32_t generation)
{
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_profile_transition(
        generation, PEER, snapshot.hfp_profile_state,
        BT_HFP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_SLC_CONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_profile_transition(
        generation, PEER, snapshot.hfp_profile_state,
        BT_HFP_PROFILE_SLC_CONNECTED));
}

static void connect_sco(uint32_t generation)
{
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_audio_transition(
        generation, PEER, snapshot.hfp_audio_state,
        BT_HFP_AUDIO_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_CONNECTED_CVSD));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_audio_transition(
        generation, PEER, snapshot.hfp_audio_state,
        BT_HFP_AUDIO_CONNECTED_CVSD));
}

static void prepare_active(bt_duplex_mode_t mode, uint32_t *generation_out)
{
    uint32_t generation = begin_session(mode);
    start_a2dp(generation);
    connect_hfp(generation);
    connect_sco(generation);
    bt_hfp_event_command_stub_reset();
    *generation_out = generation;
}

static bool captured_contains(const char *needle)
{
    for (size_t index = 0U; index < bt_hfp_event_command_stub_count(); ++index) {
        const char *line = bt_hfp_event_command_stub_line(index);
        if (line != NULL && strstr(line, needle) != NULL) return true;
    }
    return false;
}

void test_policy_rejects_invalid_arguments(void)
{
    bt_duplex_policy_result_t result;
    bt_duplex_policy_input_t input = ready_input(BT_DUPLEX_MODE_AUTO);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_duplex_policy_evaluate(NULL, &result));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_duplex_policy_evaluate(&input, NULL));
    input.requested = BT_DUPLEX_MODE_COUNT;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_duplex_policy_evaluate(&input, &result));
}

void test_disabled_preserves_a2dp_owner_without_hfp_request(void)
{
    bt_duplex_policy_input_t input = ready_input(BT_DUPLEX_MODE_DISABLED);
    bt_duplex_policy_result_t result;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_DISABLED, result.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_SATISFIED, result.state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_DOWNLINK_OWNER_A2DP,
                      result.downlink_owner);
    TEST_ASSERT_FALSE(result.request_hfp_downlink);
}

void test_a2dp_mic_waits_for_each_required_resource(void)
{
    bt_duplex_policy_input_t input = ready_input(
        BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC);
    bt_duplex_policy_result_t result;

    input.a2dp_connected = false;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_WAITING_A2DP_CONNECTION,
                      result.reason);

    input.a2dp_connected = true;
    input.a2dp_streaming = false;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_WAITING_A2DP_STREAM,
                      result.reason);

    input.a2dp_streaming = true;
    input.hfp_slc_connected = false;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_WAITING_HFP_SLC,
                      result.reason);

    input.hfp_slc_connected = true;
    input.sco_connected = false;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_WAITING_SCO, result.reason);
}

void test_hfp_full_reserves_hfp_downlink(void)
{
    bt_duplex_policy_input_t input = ready_input(
        BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    bt_duplex_policy_result_t result;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, result.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_COMPATIBILITY_REQUIRED, result.state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_HFP_DOWNLINK_NOT_IMPLEMENTED,
                      result.reason);
    TEST_ASSERT_EQUAL(BT_DUPLEX_DOWNLINK_OWNER_HFP, result.downlink_owner);
    TEST_ASSERT_TRUE(result.request_hfp_downlink);
}

void test_hfp_full_runs_downlink_when_supported_and_a2dp_idle(void)
{
    bt_duplex_policy_input_t input = ready_input(
        BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    input.hfp_downlink_supported = true;
    input.a2dp_streaming = false;
    bt_duplex_policy_result_t result;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, result.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_SATISFIED, result.state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_REQUESTED_MODE, result.reason);
    TEST_ASSERT_EQUAL(BT_DUPLEX_DOWNLINK_OWNER_HFP, result.downlink_owner);
    TEST_ASSERT_TRUE(result.run_hfp_downlink);
    TEST_ASSERT_FALSE(result.request_a2dp_suspend);
}

void test_hfp_full_waits_for_a2dp_suspend_before_downlink(void)
{
    /* Both paths would read the one playback ring, so A2DP goes first. */
    bt_duplex_policy_input_t input = ready_input(
        BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    input.hfp_downlink_supported = true;
    input.a2dp_streaming = true;
    bt_duplex_policy_result_t result;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_policy_evaluate(&input, &result));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_WAITING, result.state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_WAITING_A2DP_SUSPEND,
                      result.reason);
    TEST_ASSERT_FALSE(result.run_hfp_downlink);
    TEST_ASSERT_TRUE(result.request_a2dp_suspend);
    TEST_ASSERT_EQUAL_STRING(
        "WAITING_A2DP_SUSPEND",
        bt_duplex_policy_reason_to_string(result.reason));
}

void test_downlink_never_runs_outside_a_ready_hfp_full_call(void)
{
    for (int mode = BT_DUPLEX_MODE_DISABLED; mode < BT_DUPLEX_MODE_COUNT;
         ++mode) {
        for (unsigned bits = 0U; bits < 32U; ++bits) {
            bt_duplex_policy_input_t input = ready_input(
                (bt_duplex_mode_t)mode);
            input.a2dp_connected = (bits & 1U) != 0U;
            input.a2dp_streaming = (bits & 2U) != 0U;
            input.hfp_slc_connected = (bits & 4U) != 0U;
            input.sco_connected = (bits & 8U) != 0U;
            input.hfp_downlink_supported = (bits & 16U) != 0U;
            bt_duplex_policy_result_t result;
            TEST_ASSERT_EQUAL(ESP_OK,
                              bt_duplex_policy_evaluate(&input, &result));
            if (result.request_a2dp_suspend) {
                /* Only an HFP_FULL call that A2DP alone is blocking. */
                TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, mode);
                TEST_ASSERT_TRUE(input.a2dp_streaming);
                TEST_ASSERT_TRUE(input.sco_connected);
                TEST_ASSERT_TRUE(input.hfp_downlink_supported);
                TEST_ASSERT_FALSE(result.run_hfp_downlink);
            }
            if (result.run_hfp_downlink) {
                TEST_ASSERT_TRUE(result.request_hfp_downlink);
                TEST_ASSERT_TRUE(input.sco_connected);
                TEST_ASSERT_TRUE(input.hfp_downlink_supported);
                TEST_ASSERT_FALSE(input.a2dp_streaming);
                TEST_ASSERT_EQUAL(BT_DUPLEX_DOWNLINK_OWNER_HFP,
                                  result.downlink_owner);
            }
        }
    }
}

void test_all_state_permutations_have_exactly_one_downlink_owner(void)
{
    for (int mode = BT_DUPLEX_MODE_DISABLED; mode < BT_DUPLEX_MODE_COUNT;
         ++mode) {
        for (unsigned bits = 0U; bits < 32U; ++bits) {
            bt_duplex_policy_input_t input = ready_input(
                (bt_duplex_mode_t)mode);
            input.a2dp_connected = (bits & 1U) != 0U;
            input.a2dp_streaming = (bits & 2U) != 0U;
            input.hfp_slc_connected = (bits & 4U) != 0U;
            input.sco_connected = (bits & 8U) != 0U;
            input.a2dp_interrupted_during_sco = (bits & 16U) != 0U;
            input.interruption_reason =
                BT_DUPLEX_POLICY_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO;
            bt_duplex_policy_result_t result;
            TEST_ASSERT_EQUAL(ESP_OK,
                              bt_duplex_policy_evaluate(&input, &result));
            TEST_ASSERT_TRUE(result.downlink_owner ==
                                 BT_DUPLEX_DOWNLINK_OWNER_A2DP ||
                             result.downlink_owner ==
                                 BT_DUPLEX_DOWNLINK_OWNER_HFP);
            TEST_ASSERT_EQUAL(result.downlink_owner ==
                                  BT_DUPLEX_DOWNLINK_OWNER_HFP,
                              result.request_hfp_downlink);
        }
    }
}

void test_strict_a2dp_mic_reports_incompatibility_without_mode_change(void)
{
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC, &generation);
    TEST_ASSERT_NOT_EQUAL(0U, generation);

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_REMOTE_SUSPENDED));

    bt_duplex_policy_snapshot_t policy;
    bt_duplex_snapshot_t duplex;
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_get_policy_snapshot(&policy));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&duplex));
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_INCOMPATIBLE, policy.state);
    TEST_ASSERT_EQUAL(
        BT_DUPLEX_POLICY_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO,
        policy.reason);
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC, duplex.effective_mode);
    TEST_ASSERT_EQUAL_size_t(1U, bt_hfp_event_command_stub_count());

    char expected[192];
    (void)snprintf(expected, sizeof(expected),
                   "EVENT|HFP|POLICY|INCOMPATIBLE|"
                   "REMOTE_SUSPENDED_A2DP_DURING_SCO|A2DP_MIC|A2DP_MIC|"
                   "A2DP|%" PRIu32,
                   generation);
    TEST_ASSERT_EQUAL_STRING(expected, bt_hfp_event_command_stub_line(0U));
}

void test_auto_remote_suspend_switches_effective_mode_once(void)
{
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_AUTO, &generation);

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_REMOTE_SUSPENDED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_REMOTE_SUSPENDED));

    bt_duplex_policy_snapshot_t policy;
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_get_policy_snapshot(&policy));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, policy.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_COMPATIBILITY_REQUIRED, policy.state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_DOWNLINK_OWNER_HFP, policy.downlink_owner);
    TEST_ASSERT_TRUE(policy.request_hfp_downlink);
    TEST_ASSERT_EQUAL_UINT64(1U, policy.a2dp_interruptions_lifetime);
    TEST_ASSERT_EQUAL_UINT64(1U, policy.effective_mode_changes_lifetime);
    TEST_ASSERT_EQUAL_size_t(2U, bt_hfp_event_command_stub_count());

    char expected[192];
    (void)snprintf(expected, sizeof(expected),
                   "EVENT|HFP|MODE|A2DP_MIC|HFP_FULL|"
                   "REMOTE_SUSPENDED_A2DP_DURING_SCO|%" PRIu32,
                   generation);
    TEST_ASSERT_EQUAL_STRING(expected, bt_hfp_event_command_stub_line(0U));
    (void)snprintf(expected, sizeof(expected),
                   "EVENT|HFP|POLICY|COMPATIBILITY_REQUIRED|"
                   "REMOTE_SUSPENDED_A2DP_DURING_SCO|AUTO|HFP_FULL|HFP|%"
                   PRIu32,
                   generation);
    TEST_ASSERT_EQUAL_STRING(expected, bt_hfp_event_command_stub_line(1U));
}

void test_auto_a2dp_resume_restores_preferred_mode(void)
{
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_AUTO, &generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_REMOTE_SUSPENDED));
    bt_hfp_event_command_stub_reset();

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_STARTED));

    bt_duplex_policy_snapshot_t policy;
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_get_policy_snapshot(&policy));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC, policy.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_A2DP_RESUMED, policy.reason);
    TEST_ASSERT_EQUAL_size_t(2U, bt_hfp_event_command_stub_count());
    TEST_ASSERT_TRUE(captured_contains("|HFP_FULL|A2DP_MIC|A2DP_RESUMED|"));
    TEST_ASSERT_TRUE(captured_contains(
        "EVENT|HFP|POLICY|SATISFIED|A2DP_RESUMED|AUTO|A2DP_MIC|A2DP|"));
}

void test_auto_sco_stop_restores_preferred_mode(void)
{
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_AUTO, &generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, BT_A2DP_AUDIO_REMOTE_SUSPENDED));
    bt_hfp_event_command_stub_reset();

    bt_duplex_snapshot_t before;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&before));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_audio_transition(
        generation, PEER, before.hfp_audio_state,
        BT_HFP_AUDIO_DISCONNECTED));

    bt_duplex_policy_snapshot_t policy;
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_get_policy_snapshot(&policy));
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC, policy.effective);
    TEST_ASSERT_EQUAL(BT_DUPLEX_POLICY_REASON_SCO_STOPPED, policy.reason);
    TEST_ASSERT_EQUAL_size_t(3U, bt_hfp_event_command_stub_count());
    TEST_ASSERT_TRUE(captured_contains("EVENT|HFP|AUDIO|DISCONNECTED|NONE|"));
    TEST_ASSERT_TRUE(captured_contains("|HFP_FULL|A2DP_MIC|SCO_STOPPED|"));
    TEST_ASSERT_TRUE(captured_contains(
        "EVENT|HFP|POLICY|WAITING|SCO_STOPPED|AUTO|A2DP_MIC|A2DP|"));
}

void test_stale_generation_policy_event_is_rejected(void)
{
    uint32_t old_generation = begin_session(BT_DUPLEX_MODE_AUTO);
    uint32_t new_generation = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
        PEER, BT_DUPLEX_MODE_AUTO, &new_generation));
    TEST_ASSERT_NOT_EQUAL(old_generation, new_generation);
    bt_hfp_event_command_stub_reset();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_manager_hfp_handle_a2dp_audio_event(
                          old_generation, PEER, BT_A2DP_AUDIO_STARTED));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_manager_hfp_handle_a2dp_profile_event(
                          old_generation, PEER,
                          BT_A2DP_PROFILE_DISCONNECTING));
    TEST_ASSERT_EQUAL_size_t(0U, bt_hfp_event_command_stub_count());
}

#define SECOND_PEER "aa:bb:cc:dd:ee:02"

void test_second_headset_gets_a_session_once_the_first_is_gone(void)
{
    uint32_t first = begin_session(BT_DUPLEX_MODE_HFP_FULL_DUPLEX);

    /* While the first headset is connected the second is turned away. */
    TEST_ASSERT_FALSE(bt_manager_hfp_release_idle_session_for(SECOND_PEER));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_manager_hfp_handle_a2dp_profile_event(
                          0U, SECOND_PEER, BT_A2DP_PROFILE_CONNECTED));

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        first, PEER, BT_A2DP_PROFILE_DISCONNECTED));

    /* The same headset coming back keeps its session. */
    TEST_ASSERT_FALSE(bt_manager_hfp_release_idle_session_for(PEER));

    TEST_ASSERT_TRUE(bt_manager_hfp_release_idle_session_for(SECOND_PEER));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        0U, SECOND_PEER, BT_A2DP_PROFILE_CONNECTED));
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_TRUE(snapshot.peer_valid);
    TEST_ASSERT_EQUAL_STRING(SECOND_PEER, snapshot.peer_mac);
    TEST_ASSERT_NOT_EQUAL(first, snapshot.session_generation);
    TEST_ASSERT_EQUAL(BT_A2DP_PROFILE_CONNECTED, snapshot.a2dp_profile_state);
    TEST_ASSERT_EQUAL(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, snapshot.requested_mode);
}

/* ---- Playback handoff between A2DP and an HFP_FULL call (PR #5 R2) ---- */

static void a2dp_audio(uint32_t generation, bt_a2dp_audio_state_t state)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        generation, PEER, state));
}

static void disconnect_sco(uint32_t generation)
{
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, BT_HFP_AUDIO_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_audio_transition(
        generation, PEER, snapshot.hfp_audio_state,
        BT_HFP_AUDIO_DISCONNECTED));
}

static void media_ack(bt_a2dp_media_cmd_t cmd, bool accepted)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_manager_hfp_handle_a2dp_media_ack(cmd, accepted));
}

static uint64_t handoff_failures(void)
{
    bt_duplex_policy_snapshot_t policy;
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_get_policy_snapshot(&policy));
    return policy.a2dp_handoff_failures_lifetime;
}

static bool reader_running(void)
{
    return bt_manager_hfp_policy_reader_running_for_test();
}

/* A call on a streaming headset: one suspend goes out and the HFP reader
 * waits for A2DP to let go of the ring. */
static uint32_t call_on_streaming_headset(void)
{
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, &generation);
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);
    TEST_ASSERT_FALSE(reader_running());
    return generation;
}

void test_handoff_short_call_restarts_after_the_late_suspend(void)
{
    /* The reviewed failure: SCO closes while A2DP still reports streaming,
     * and the suspend lands afterwards. */
    uint32_t generation = call_on_streaming_headset();

    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);  /* no START while streaming */
    TEST_ASSERT_FALSE(reader_running());

    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
    TEST_ASSERT_FALSE(reader_running());

    media_ack(BT_A2DP_MEDIA_CMD_START, true);
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
    TEST_ASSERT_EQUAL_UINT64(0U, handoff_failures());
}

void test_handoff_suspend_before_sco_close_restarts_once(void)
{
    uint32_t generation = call_on_streaming_headset();

    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, true);
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_TRUE(reader_running());
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);
    /* Duplicate events while the call holds the ring change nothing. */
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, true);
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);
    TEST_ASSERT_TRUE(reader_running());

    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
    TEST_ASSERT_FALSE(reader_running());

    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
}

void test_handoff_mode_change_while_suspend_is_pending(void)
{
    uint32_t generation = call_on_streaming_headset();

    /* The mode stops asking for the ring before the suspend completes. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_requested_mode(
        generation, PEER, BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);

    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
    TEST_ASSERT_FALSE(reader_running());
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
}

void test_handoff_leaves_an_independently_paused_stream_paused(void)
{
    uint32_t generation = begin_session(BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    start_a2dp(generation);
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);  /* user pause */
    connect_hfp(generation);
    connect_sco(generation);
    TEST_ASSERT_TRUE(reader_running());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);

    disconnect_sco(generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);
    TEST_ASSERT_FALSE(reader_running());
}

static void sco_state(uint32_t generation, bt_hfp_audio_state_t state)
{
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        generation, PEER, state));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_note_hfp_audio_transition(
        generation, PEER, snapshot.hfp_audio_state, state));
}

/* Seen with a BlueZ peer: it suspends the stream itself as soon as the call
 * audio is being set up, before this side has asked. That stop belongs to
 * the call as much as our own suspend would, so the stream is owed a start
 * when the call ends. */
void test_handoff_peer_suspend_while_call_connects_is_restored(void)
{
    uint32_t generation = begin_session(BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    start_a2dp(generation);
    connect_hfp(generation);
    sco_state(generation, BT_HFP_AUDIO_CONNECTING);
    TEST_ASSERT_EQUAL_STRING("", s_media.order);

    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL_STRING("", s_media.order);   /* not while it connects */

    sco_state(generation, BT_HFP_AUDIO_CONNECTED_MSBC);
    TEST_ASSERT_TRUE(reader_running());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);

    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("S", s_media.order);
    TEST_ASSERT_FALSE(reader_running());

    media_ack(BT_A2DP_MEDIA_CMD_START, true);
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("S", s_media.order);
    TEST_ASSERT_EQUAL_UINT64(0U, handoff_failures());
}

/* The call audio never comes up: the stream the peer stopped for it is
 * started again. */
void test_handoff_peer_suspend_then_failed_call_setup_is_restored(void)
{
    uint32_t generation = begin_session(BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    start_a2dp(generation);
    connect_hfp(generation);
    sco_state(generation, BT_HFP_AUDIO_CONNECTING);
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL_STRING("", s_media.order);

    sco_state(generation, BT_HFP_AUDIO_DISCONNECTED);
    TEST_ASSERT_EQUAL_STRING("S", s_media.order);
}

/* A peer stop with no call audio on the way is the peer's own pause. */
void test_handoff_peer_suspend_without_a_call_is_left_alone(void)
{
    uint32_t generation = begin_session(BT_DUPLEX_MODE_HFP_FULL_DUPLEX);
    start_a2dp(generation);
    connect_hfp(generation);
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);

    connect_sco(generation);
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);
}

/* Outside HFP_FULL the call does not take the playback path, so a peer stop
 * during call setup is not the call's doing. */
void test_handoff_peer_suspend_while_mic_only_call_connects_is_left_alone(void)
{
    uint32_t generation = begin_session(BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC);
    start_a2dp(generation);
    connect_hfp(generation);
    sco_state(generation, BT_HFP_AUDIO_CONNECTING);
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    sco_state(generation, BT_HFP_AUDIO_CONNECTED_CVSD);
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("", s_media.order);
}

void test_handoff_peer_restart_during_the_call_settles_the_debt(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_TRUE(reader_running());

    /* The peer starts its stream again: a new episode, suspended once more,
     * and never two readers. */
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL_STRING("PP", s_media.order);
    TEST_ASSERT_FALSE(reader_running());

    /* The user pauses instead of our suspend landing first: still ours. */
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("PPS", s_media.order);
}

void test_handoff_binding_loss_discards_the_restart(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);

    /* A2DP goes away and comes back during the call: a different stream. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        generation, PEER, BT_A2DP_PROFILE_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        generation, PEER, BT_A2DP_PROFILE_CONNECTED));
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);
}

void test_handoff_pending_suspend_dies_with_the_binding(void)
{
    uint32_t generation = call_on_streaming_headset();
    disconnect_sco(generation);

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        generation, PEER, BT_A2DP_PROFILE_DISCONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        generation, PEER, BT_A2DP_PROFILE_CONNECTED));
    /* A late answer to the old request is not applied to the new stream. */
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);
    TEST_ASSERT_EQUAL_STRING("P", s_media.order);
    TEST_ASSERT_EQUAL_UINT64(0U, handoff_failures());
}

void test_handoff_new_session_owes_the_old_stream_nothing(void)
{
    uint32_t first = call_on_streaming_headset();
    a2dp_audio(first, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    disconnect_sco(first);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);  /* start on its way */

    uint32_t second = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
        PEER, BT_DUPLEX_MODE_HFP_FULL_DUPLEX, &second));
    TEST_ASSERT_NOT_EQUAL(first, second);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_profile_event(
        second, PEER, BT_A2DP_PROFILE_CONNECTED));

    /* The old start is refused after the new session began: no retry on a
     * stream the new session never suspended. */
    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);
    TEST_ASSERT_EQUAL_UINT64(0U, handoff_failures());
    TEST_ASSERT_FALSE(reader_running());
}

void test_handoff_rejected_start_is_retried_a_bounded_number_of_times(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);

    s_media.start_result = ESP_FAIL;
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_UINT(1U, s_media.starts);
    TEST_ASSERT_EQUAL_UINT64(1U, handoff_failures());

    /* Unchanged input still retries, and then stops for good. */
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    }
    TEST_ASSERT_EQUAL_UINT(3U, s_media.starts);
    TEST_ASSERT_EQUAL_UINT64(3U, handoff_failures());
    TEST_ASSERT_EQUAL_UINT(1U, s_media.suspends);
}

void test_handoff_start_refused_by_the_stack_is_retried_then_dropped(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_UINT(1U, s_media.starts);

    /* An answer to somebody else's command is ignored. */
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);
    media_ack(BT_A2DP_MEDIA_CMD_OTHER, false);
    TEST_ASSERT_EQUAL_UINT(1U, s_media.starts);
    TEST_ASSERT_EQUAL_UINT64(0U, handoff_failures());

    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    TEST_ASSERT_EQUAL_UINT(2U, s_media.starts);
    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    TEST_ASSERT_EQUAL_UINT(3U, s_media.starts);
    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_UINT(3U, s_media.starts);
    TEST_ASSERT_EQUAL_UINT64(3U, handoff_failures());
}

void test_handoff_second_start_attempt_can_succeed(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    disconnect_sco(generation);
    media_ack(BT_A2DP_MEDIA_CMD_START, false);
    TEST_ASSERT_EQUAL_UINT(2U, s_media.starts);
    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    media_ack(BT_A2DP_MEDIA_CMD_START, false);  /* stale: nothing pending */
    TEST_ASSERT_EQUAL_UINT(2U, s_media.starts);
    TEST_ASSERT_EQUAL_UINT64(1U, handoff_failures());
}

void test_handoff_rejected_suspend_is_bounded_and_owes_no_restart(void)
{
    s_media.suspend_result = ESP_FAIL;
    uint32_t generation;
    prepare_active(BT_DUPLEX_MODE_HFP_FULL_DUPLEX, &generation);
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    }
    TEST_ASSERT_EQUAL_UINT(3U, s_media.suspends);
    TEST_ASSERT_EQUAL_UINT64(3U, handoff_failures());
    TEST_ASSERT_FALSE(reader_running());

    /* The user pauses; the call may read, and ending it restarts nothing. */
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_TRUE(reader_running());
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_UINT(0U, s_media.starts);
}

void test_handoff_suspend_refused_by_the_stack_releases_the_request(void)
{
    uint32_t generation = call_on_streaming_headset();

    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);   /* retried once */
    TEST_ASSERT_EQUAL_UINT(2U, s_media.suspends);
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);
    media_ack(BT_A2DP_MEDIA_CMD_SUSPEND, false);
    TEST_ASSERT_EQUAL_UINT(3U, s_media.suspends);
    TEST_ASSERT_EQUAL_UINT64(3U, handoff_failures());

    disconnect_sco(generation);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_policy_refresh());
    TEST_ASSERT_EQUAL_UINT(0U, s_media.starts);
    TEST_ASSERT_FALSE(reader_running());
}

void test_handoff_never_runs_two_readers_across_back_to_back_calls(void)
{
    uint32_t generation = call_on_streaming_headset();
    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);

    /* A second call begins before the restart has taken effect. */
    connect_sco(generation);
    TEST_ASSERT_FALSE(reader_running());
    TEST_ASSERT_EQUAL_STRING("PS", s_media.order);

    a2dp_audio(generation, BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL_STRING("PSP", s_media.order);
    TEST_ASSERT_FALSE(reader_running());

    a2dp_audio(generation, BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_TRUE(reader_running());
    disconnect_sco(generation);
    TEST_ASSERT_EQUAL_STRING("PSPS", s_media.order);
    TEST_ASSERT_FALSE(reader_running());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_policy_rejects_invalid_arguments);
    RUN_TEST(test_disabled_preserves_a2dp_owner_without_hfp_request);
    RUN_TEST(test_a2dp_mic_waits_for_each_required_resource);
    RUN_TEST(test_hfp_full_reserves_hfp_downlink);
    RUN_TEST(test_hfp_full_runs_downlink_when_supported_and_a2dp_idle);
    RUN_TEST(test_hfp_full_waits_for_a2dp_suspend_before_downlink);
    RUN_TEST(test_downlink_never_runs_outside_a_ready_hfp_full_call);
    RUN_TEST(test_all_state_permutations_have_exactly_one_downlink_owner);
    RUN_TEST(test_strict_a2dp_mic_reports_incompatibility_without_mode_change);
    RUN_TEST(test_auto_remote_suspend_switches_effective_mode_once);
    RUN_TEST(test_auto_a2dp_resume_restores_preferred_mode);
    RUN_TEST(test_auto_sco_stop_restores_preferred_mode);
    RUN_TEST(test_stale_generation_policy_event_is_rejected);
    RUN_TEST(test_second_headset_gets_a_session_once_the_first_is_gone);
    RUN_TEST(test_handoff_short_call_restarts_after_the_late_suspend);
    RUN_TEST(test_handoff_suspend_before_sco_close_restarts_once);
    RUN_TEST(test_handoff_mode_change_while_suspend_is_pending);
    RUN_TEST(test_handoff_leaves_an_independently_paused_stream_paused);
    RUN_TEST(test_handoff_peer_suspend_while_call_connects_is_restored);
    RUN_TEST(test_handoff_peer_suspend_then_failed_call_setup_is_restored);
    RUN_TEST(test_handoff_peer_suspend_without_a_call_is_left_alone);
    RUN_TEST(test_handoff_peer_suspend_while_mic_only_call_connects_is_left_alone);
    RUN_TEST(test_handoff_peer_restart_during_the_call_settles_the_debt);
    RUN_TEST(test_handoff_binding_loss_discards_the_restart);
    RUN_TEST(test_handoff_pending_suspend_dies_with_the_binding);
    RUN_TEST(test_handoff_new_session_owes_the_old_stream_nothing);
    RUN_TEST(test_handoff_rejected_start_is_retried_a_bounded_number_of_times);
    RUN_TEST(test_handoff_start_refused_by_the_stack_is_retried_then_dropped);
    RUN_TEST(test_handoff_second_start_attempt_can_succeed);
    RUN_TEST(test_handoff_rejected_suspend_is_bounded_and_owes_no_restart);
    RUN_TEST(test_handoff_suspend_refused_by_the_stack_releases_the_request);
    RUN_TEST(test_handoff_never_runs_two_readers_across_back_to_back_calls);
    return UNITY_END();
}
