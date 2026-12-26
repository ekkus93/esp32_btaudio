/* PR #5 review, R3 and R6: the deferred reconnect logic in
 * bt_connection_manager.c, driven through a fake clock, timer, work queue and
 * stack (mocks/fake_reconnect_sched.c). A timer expiring and its queued work
 * running are separate steps here, as they are on the device. */
#include <string.h>

#include "unity.h"
#include "esp_err.h"
#include "esp_bt.h"
#include "bt_source.h"
#include "bt_reconnect_ops.h"
#include "mock_a2dp.h"
#include "fake_reconnect_sched.h"

void bt_connection_state_cb(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr);
void bt_connection_manager_reset_state_for_test(void);
uint8_t bt_connection_manager_get_reconnect_attempts_for_test(void);
const char *bt_connection_manager_get_last_connected_addr_for_test(void);
void bt_connection_manager_age_takeover_for_test(uint32_t ms);
/* Declared in bt_manager.h, which cannot be included next to bt_source.h. */
void bt_connection_manager_note_acl_connected(const uint8_t bda[6]);
void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6]);
void bt_connection_manager_clear_reconnect_target(void);
esp_err_t bt_connection_manager_connect_with_retries(const char *mac);

#define HEADSET_MAC "A0:A1:A2:A3:A4:A5"
#define OTHER_MAC   "B0:B1:B2:B3:B4:B5"
#define THIRD_MAC   "C0:C1:C2:C3:C4:C5"

static esp_bd_addr_t s_headset = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
static esp_bd_addr_t s_other = {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5};
static esp_bd_addr_t s_third = {0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5};

void setUp(void)
{
    mock_a2dp_reset();
    bt_connection_manager_reset_state_for_test();
    fake_reconnect_install();
    bt_connection_manager_start();
}

void tearDown(void)
{
    mock_a2dp_reset();
}

static void event(esp_a2d_connection_state_t state, esp_bd_addr_t addr)
{
    bt_connection_state_cb(state, addr);
}

/* The headset was connected and is lost: a round begins, nothing submitted. */
static void lose_headset(void)
{
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
}

/* The wait ends and its work runs: one open is submitted. */
static void wait_and_submit(void)
{
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
}

/* The open in flight ends without a connection. */
static void open_fails(void)
{
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
}

static uint8_t attempts(void)
{
    return bt_connection_manager_get_reconnect_attempts_for_test();
}

/* Whatever is left over is delivered: stale expiries, queued work, and a
 * good long wait. None of it may start a connection. */
static void assert_nothing_more_happens(size_t opens_expected)
{
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_settle();
    fake_reconnect_advance_ms(60000U);
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(opens_expected, fake_reconnect_open_count());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
}

/* ---------------- R3: disconnect is final ---------------- */

void test_r3_disconnect_during_takeover_retry_wait_sends_no_second_page(void)
{
    /* The reviewed failure. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    bt_connection_manager_note_acl_connected(s_other);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());       /* first try, at once */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(OTHER_MAC));

    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_other);   /* it failed */
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(1500U, fake_reconnect_timer_delay_ms());

    bt_connection_manager_clear_reconnect_target();            /* DISCONNECT */
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    assert_nothing_more_happens(1U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_r3_disconnect_before_expiry_cancels_the_page(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());

    bt_connection_manager_clear_reconnect_target();
    TEST_ASSERT_EQUAL_STRING(
        "", bt_connection_manager_get_last_connected_addr_for_test());
    assert_nothing_more_happens(0U);
}

void test_r3_disconnect_after_expiry_but_before_the_work_runs(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_queued());

    bt_connection_manager_clear_reconnect_target();
    TEST_ASSERT_TRUE(fake_reconnect_run_one());        /* the queued work */
    assert_nothing_more_happens(0U);
}

void test_r3_disconnect_during_an_open_in_flight(void)
{
    lose_headset();
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_TRUE(fake_reconnect_page_timeout_is_short());

    bt_connection_manager_clear_reconnect_target();
    /* The open goes the way of the disconnect... */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_close_mac(0));
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
    /* ...and its end starts no new round. */
    open_fails();
    assert_nothing_more_happens(1U);
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
}

static void disconnect_from_inside_the_open(void)
{
    bt_connection_manager_clear_reconnect_target();
}

