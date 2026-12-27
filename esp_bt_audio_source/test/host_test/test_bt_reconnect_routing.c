/* PR #5 review, R6: the reconnect logic behind the production A2DP event
 * handler. Events enter through bt_events_a2dp_callback(), as they do from
 * the stack, and reach the real bt_connection_manager.c; only the clock,
 * timer, work queue and stack are fakes. */
#include <string.h>
#include <strings.h>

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
extern void nvs_storage_mock_set_last_mac(const char *mac, esp_err_t get_result);
extern esp_err_t nvs_storage_get_last_connected_mac(char *buf, size_t buf_len);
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

static int s_connected_callbacks;

static void count_connected(const char *mac, const char *name)
{
    (void)mac;
    (void)name;
    s_connected_callbacks++;
}

static void a2dp_event_from(const uint8_t bda[6],
                            esp_a2d_connection_state_t state,
                            esp_a2d_conn_hdl_t handle)
{
    esp_a2d_cb_param_t param = {0};
    param.conn_stat.state = state;
    memcpy(param.conn_stat.remote_bda, bda, 6U);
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

    nvs_storage_mock_set_last_mac(NULL, ESP_ERR_NOT_FOUND);
    bt_manager_test_reset_autostart_attempts();
    bt_manager_set_autostart_enabled(true);
    s_connected_callbacks = 0;
    bt_ctx.connected_callback = count_connected;
}

void tearDown(void)
{
    bt_manager_test_deinit_mutex();
}

/* What Bluedroid reports for an outgoing open that fails (btc_av.c): first
 * CONNECTING, then DISCONNECTED, both with the open's handle. Without the
 * first the production handler has no binding and drops the second. Both
 * reach the connection manager (the first since the audit's F3). */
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

    /* This one connects. Its CONNECTING reaches the manager too (audit
     * F3), which knows it for its own open's and holds nothing back. */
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

/* ---------------- Audit F3: CONNECTING reaches the manager ---------------- */

void test_f3_incoming_connecting_holds_the_retry_that_is_waiting(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());

    /* The headset is on its way back by itself. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 1);
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    fake_reconnect_advance_ms(60000U);
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());   /* no overlap */

    /* It did not make it: the retry that was held is made, once. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    wait_and_submit();
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(
        1U, bt_connection_manager_get_reconnect_attempts_for_test());
}

void test_f3_incoming_connecting_before_the_boot_work_runs_holds_the_first_page(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_queued());

    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());           /* the boot work */
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());

    /* It connects: the round is over before it paged at all. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(
        0U, bt_connection_manager_get_reconnect_attempts_for_test());
    TEST_ASSERT_TRUE(bt_ctx.connected);
}

void test_f3_incoming_failure_before_the_boot_work_gives_the_full_first_page(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);

    /* The boot round's first open had no wait before it and has none now. */
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_EQUAL_UINT8(
        1U, bt_connection_manager_get_reconnect_attempts_for_test());
    /* Still the first page of the boot round: the full timeout. */
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
}

void test_f3_connecting_with_a_stale_handle_does_not_reach_the_manager(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    TEST_ASSERT_TRUE(bt_connection_manager_reports_connected_for_test());

    /* Not the bound link's: an old handle of the same peer, and another
     * peer altogether. */
    static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 9);
    a2dp_event_from(OTHER, ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 3);
    TEST_ASSERT_TRUE(bt_connection_manager_reports_connected_for_test());

    /* The connection's loss is still the loss of a connection. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
}

/* ---------------- Audit F2: late results of a cancelled open ---------------- */

static void assert_nothing_was_published(void)
{
    char stored[18] = "untouched";
    TEST_ASSERT_FALSE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(0, s_connected_callbacks);
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_autostart_attempts());
    TEST_ASSERT_NOT_EQUAL(
        ESP_OK, nvs_storage_get_last_connected_mac(stored, sizeof(stored)));
    TEST_ASSERT_FALSE(bt_connection_manager_reports_connected_for_test());
}

/* A reconnect open is with the stack (and has reported CONNECTING). */
static void reconnect_open_in_flight(void)
{
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    wait_and_submit();
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 1);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    /* What the earlier, real connection published is not the subject. */
    nvs_storage_mock_set_last_mac(NULL, ESP_ERR_NOT_FOUND);
    bt_manager_test_reset_autostart_attempts();
    s_connected_callbacks = 0;
}

static void assert_no_page_and_no_timer(size_t opens)
{
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_settle();
    fake_reconnect_advance_ms(60000U);
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_settle();
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(opens, fake_reconnect_open_count());
}

void test_f2_connected_after_disconnect_is_not_published_and_starts_no_round(void)
{
    reconnect_open_in_flight();
    bt_connection_manager_clear_reconnect_target();       /* DISCONNECT */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());

    /* The open got through before the close took effect. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());   /* not twice */
    TEST_ASSERT_EQUAL_STRING(
        "", bt_connection_manager_get_last_connected_addr_for_test());

    /* Then the close ends it. Reported twice, for good measure. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    assert_no_page_and_no_timer(1U);
}

void test_f2_disconnected_then_connected_after_disconnect_changes_nothing(void)
{
    /* The other order: the end first, then a CONNECTED that was already on
     * its way (no binding is left for it). */
    reconnect_open_in_flight();
    bt_connection_manager_clear_reconnect_target();
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    assert_no_page_and_no_timer(1U);
}

