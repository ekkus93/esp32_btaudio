/* PR #5 review, R5: what keeps a link out of sniff mode belongs to one ACL.
 *
 * The reason tracking under test is the production bt_link_sniff.c. The spy
 * sits where bt_link_role.c would call Bluedroid's link policy. A2DP and ACL
 * events come in through the production callbacks (bt_events_a2dp_callback,
 * bt_events_gap_callback). The HFP event callback exists only in device
 * builds, so the HFP reason is given to the tracker with the call that
 * callback makes. */
#include <string.h>

#include "unity.h"
#include "bt_manager.h"
#include "bt_manager_internal.h"
#include "bt_events_a2dp.h"
#include "bt_events_gap.h"
#include "bt_link_role.h"
#include "mock_a2dp.h"
#include "mock_avrc.h"
#include "mock_gap.h"

extern void nvs_storage_mock_reset(void);
extern void bt_manager_test_reset_forces(void);
extern void bt_manager_test_reset_btstate_mock(void);
extern void bt_manager_test_set_hfp_policy_status(bool peer_valid,
                                                   const char *peer,
                                                   uint32_t generation,
                                                   esp_err_t result);
extern void bt_manager_test_set_hfp_policy_results(esp_err_t profile_result,
                                                    esp_err_t audio_result);
extern void bt_manager_test_set_hfp_profile_created_generation(
    uint32_t generation);

static const uint8_t HEADSET[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

static unsigned s_blocks;
static unsigned s_allows;
static uint8_t s_last_bda[6];
static char s_order[32];

static void policy_spy(const uint8_t *remote_bda, bool allowed)
{
    if (allowed) s_allows++; else s_blocks++;
    memcpy(s_last_bda, remote_bda, 6U);
    const size_t n = strlen(s_order);
    if (n + 1U < sizeof(s_order)) s_order[n] = allowed ? 'A' : 'B';
}

void setUp(void)
{
    mock_a2dp_reset();
    mock_avrc_reset();
    mock_gap_reset();
    nvs_storage_mock_reset();
    bt_manager_test_reset_forces();
    bt_manager_test_reset_btstate_mock();
    memset(&bt_ctx, 0, sizeof(bt_ctx));
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_test_init_mutex());
    TEST_ASSERT_EQUAL(ESP_OK, bt_events_a2dp_test_reset_binding());
    bt_manager_test_set_hfp_policy_status(false, NULL, 0U, ESP_OK);
    bt_manager_test_set_hfp_policy_results(ESP_OK, ESP_OK);
    bt_manager_test_set_hfp_profile_created_generation(41U);

    bt_link_sniff_reset_for_test();
    bt_link_sniff_set_policy_hook_for_test(policy_spy);
    s_blocks = 0U;
    s_allows = 0U;
    memset(s_last_bda, 0, sizeof(s_last_bda));
    memset(s_order, 0, sizeof(s_order));
}

void tearDown(void)
{
    bt_link_sniff_set_policy_hook_for_test(NULL);
    bt_manager_test_deinit_mutex();
}

/* ---- events, as the stack delivers them ---- */

static void a2dp_connection(esp_a2d_connection_state_t state,
                            esp_a2d_conn_hdl_t handle)
{
    esp_a2d_cb_param_t param = {0};
    param.conn_stat.state = state;
    memcpy(param.conn_stat.remote_bda, HEADSET, 6U);
    param.conn_stat.conn_hdl = handle;
    bt_events_a2dp_callback(ESP_A2D_CONNECTION_STATE_EVT, &param);
}

static void a2dp_audio(esp_a2d_audio_state_t state, esp_a2d_conn_hdl_t handle)
{
    esp_a2d_cb_param_t param = {0};
    param.audio_stat.state = state;
    memcpy(param.audio_stat.remote_bda, HEADSET, 6U);
    param.audio_stat.conn_hdl = handle;
    bt_events_a2dp_callback(ESP_A2D_AUDIO_STATE_EVT, &param);
}

static void acl_up(const uint8_t bda[6], esp_bt_status_t status)
{
    esp_bt_gap_cb_param_t param;
    memset(&param, 0, sizeof(param));
    param.acl_conn_cmpl_stat.stat = status;
    memcpy(param.acl_conn_cmpl_stat.bda, bda, 6U);
    bt_events_gap_callback(ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, &param);
}

static void acl_down(const uint8_t bda[6])
{
    esp_bt_gap_cb_param_t param;
    memset(&param, 0, sizeof(param));
    memcpy(param.acl_disconn_cmpl_stat.bda, bda, 6U);
    bt_events_gap_callback(ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT, &param);
}