void test_r3_disconnect_while_the_open_is_being_submitted(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    fake_reconnect_set_open_hook(disconnect_from_inside_the_open);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_open_hook(NULL);

    /* The open the stack accepted a moment after the disconnect is closed
     * again by the work that submitted it. */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_close_mac(0));
    open_fails();
    assert_nothing_more_happens(1U);
}

void test_r3_old_expiry_cannot_page_in_a_later_round(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());      /* work queued */
    const uint32_t old_op = fake_reconnect_last_queued_op();

    /* Before that work runs, a different headset connects and is lost. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_third);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_third);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());

    TEST_ASSERT_TRUE(fake_reconnect_run_one());         /* the old work */
    bt_connection_manager_reconnect_work(old_op);       /* and once more */
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());

    /* A late callback of the old wait arrives under the new operation's
     * name, 4 s too early: the new operation keeps waiting. */
    fake_reconnect_fire_timer_spurious();
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());

    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_STRING(THIRD_MAC, fake_reconnect_open_mac(0));
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_r3_stop_and_start_leave_old_work_without_authority(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());      /* work queued */

    bt_connection_manager_stop();
    bt_connection_manager_start();
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    assert_nothing_more_happens(0U);

    /* A fresh connection after the restart behaves normally. */
    lose_headset();
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_open_mac(0));
}

void test_r3_stop_during_an_open_closes_nothing_twice(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_stop();
    open_fails();
    assert_nothing_more_happens(1U);
}

void test_r3_explicit_connection_after_a_disconnect_still_works(void)
{
    lose_headset();
    bt_connection_manager_clear_reconnect_target();
    assert_nothing_more_happens(0U);

    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_third);
    TEST_ASSERT_EQUAL_STRING(
        THIRD_MAC, bt_connection_manager_get_last_connected_addr_for_test());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_third);
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_STRING(THIRD_MAC, fake_reconnect_open_mac(0));
}

void test_r3_full_work_queue_is_reported_and_the_expiry_delivered_again(void)
{
    lose_headset();
    fake_reconnect_refuse_dispatches(2U);

    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_EQUAL_UINT32(
        1U, bt_connection_manager_get_undelivered_expiries_for_test());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(250U, fake_reconnect_timer_delay_ms());

    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_EQUAL_UINT32(
        2U, bt_connection_manager_get_undelivered_expiries_for_test());

    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
}

void test_r3_a_wait_that_cannot_be_scheduled_ends_the_round_visibly(void)
{
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    fake_reconnect_fail_timer_starts(true);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);

    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED,
                      bt_get_connection_state_detailed());
    fake_reconnect_fail_timer_starts(false);
    assert_nothing_more_happens(0U);
}

void test_r3_the_work_rechecks_the_connection_before_opening(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());      /* work queued */
    /* The headset comes back by itself before the work runs. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    assert_nothing_more_happens(0U);
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
}

/* ---------------- R6: bounded, cancellable attempts ---------------- */

void test_r6_synchronous_open_failure_schedules_the_next_attempt(void)
{
    const esp_err_t results[] = {ESP_FAIL};
    fake_reconnect_script_opens(results, 1U);
    lose_headset();
    wait_and_submit();

    /* Counted, reported, and the next attempt waits on the timer: no
     * recursion into a second open and no sleep. */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED,
                      bt_get_connection_state_detailed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());

    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(2U, attempts());
}

