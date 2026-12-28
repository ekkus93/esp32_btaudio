/* A call that fails without any event from the stack still gives playback
 * back: the real command wrappers (fd11) with the real handoff (fd16). */
#include "unity.h"

#include "bt_duplex_policy.h"
#include "bt_duplex_state.h"
#include "bt_hfp_manager.h"
#include "bt_hfp_manager_dependencies.h"

#define PEER "11:22:33:44:55:66"

static unsigned s_starts;
static unsigned s_suspends;

static esp_err_t media_spy(bool start)
{
    if (start) s_starts++; else s_suspends++;
    return ESP_OK;
}

static uint64_t fake_now(void) { return 1000U; }
static bool fake_arm(uint32_t op_id, uint32_t delay_ms)
{
    (void)op_id;
    (void)delay_ms;
    return true;
}
static void fake_disarm(void) {}
static const bt_handoff_clock_t s_clock = { fake_now, fake_arm, fake_disarm };

static bt_duplex_snapshot_t duplex(void)
{
    bt_duplex_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_get_snapshot(&snapshot));
    return snapshot;
}

static void set_call(bt_hfp_audio_state_t state)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_audio_state(
        duplex().session_generation, PEER, state));
}

static void a2dp(bt_a2dp_audio_state_t state)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_handle_a2dp_audio_event(
        duplex().session_generation, PEER, state));
}

/* As seen with BlueZ: the peer stops the music for the call, then the audio
 * link never comes up and nothing is reported. */
static void start_times_out(bool start)
{
    TEST_ASSERT_TRUE(start);
    set_call(BT_HFP_AUDIO_CONNECTING);
    a2dp(BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    TEST_ASSERT_EQUAL_UINT(0U, s_starts);
    set_call(BT_HFP_AUDIO_FAULTED);
}

static void start_rolls_back(bool start)
{
    TEST_ASSERT_TRUE(start);
    set_call(BT_HFP_AUDIO_CONNECTING);
    a2dp(BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    set_call(BT_HFP_AUDIO_DISCONNECTED);
}

static void stop_ends_call(bool start)
{
    TEST_ASSERT_FALSE(start);
    set_call(BT_HFP_AUDIO_DISCONNECTING);
    set_call(BT_HFP_AUDIO_DISCONNECTED);
}

void setUp(void)
{
    s_starts = 0U;
    s_suspends = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_state_init());
    TEST_ASSERT_EQUAL(ESP_OK, mock_bt_hfp_manager_dependencies_init(PEER));
    bt_manager_hfp_test_reset_diagnostics();
    bt_manager_hfp_policy_set_clock_for_test(&s_clock);
    bt_manager_hfp_policy_set_media_request_for_test(media_spy);
    bt_manager_hfp_policy_runtime_reset();

    uint32_t generation = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_session_begin(
        PEER, BT_DUPLEX_MODE_HFP_FULL_DUPLEX, &generation));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_a2dp_profile_state(
        generation, PEER, BT_A2DP_PROFILE_CONNECTED));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_CONNECTING));
    TEST_ASSERT_EQUAL(ESP_OK, bt_duplex_set_hfp_profile_state(
        generation, PEER, BT_HFP_PROFILE_SLC_CONNECTED));
    a2dp(BT_A2DP_AUDIO_STARTED);
}

void tearDown(void)
{
    mock_bt_hfp_manager_set_audio_hook(NULL);
    mock_bt_hfp_manager_dependencies_deinit();
    bt_duplex_state_deinit();
}

static void check_start_gives_playback_back(void (*hook)(bool))
{
    mock_bt_hfp_manager_set_audio_hook(hook);
    mock_bt_hfp_manager_set_audio_start_result(ESP_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, bt_manager_hfp_audio_start());
    TEST_ASSERT_EQUAL_UINT(1U, s_starts);
    a2dp(BT_A2DP_AUDIO_STARTED);
    TEST_ASSERT_EQUAL_UINT(1U, s_starts);
    TEST_ASSERT_EQUAL_UINT(0U, s_suspends);
}

void test_timed_out_call_gives_playback_back(void)
{
    check_start_gives_playback_back(start_times_out);
}

void test_rolled_back_call_gives_playback_back(void)
{
    check_start_gives_playback_back(start_rolls_back);
}

/* The stop reports nothing either: its own state change has to do. */
void test_stop_without_event_gives_playback_back(void)
{
    set_call(BT_HFP_AUDIO_CONNECTING);
    a2dp(BT_A2DP_AUDIO_REMOTE_SUSPENDED);
    set_call(BT_HFP_AUDIO_CONNECTED_MSBC);
    mock_bt_hfp_manager_set_audio_hook(stop_ends_call);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_hfp_audio_stop());
    TEST_ASSERT_EQUAL_UINT(1U, s_starts);
}

/* Music the user stopped is not brought back by a failed call. */
void test_timed_out_call_leaves_a_stopped_stream_alone(void)
{
    (void)bt_manager_hfp_note_user_pause_locked();
    a2dp(BT_A2DP_AUDIO_STOPPED);
    mock_bt_hfp_manager_set_audio_hook(start_rolls_back);
    mock_bt_hfp_manager_set_audio_start_result(ESP_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, bt_manager_hfp_audio_start());
    TEST_ASSERT_EQUAL_UINT(0U, s_starts);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_timed_out_call_gives_playback_back);
    RUN_TEST(test_rolled_back_call_gives_playback_back);
    RUN_TEST(test_stop_without_event_gives_playback_back);
    RUN_TEST(test_timed_out_call_leaves_a_stopped_stream_alone);
    return UNITY_END();
}