/* The calls bt_hfp_ag_events.c makes for call audio up and down. */
static void hfp_audio(const uint8_t bda[6], bool up)
{
    bt_link_set_sniff_allowed(bda, BT_LINK_ACTIVE_FOR_HFP_AUDIO, !up,
                              "HFP audio");
}

static void a2dp_reason(const uint8_t bda[6], bool streaming)
{
    bt_link_set_sniff_allowed(bda, BT_LINK_ACTIVE_FOR_A2DP_AUDIO, !streaming,
                              "A2DP audio");
}

/* The calls bt_hfp_ag_events.c makes for the service level up and down. */
static void hfp_profile(const uint8_t bda[6], bool open)
{
    bt_link_note_profile(bda, BT_LINK_PROFILE_HFP, open,
                         open ? "HFP open" : "HFP closed, no profile left");
    if (!open) {
        bt_link_set_sniff_allowed(bda, BT_LINK_ACTIVE_FOR_HFP_AUDIO, true,
                                  "HFP closed");
    }
}

#define ASSERT_CALLS(blocks, allows) do { \
        TEST_ASSERT_EQUAL_UINT_MESSAGE((blocks), s_blocks, "sniff-disable calls"); \
        TEST_ASSERT_EQUAL_UINT_MESSAGE((allows), s_allows, "sniff-enable calls"); \
    } while (0)

/* ---- the reviewed case ---- */

void test_same_headset_gets_a_policy_call_on_each_acl(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(1U, 0U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(HEADSET, s_last_bda, 6U);

    /* The link is lost while streaming. No SUSPEND, no STOPPED, and here not
     * even an A2DP disconnect before the ACL goes. */
    acl_down(HEADSET);
    ASSERT_CALLS(1U, 0U);            /* a dead link gets no policy call */

    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 8);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 8);
    ASSERT_CALLS(2U, 0U);            /* before the fix: still 1 */
}

void test_loss_reported_by_a2dp_first_then_the_acl(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);

    /* The last profile closed: the link is woken for its last seconds, and
     * that is a call of its own although the stream already held it awake. */
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(2U, 0U);
    acl_down(HEADSET);
    ASSERT_CALLS(2U, 0U);

    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 8);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 8);
    ASSERT_CALLS(3U, 0U);
    TEST_ASSERT_EQUAL_STRING("BBB", s_order);
}

void test_acl_up_alone_also_voids_what_an_unreported_loss_left(void)
{
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(1U, 0U);
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);   /* the loss was never reported */
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(2U, 0U);
}

/* ---- one ACL ---- */

void test_duplicate_started_on_one_acl_is_one_call(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(1U, 0U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 7);
    ASSERT_CALLS(1U, 1U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(2U, 1U);
}

void test_both_profiles_a2dp_stops_first(void)
{
    a2dp_reason(HEADSET, true);
    hfp_audio(HEADSET, true);
    ASSERT_CALLS(1U, 0U);
    /* The call still needs the link awake, and the stack has just switched
     * sniff back on for the stopped stream: the block is said again. */
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(2U, 0U);
    hfp_audio(HEADSET, false);
    ASSERT_CALLS(2U, 1U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(HEADSET, s_last_bda, 6U);
    TEST_ASSERT_EQUAL_STRING("BBA", s_order);
}

void test_both_profiles_hfp_stops_first(void)
{
    hfp_audio(HEADSET, true);
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(1U, 0U);
    hfp_audio(HEADSET, false);
    ASSERT_CALLS(2U, 0U);            /* the stream still needs it: said again */
    hfp_audio(HEADSET, false);       /* a reason not held: nothing */
    ASSERT_CALLS(2U, 0U);
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(2U, 1U);
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(2U, 1U);
}

void test_a2dp_profile_closing_under_a_call_keeps_the_link_awake(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    hfp_profile(HEADSET, true);
    hfp_audio(HEADSET, true);
    ASSERT_CALLS(1U, 0U);

    /* A2DP goes without a stop event; the ACL and the call stay. */
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(2U, 0U);
    hfp_audio(HEADSET, false);
    ASSERT_CALLS(2U, 1U);
}

void test_hfp_closing_under_a_stream_keeps_the_link_awake(void)
{
    a2dp_reason(HEADSET, true);
    hfp_audio(HEADSET, true);
    /* bt_hfp_ag_events.c on a service-level disconnect, no audio event. */
    bt_link_set_sniff_allowed(HEADSET, BT_LINK_ACTIVE_FOR_HFP_AUDIO, true,
                              "HFP closed");
    ASSERT_CALLS(2U, 0U);
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(2U, 1U);
}

/* ---- other links, late events ---- */

void test_another_devices_acl_events_leave_the_streaming_link_alone(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(1U, 0U);

    acl_up(OTHER, ESP_BT_STATUS_SUCCESS);
    acl_down(OTHER);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(1U, 0U);            /* still remembered as blocked */
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 7);
    ASSERT_CALLS(1U, 1U);            /* and still given back, once */
}

void test_another_devices_stop_leaves_the_streaming_link_alone(void)
{
    a2dp_reason(HEADSET, true);
    hfp_audio(OTHER, false);
    a2dp_reason(OTHER, false);
    ASSERT_CALLS(1U, 0U);
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(1U, 0U);
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(1U, 1U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(HEADSET, s_last_bda, 6U);
}

void test_failed_acl_attempt_to_the_same_address_changes_nothing(void)
{
    a2dp_reason(HEADSET, true);
    acl_up(HEADSET, ESP_BT_STATUS_FAIL);
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(1U, 0U);
}

void test_stop_arriving_after_the_link_is_gone_makes_no_call(void)
{
    a2dp_reason(HEADSET, true);
    hfp_audio(HEADSET, true);
    acl_down(HEADSET);
    hfp_audio(HEADSET, false);
    a2dp_reason(HEADSET, false);
    ASSERT_CALLS(1U, 0U);
}

void test_late_stop_of_the_old_link_cannot_unblock_the_new_one(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    acl_down(HEADSET);
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 8);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 8);
    ASSERT_CALLS(3U, 0U);

    /* The old connection's stop, late: the production handler turns it away
     * by its handle before it can reach the policy. */
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 7);
    ASSERT_CALLS(3U, 0U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 8);
    ASSERT_CALLS(3U, 0U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 8);
    ASSERT_CALLS(3U, 1U);
    TEST_ASSERT_EQUAL_STRING("BBBA", s_order);
}