void test_r6_five_submissions_then_no_sixth(void)
{
    /* Immediate and asynchronous failures mixed. */
    const esp_err_t results[] = {ESP_FAIL, ESP_OK, ESP_FAIL, ESP_OK, ESP_OK};
    fake_reconnect_script_opens(results, 5U);
    lose_headset();

    for (int i = 0; i < 5; i++) {
        wait_and_submit();
        TEST_ASSERT_EQUAL_UINT8((uint8_t)(i + 1), attempts());
        if (results[i] == ESP_OK) open_fails();
    }
    TEST_ASSERT_EQUAL_size_t(5U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
    open_fails();                       /* a stray terminal event */
    assert_nothing_more_happens(5U);
    TEST_ASSERT_EQUAL_UINT8(5U, attempts());
}

static void four_failures_and_a_fifth_waiting(void)
{
    lose_headset();
    for (int i = 0; i < 4; i++) {
        wait_and_submit();
        open_fails();
    }
    TEST_ASSERT_EQUAL_size_t(4U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(4U, attempts());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
}

void test_r6_other_device_cancels_the_fifth_page_that_is_still_waiting(void)
{
    four_failures_and_a_fifth_waiting();

    bt_connection_manager_note_acl_connected(s_other);
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_close_count());
    assert_nothing_more_happens(4U);
    TEST_ASSERT_EQUAL_size_t(4U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
}

void test_r6_the_headsets_own_link_is_not_a_takeover(void)
{
    four_failures_and_a_fifth_waiting();

    bt_connection_manager_note_acl_connected(s_headset);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(5U, fake_reconnect_opens_to(HEADSET_MAC));
    open_fails();
    assert_nothing_more_happens(5U);
}

void test_r6_other_device_during_an_open_then_the_round_resumes(void)
{
    lose_headset();
    wait_and_submit();                                  /* headset #1 */
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());

    bt_connection_manager_note_acl_connected(s_other);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_close_mac(0));
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());            /* budget kept */

    /* The ended open is dealt with once; then the candidate is paged, with
     * the normal page timeout. */
    open_fails();
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_STRING(OTHER_MAC, fake_reconnect_open_mac(1));
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());

    /* It fails; the second and last try fails at once in the stack. */
    const esp_err_t second_try[] = {ESP_FAIL};
    fake_reconnect_script_opens(second_try, 1U);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_other);
    TEST_ASSERT_EQUAL_UINT32(1500U, fake_reconnect_timer_delay_ms());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(OTHER_MAC));

    /* The headset's round carries on with what it had left: four more. */
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());
        wait_and_submit();
        open_fails();
    }
    assert_nothing_more_happens(7U);
    TEST_ASSERT_EQUAL_size_t(5U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_UINT8(5U, attempts());
}

void test_r6_candidate_that_left_long_ago_is_not_paged(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_note_acl_connected(s_other);
    bt_connection_manager_note_acl_disconnected(s_other);
    fake_reconnect_advance_ms(31000U);

    open_fails();
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_r6_candidate_that_leaves_during_the_retry_wait_is_dropped(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_note_acl_connected(s_other);
    open_fails();
    TEST_ASSERT_TRUE(fake_reconnect_run_one());         /* candidate try 1 */
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_other);
    TEST_ASSERT_EQUAL_UINT32(1500U, fake_reconnect_timer_delay_ms());

    bt_connection_manager_note_acl_disconnected(s_other);
    bt_connection_manager_age_takeover_for_test(31000U);
    wait_and_submit();                                  /* no second try */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_page_timeout_is_short());    /* retries */
}

void test_r6_a_connection_resets_the_round(void)
{
    lose_headset();
    for (int i = 0; i < 3; i++) {
        wait_and_submit();
        open_fails();
    }
    wait_and_submit();
    TEST_ASSERT_EQUAL_UINT8(4U, attempts());
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);   /* it worked */
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());

    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    for (int i = 0; i < 5; i++) {
        wait_and_submit();
        open_fails();
    }
    assert_nothing_more_happens(9U);
    TEST_ASSERT_EQUAL_UINT8(5U, attempts());
}

void test_r6_terminal_events_do_not_consume_the_budget_twice(void)
{
    lose_headset();
    wait_and_submit();
    open_fails();
    const unsigned starts = fake_reconnect_timer_starts();
    open_fails();                                       /* duplicate */
    open_fails();
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    TEST_ASSERT_EQUAL_UINT(starts, fake_reconnect_timer_starts());

    /* A peer's connection attempt interrupts the wait and comes to nothing:
     * the same attempt waits again, uncounted. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_third);
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    fake_reconnect_fire_timer_spurious();
    (void)fake_reconnect_run_one();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_third);
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());

    for (int i = 0; i < 4; i++) {
        wait_and_submit();
        open_fails();
    }
    assert_nothing_more_happens(5U);
}

void test_r6_cancelling_a_waiting_attempt_consumes_nothing(void)
{
    lose_headset();
    wait_and_submit();
    open_fails();
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    bt_connection_manager_note_acl_connected(s_other);   /* cancels #2 */
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    assert_nothing_more_happens(1U);
}