void test_f2_connected_after_stop_is_not_published_and_starts_no_round(void)
{
    reconnect_open_in_flight();
    bt_connection_manager_stop();                         /* Bluetooth down */

    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    assert_no_page_and_no_timer(1U);

    /* Up again (the binding is reset with the stack): a connection is a
     * connection once more. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_events_a2dp_test_reset_binding());
    TEST_ASSERT_EQUAL(ESP_OK, bt_connection_manager_start());
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 2);
    TEST_ASSERT_TRUE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(1, s_connected_callbacks);
    TEST_ASSERT_EQUAL_STRING(
        HEADSET_MAC, bt_connection_manager_get_last_connected_addr_for_test());
}

void test_f2_explicit_connect_cancelled_by_disconnect_then_connected_late(void)
{
    bt_ctx.initialized = true;
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(HEADSET_MAC));
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE);

    bt_connection_manager_clear_reconnect_target();       /* DISCONNECT ... */
    TEST_ASSERT_EQUAL(ESP_OK, bt_disconnect());           /* ... as the command does */
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_disconnect_calls());

    /* The same peer cannot be connected to until that open has ended. */
    TEST_ASSERT_EQUAL(ESP_FAIL, bt_connect(HEADSET_MAC));
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());

    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    assert_nothing_was_published();
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_disconnect_calls());
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    assert_nothing_was_published();
    assert_no_page_and_no_timer(0U);

    /* A fresh CONNECT to the same peer is an ordinary one. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(HEADSET_MAC));
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 1);
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 1);
    TEST_ASSERT_TRUE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(1, s_connected_callbacks);
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_autostart_attempts());
    char stored[18] = "";
    TEST_ASSERT_EQUAL(ESP_OK,
                      nvs_storage_get_last_connected_mac(stored, sizeof(stored)));
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, stored);
}

void test_f2_another_peer_connecting_in_after_the_cancelled_open_is_accepted(void)
{
    static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    reconnect_open_in_flight();
    bt_connection_manager_clear_reconnect_target();
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 1);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_nothing_was_published();

    a2dp_event_from(OTHER, ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 2);
    TEST_ASSERT_TRUE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(1, s_connected_callbacks);
    TEST_ASSERT_EQUAL_STRING(
        "11:22:33:44:55:66",
        bt_connection_manager_get_last_connected_addr_for_test());
}

/* ---- An explicit CONNECT while another device is being got back ---- */

static const uint8_t WANTED[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
#define WANTED_MAC "11:22:33:44:55:66"

void test_connect_to_another_device_ends_the_round_that_is_waiting(void)
{
    bt_ctx.initialized = true;
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());

    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    assert_no_page_and_no_timer(0U);

    /* It fails: the old device is not paged again either. */
    a2dp_event_from(WANTED, ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 1);
    a2dp_event_from(WANTED, ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_no_page_and_no_timer(0U);
}

void test_connect_to_another_device_follows_the_open_in_flight(void)
{
    bt_ctx.initialized = true;
    reconnect_open_in_flight();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    /* Not given to the stack while the other open runs. */
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());  /* the retry */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(WANTED_MAC));

    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(WANTED_MAC));
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
    a2dp_event_from(WANTED, ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE + 2);
    a2dp_event_from(WANTED, ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 2);
    TEST_ASSERT_TRUE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(0, strcasecmp(WANTED_MAC, bt_ctx.connected_mac));
    assert_no_page_and_no_timer(2U);
}

void test_connect_after_disconnect_follows_the_open_that_is_still_paging(void)
{
    bt_ctx.initialized = true;
    reconnect_open_in_flight();
    bt_connection_manager_clear_reconnect_target();       /* DISCONNECT */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());  /* the retry */

    /* The old open gets through late: closed, not published. */
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE + 1);
    assert_nothing_was_published();
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(WANTED_MAC));
}

void test_disconnect_cancels_a_connect_that_has_yet_to_follow(void)
{
    bt_ctx.initialized = true;
    reconnect_open_in_flight();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    bt_connection_manager_clear_reconnect_target();       /* DISCONNECT */
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE + 1);
    assert_no_page_and_no_timer(1U);
}

void test_connect_is_refused_while_another_device_is_connecting(void)
{
    bt_ctx.initialized = true;
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(HEADSET_MAC));
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTING, HANDLE);
    TEST_ASSERT_EQUAL(BT_ERR_CONNECT_BUSY, bt_connect(WANTED_MAC));
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    TEST_ASSERT_TRUE(bt_ctx.connected);
    TEST_ASSERT_EQUAL(0, strcasecmp(HEADSET_MAC, bt_ctx.connected_mac));
}

/* ---- Another device's link is still closing ---- */