/* ---- a link with no profile left stays awake until it ends ----
 *
 * On a WROOM-32 as ACL central: Bluedroid sniffs the link when A2DP closes
 * and disconnects it 4 s later; that disconnect took 31 s and left a BlueZ
 * peer refusing connections. Woken first, it took 0.1 s. */

void test_idle_link_is_woken_when_its_only_profile_closes(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    ASSERT_CALLS(0U, 0U);            /* connected and idle: sniff is fine */
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(1U, 0U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(HEADSET, s_last_bda, 6U);
    acl_down(HEADSET);
    ASSERT_CALLS(1U, 0U);
}

void test_stopped_stream_then_close_wakes_the_link_again(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 7);
    ASSERT_CALLS(1U, 1U);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(2U, 1U);
    TEST_ASSERT_EQUAL_STRING("BAB", s_order);
}

void test_profile_reopening_on_the_same_link_gives_sniff_back(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(1U, 0U);
    /* The peer keeps the ACL and A2DP comes back on it. */
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 8);
    ASSERT_CALLS(1U, 1U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 8);
    ASSERT_CALLS(2U, 1U);
}

void test_a2dp_closing_with_hfp_open_leaves_sniff_alone(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    hfp_profile(HEADSET, true);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(0U, 0U);
    /* HFP goes last: now nothing is left. */
    hfp_profile(HEADSET, false);
    ASSERT_CALLS(1U, 0U);
}

void test_hfp_closing_with_a2dp_open_leaves_sniff_alone(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    hfp_profile(HEADSET, true);
    hfp_profile(HEADSET, false);
    ASSERT_CALLS(0U, 0U);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(1U, 0U);
}

void test_failed_open_wakes_nothing(void)
{
    /* A2DP reports DISCONNECTED for an open that never succeeded. */
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(0U, 0U);
    /* The same with HFP open on that link: HFP still needs it. */
    hfp_profile(HEADSET, true);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 7);
    ASSERT_CALLS(0U, 0U);
}

void test_another_devices_profiles_leave_the_tracked_link_alone(void)
{
    acl_up(HEADSET, ESP_BT_STATUS_SUCCESS);
    a2dp_connection(ESP_A2D_CONNECTION_STATE_CONNECTED, 7);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STARTED, 7);
    ASSERT_CALLS(1U, 0U);
    /* A second device opens and closes HFP while the headset streams. */
    hfp_profile(OTHER, true);
    hfp_profile(OTHER, false);
    ASSERT_CALLS(1U, 0U);
    a2dp_audio(ESP_A2D_AUDIO_STATE_STOPPED, 7);
    ASSERT_CALLS(1U, 1U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(HEADSET, s_last_bda, 6U);
}

