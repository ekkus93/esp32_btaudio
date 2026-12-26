/* PR #5 review, R6: the reconnect logic behind the production A2DP event
 * handler. Events enter through bt_events_a2dp_callback(), as they do from
 * the stack, and reach the real bt_connection_manager.c; only the clock,
 * timer, work queue and stack are fakes. */
#include <string.h>

#include "unity.h"
#include "bt_manager.h"
#include "bt_manager_internal.h"
#include "bt_events_a2dp.h"
#include "bt_events_gap.h"
#include "bt_reconnect_ops.h"
#include "mock_a2dp.h"
#include "mock_avrc.h"
#include "mock_gap.h"
#include "fake_reconnect_sched.h"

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
void bt_connection_manager_reset_state_for_test(void);
uint8_t bt_connection_manager_get_reconnect_attempts_for_test(void);
const char *bt_connection_manager_get_last_connected_addr_for_test(void);

static const uint8_t HEADSET[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
#define HEADSET_MAC "AA:BB:CC:DD:EE:FF"
#define HANDLE 7

static void a2dp_event(esp_a2d_connection_state_t state,
                       esp_a2d_conn_hdl_t handle)
{
    esp_a2d_cb_param_t param = {0};
    param.conn_stat.state = state;
    memcpy(param.conn_stat.remote_bda, HEADSET, 6U);
    param.conn_stat.conn_hdl = handle;
    bt_events_a2dp_callback(ESP_A2D_CONNECTION_STATE_EVT, &param);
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
    bt_connection_manager_reset_state_for_test();
    fake_reconnect_install();
    bt_connection_manager_start();

    bt_manager_test_set_hfp_policy_status(false, NULL, 0U, ESP_OK);
    bt_manager_test_set_hfp_policy_results(ESP_OK, ESP_OK);
    bt_manager_test_set_hfp_profile_created_generation(41U);
}

void tearDown(void)
{
    bt_manager_test_deinit_mutex();
}

/* What Bluedroid reports for an outgoing open that fails (btc_av.c): first
 * CONNECTING, then DISCONNECTED, both with the open's handle. The production
 * handler passes only the second on to the connection manager; without the
 * first it has no binding and drops the second. */
static void open_ends_without_a_connection(esp_a2d_conn_hdl_t handle)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, handle);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, handle);
}

static void wait_and_submit(void)
{
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
}

void test_loss_through_the_production_handler_starts_a_bounded_round(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    TEST_ASSERT_EQUAL_STRING(
        HEADSET_MAC, bt_connection_manager_get_last_connected_addr_for_test());

    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());

    for (int i = 0; i < 5; i++) {
        wait_and_submit();
        TEST_ASSERT_EQUAL_UINT8(
            (uint8_t)(i + 1),
            bt_connection_manager_get_reconnect_attempts_for_test());
        open_ends_without_a_connection((esp_a2d_conn_hdl_t)(HANDLE + 1 + i));
    }
    TEST_ASSERT_EQUAL_size_t(5U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    /* A DISCONNECTED with no binding behind it is dropped by the handler. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, 0);
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(5U, fake_reconnect_open_count());
}

void test_reconnection_through_the_production_handler_resets_the_round(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    wait_and_submit();
    open_ends_without_a_connection(HANDLE + 1);
    wait_and_submit();
    TEST_ASSERT_EQUAL_UINT8(
        2U, bt_connection_manager_get_reconnect_attempts_for_test());

    /* This one connects. The manager sees no CONNECTING: it goes from
     * disconnected straight to connected. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 2);
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 2);
    TEST_ASSERT_EQUAL_UINT8(
        0U, bt_connection_manager_get_reconnect_attempts_for_test());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_open_count());

    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 2);
    wait_and_submit();
    TEST_ASSERT_EQUAL_UINT8(
        1U, bt_connection_manager_get_reconnect_attempts_for_test());
    TEST_ASSERT_EQUAL_size_t(3U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_explicit_disconnect_through_the_command_path_is_final(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    wait_and_submit();
    open_ends_without_a_connection(HANDLE + 1);
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());      /* work queued */

    bt_connection_manager_clear_reconnect_target();     /* DISCONNECT */
    (void)fake_reconnect_settle();
    open_ends_without_a_connection(HANDLE + 2);
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
}

/* The GAP callback's ACL routing is compiled for the host since R5, so the
 * path a second device takes into the manager is the production one. */
void test_another_devices_acl_through_the_gap_callback_ends_the_wait(void)
{
    static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());

    esp_bt_gap_cb_param_t param;
    memset(&param, 0, sizeof(param));
    param.acl_conn_cmpl_stat.stat = ESP_BT_STATUS_SUCCESS;
    memcpy(param.acl_conn_cmpl_stat.bda, OTHER, 6U);
    bt_events_gap_callback(ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, &param);
    (void)fake_reconnect_settle();

    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(HEADSET_MAC));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_loss_through_the_production_handler_starts_a_bounded_round);
    RUN_TEST(test_reconnection_through_the_production_handler_resets_the_round);
    RUN_TEST(test_explicit_disconnect_through_the_command_path_is_final);
    RUN_TEST(test_another_devices_acl_through_the_gap_callback_ends_the_wait);
    return UNITY_END();
}