static void acl_event(const uint8_t bda[6], bool up)
{
    esp_bt_gap_cb_param_t param;
    memset(&param, 0, sizeof(param));
    if (up) {
        param.acl_conn_cmpl_stat.stat = ESP_BT_STATUS_SUCCESS;
        memcpy(param.acl_conn_cmpl_stat.bda, bda, 6U);
        bt_events_gap_callback(ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, &param);
    } else {
        memcpy(param.acl_disconn_cmpl_stat.bda, bda, 6U);
        bt_events_gap_callback(ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT, &param);
    }
}

/* Its profiles are gone, by DISCONNECT, and its link is not. */
static void old_link_left_over(void)
{
    bt_ctx.initialized = true;
    acl_event(HEADSET, true);
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    bt_connection_manager_clear_reconnect_target();
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
}

static void run_for_ms(uint32_t ms)
{
    const uint64_t end = fake_reconnect_now_ms() + ms;
    while (fake_reconnect_now_ms() < end) {
        while (fake_reconnect_run_one()) {}
        if (!fake_reconnect_timer_armed()) break;
        (void)fake_reconnect_fire_timer();
    }
}

void test_connect_waits_for_another_devices_link_to_close(void)
{
    old_link_left_over();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    run_for_ms(31000U);
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(
        0U, bt_connection_manager_get_reconnect_attempts_for_test());

    acl_event(HEADSET, false);
    run_for_ms(1000U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(WANTED_MAC));
}

void test_connect_does_not_wait_for_ever(void)
{
    old_link_left_over();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    run_for_ms(36000U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(WANTED_MAC));
}

void test_disconnect_ends_the_wait_for_a_link(void)
{
    old_link_left_over();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(WANTED_MAC));
    run_for_ms(2000U);
    bt_connection_manager_clear_reconnect_target();
    acl_event(HEADSET, false);
    assert_no_page_and_no_timer(0U);
}

void test_connect_to_the_device_whose_link_is_up_does_not_wait(void)
{
    old_link_left_over();
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(HEADSET_MAC));
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
}

/* ---- A device is connecting in while a retry falls due ---- */

static void lose_headset_with_link(void)
{
    acl_event(HEADSET, true);
    a2dp_event(ESP_A2D_CONNECTION_STATE_CONNECTED, HANDLE);
    a2dp_event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, HANDLE);
    acl_event(HEADSET, false);
}

void test_no_page_while_an_incoming_link_is_being_set_up(void)
{
    lose_headset_with_link();
    bt_connection_manager_note_incoming_link(WANTED, true);
    run_for_ms(6000U);
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(
        0U, bt_connection_manager_get_reconnect_attempts_for_test());

    /* Another link's failure says nothing about it; its own does. */
    bt_connection_manager_note_incoming_link(HEADSET, false);
    run_for_ms(1000U);
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    bt_connection_manager_note_incoming_link(WANTED, false);
    run_for_ms(1000U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_an_incoming_link_never_reported_does_not_hold_the_retries(void)
{
    lose_headset_with_link();
    bt_connection_manager_note_incoming_link(WANTED, true);
    run_for_ms(11000U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_loss_through_the_production_handler_starts_a_bounded_round);
    RUN_TEST(test_reconnection_through_the_production_handler_resets_the_round);
    RUN_TEST(test_explicit_disconnect_through_the_command_path_is_final);
    RUN_TEST(test_another_devices_acl_through_the_gap_callback_ends_the_wait);
    RUN_TEST(test_f3_incoming_connecting_holds_the_retry_that_is_waiting);
    RUN_TEST(test_f3_incoming_connecting_before_the_boot_work_runs_holds_the_first_page);
    RUN_TEST(test_f3_incoming_failure_before_the_boot_work_gives_the_full_first_page);
    RUN_TEST(test_f3_connecting_with_a_stale_handle_does_not_reach_the_manager);
    RUN_TEST(test_f2_connected_after_disconnect_is_not_published_and_starts_no_round);
    RUN_TEST(test_f2_disconnected_then_connected_after_disconnect_changes_nothing);
    RUN_TEST(test_f2_connected_after_stop_is_not_published_and_starts_no_round);
    RUN_TEST(test_f2_explicit_connect_cancelled_by_disconnect_then_connected_late);
    RUN_TEST(test_f2_another_peer_connecting_in_after_the_cancelled_open_is_accepted);
    RUN_TEST(test_connect_to_another_device_ends_the_round_that_is_waiting);
    RUN_TEST(test_connect_to_another_device_follows_the_open_in_flight);
    RUN_TEST(test_connect_after_disconnect_follows_the_open_that_is_still_paging);
    RUN_TEST(test_disconnect_cancels_a_connect_that_has_yet_to_follow);
    RUN_TEST(test_connect_is_refused_while_another_device_is_connecting);
    RUN_TEST(test_connect_waits_for_another_devices_link_to_close);
    RUN_TEST(test_connect_does_not_wait_for_ever);
    RUN_TEST(test_disconnect_ends_the_wait_for_a_link);
    RUN_TEST(test_connect_to_the_device_whose_link_is_up_does_not_wait);
    RUN_TEST(test_no_page_while_an_incoming_link_is_being_set_up);
    RUN_TEST(test_an_incoming_link_never_reported_does_not_hold_the_retries);
    return UNITY_END();
}