void test_link_whose_open_was_not_noted_is_still_woken_after_streaming(void)
{
    /* A second headset takes over: its A2DP opens while the first link is
     * still the tracked one, so the open is not noted. */
    a2dp_reason(OTHER, true);
    bt_link_note_profile(HEADSET, BT_LINK_PROFILE_A2DP, true, "A2DP open");
    acl_down(OTHER);
    a2dp_reason(HEADSET, true);
    ASSERT_CALLS(2U, 0U);
    bt_link_note_profile(HEADSET, BT_LINK_PROFILE_A2DP, false,
                         "A2DP closed, no profile left");
    ASSERT_CALLS(3U, 0U);
    a2dp_reason(HEADSET, false);     /* the handler's next call: no effect */
    ASSERT_CALLS(3U, 0U);
}

void test_null_arguments_are_ignored(void)
{
    bt_link_note_profile(NULL, BT_LINK_PROFILE_A2DP, false, NULL);
    bt_link_set_sniff_allowed(NULL, BT_LINK_ACTIVE_FOR_A2DP_AUDIO, false, NULL);
    bt_link_note_acl_changed(NULL);
    bt_events_gap_callback(ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT, NULL);
    ASSERT_CALLS(0U, 0U);
    a2dp_reason(HEADSET, true);      /* a NULL tag is fine */
    bt_link_set_sniff_allowed(HEADSET, BT_LINK_ACTIVE_FOR_A2DP_AUDIO, true, NULL);
    ASSERT_CALLS(1U, 1U);
}

/* The wake-up at profile close can cross a sniff request already on its way:
 * the link then reports sniff and has to be woken again. */
void test_link_that_must_stay_awake_is_woken_again(void)
{
    bt_link_note_profile(HEADSET, BT_LINK_PROFILE_A2DP, true, "open");
    bt_link_note_mode(HEADSET, true);           /* idle: sniff is fine */
    TEST_ASSERT_EQUAL_STRING("", s_order);
    bt_link_note_profile(HEADSET, BT_LINK_PROFILE_A2DP, false, "close");
    TEST_ASSERT_EQUAL_STRING("B", s_order);
    bt_link_note_mode(OTHER, true);
    bt_link_note_mode(HEADSET, false);          /* awake: nothing to do */
    bt_link_note_mode(NULL, true);
    TEST_ASSERT_EQUAL_STRING("B", s_order);
    /* Through the GAP callback, as on the device. */
    esp_bt_gap_cb_param_t param;
    memset(&param, 0, sizeof(param));
    memcpy(param.mode_chg.bda, HEADSET, 6U);
    param.mode_chg.mode = ESP_BT_PM_MD_SNIFF;
    bt_events_gap_callback(ESP_BT_GAP_MODE_CHG_EVT, &param);
    TEST_ASSERT_EQUAL_STRING("BB", s_order);
    /* The link is gone: a late report changes nothing. */
    bt_link_note_acl_changed(HEADSET);
    bt_link_note_mode(HEADSET, true);
    TEST_ASSERT_EQUAL_STRING("BB", s_order);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_same_headset_gets_a_policy_call_on_each_acl);
    RUN_TEST(test_loss_reported_by_a2dp_first_then_the_acl);
    RUN_TEST(test_acl_up_alone_also_voids_what_an_unreported_loss_left);
    RUN_TEST(test_duplicate_started_on_one_acl_is_one_call);
    RUN_TEST(test_both_profiles_a2dp_stops_first);
    RUN_TEST(test_both_profiles_hfp_stops_first);
    RUN_TEST(test_a2dp_profile_closing_under_a_call_keeps_the_link_awake);
    RUN_TEST(test_hfp_closing_under_a_stream_keeps_the_link_awake);
    RUN_TEST(test_another_devices_acl_events_leave_the_streaming_link_alone);
    RUN_TEST(test_another_devices_stop_leaves_the_streaming_link_alone);
    RUN_TEST(test_failed_acl_attempt_to_the_same_address_changes_nothing);
    RUN_TEST(test_stop_arriving_after_the_link_is_gone_makes_no_call);
    RUN_TEST(test_late_stop_of_the_old_link_cannot_unblock_the_new_one);
    RUN_TEST(test_idle_link_is_woken_when_its_only_profile_closes);
    RUN_TEST(test_stopped_stream_then_close_wakes_the_link_again);
    RUN_TEST(test_profile_reopening_on_the_same_link_gives_sniff_back);
    RUN_TEST(test_a2dp_closing_with_hfp_open_leaves_sniff_alone);
    RUN_TEST(test_hfp_closing_with_a2dp_open_leaves_sniff_alone);
    RUN_TEST(test_failed_open_wakes_nothing);
    RUN_TEST(test_another_devices_profiles_leave_the_tracked_link_alone);
    RUN_TEST(test_link_whose_open_was_not_noted_is_still_woken_after_streaming);
    RUN_TEST(test_null_arguments_are_ignored);
    RUN_TEST(test_link_that_must_stay_awake_is_woken_again);
    return UNITY_END();
}