/* ---------------- Boot auto-connect: a round, not one open ---------------- */

void test_boot_connect_opens_at_once_and_retries_a_failed_open(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());      /* no wait first */
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());   /* full page */

    /* The collision: the open ends without ever having been connected. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
    open_fails();
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(HEADSET_MAC));

    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
    assert_nothing_more_happens(2U);
}

void test_boot_connect_gives_up_after_five_opens(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    open_fails();
    for (int i = 0; i < 4; i++) {
        wait_and_submit();
        open_fails();
    }
    TEST_ASSERT_EQUAL_UINT8(5U, attempts());
    assert_nothing_more_happens(5U);
}

void test_boot_connect_is_cancelled_by_a_disconnect(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    open_fails();
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());

    bt_connection_manager_clear_reconnect_target();
    assert_nothing_more_happens(1U);
}

void test_boot_connect_waits_for_a_connection_that_is_coming_in(void)
{
    /* The headset got in first: no open on top of its connection. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    (void)fake_reconnect_settle();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());

    /* It came to nothing: now the board tries. */
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_boot_connect_headset_connecting_in_during_the_wait_holds_the_page(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    open_fails();
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);   /* its own try */
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    assert_nothing_more_happens(1U);
}

void test_boot_connect_is_refused_while_connected_or_busy(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_connection_manager_connect_with_retries(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_connection_manager_connect_with_retries("nonsense"));

    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_connection_manager_connect_with_retries(OTHER_MAC));
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);   /* round runs */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_connection_manager_connect_with_retries(OTHER_MAC));
    TEST_ASSERT_EQUAL_STRING(
        HEADSET_MAC, bt_connection_manager_get_last_connected_addr_for_test());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_r3_disconnect_during_takeover_retry_wait_sends_no_second_page);
    RUN_TEST(test_r3_disconnect_before_expiry_cancels_the_page);
    RUN_TEST(test_r3_disconnect_after_expiry_but_before_the_work_runs);
    RUN_TEST(test_r3_disconnect_during_an_open_in_flight);
    RUN_TEST(test_r3_disconnect_while_the_open_is_being_submitted);
    RUN_TEST(test_r3_old_expiry_cannot_page_in_a_later_round);
    RUN_TEST(test_r3_stop_and_start_leave_old_work_without_authority);
    RUN_TEST(test_r3_stop_during_an_open_closes_nothing_twice);
    RUN_TEST(test_r3_explicit_connection_after_a_disconnect_still_works);
    RUN_TEST(test_r3_full_work_queue_is_reported_and_the_expiry_delivered_again);
    RUN_TEST(test_r3_a_wait_that_cannot_be_scheduled_ends_the_round_visibly);
    RUN_TEST(test_r3_the_work_rechecks_the_connection_before_opening);
    RUN_TEST(test_r6_synchronous_open_failure_schedules_the_next_attempt);
    RUN_TEST(test_r6_five_submissions_then_no_sixth);
    RUN_TEST(test_r6_other_device_cancels_the_fifth_page_that_is_still_waiting);
    RUN_TEST(test_r6_the_headsets_own_link_is_not_a_takeover);
    RUN_TEST(test_r6_other_device_during_an_open_then_the_round_resumes);
    RUN_TEST(test_r6_candidate_that_left_long_ago_is_not_paged);
    RUN_TEST(test_r6_candidate_that_leaves_during_the_retry_wait_is_dropped);
    RUN_TEST(test_r6_a_connection_resets_the_round);
    RUN_TEST(test_r6_terminal_events_do_not_consume_the_budget_twice);
    RUN_TEST(test_r6_cancelling_a_waiting_attempt_consumes_nothing);
    RUN_TEST(test_boot_connect_opens_at_once_and_retries_a_failed_open);
    RUN_TEST(test_boot_connect_gives_up_after_five_opens);
    RUN_TEST(test_boot_connect_is_cancelled_by_a_disconnect);
    RUN_TEST(test_boot_connect_waits_for_a_connection_that_is_coming_in);
    RUN_TEST(test_boot_connect_headset_connecting_in_during_the_wait_holds_the_page);
    RUN_TEST(test_boot_connect_is_refused_while_connected_or_busy);
    return UNITY_END();
}
