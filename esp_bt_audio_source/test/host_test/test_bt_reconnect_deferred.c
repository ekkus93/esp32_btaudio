/* PR #5 review, R3 and R6: the deferred reconnect logic in
 * bt_connection_manager.c, driven through a fake clock, timer, work queue and
 * stack (mocks/fake_reconnect_sched.c). A timer expiring and its queued work
 * running are separate steps here, as they are on the device. */
#include <pthread.h>
#include <stdlib.h>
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
void bt_connection_manager_note_cancelled_open(const uint8_t bda[6],
                                               bool close_sent);
bool bt_connection_manager_open_unresolved(const uint8_t bda[6]);
bool bt_connection_manager_late_connected(const uint8_t bda[6]);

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

static bool is_connected(void)
{
    return bt_get_connection_state_detailed() == BT_CONNECTION_STATE_CONNECTED;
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

/* ---- Another task doing something while the work task is in the stack ---- */

static void *clear_in_another_task(void *arg)
{
    (void)arg;
    bt_connection_manager_clear_reconnect_target();
    return NULL;
}

static void *stop_in_another_task(void *arg)
{
    (void)arg;
    bt_connection_manager_stop();
    return NULL;
}

/* Run it in another task and wait until it has returned. Not from a Unity
 * assertion: this is called from inside the code under test. */
static void run_to_completion_in_another_task(void *(*fn)(void *))
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, fn, NULL) != 0) abort();
    if (pthread_join(thread, NULL) != 0) abort();
}

static void *(*s_during_page_setup)(void *);
static void (*s_event_during_page_setup)(void);

/* The page-timeout call is in the stack and has not taken effect yet. */
static void page_setup_paused(bool short_timeout)
{
    (void)short_timeout;
    if (s_during_page_setup != NULL) {
        void *(*const fn)(void *) = s_during_page_setup;
        s_during_page_setup = NULL;
        run_to_completion_in_another_task(fn);
    }
    if (s_event_during_page_setup != NULL) {
        void (*const fn)(void) = s_event_during_page_setup;
        s_event_during_page_setup = NULL;
        fn();
    }
}

static pthread_t s_open_thread;
static bool s_open_thread_started;
static void *(*s_during_open)(void *);

/* The open call is in the stack. A disconnect that arrives now has to wait
 * for the call to return (that is the point), so it cannot be run to its end
 * from here: it is started, and joined by the test afterwards. */
static void open_paused(void)
{
    if (s_during_open != NULL) {
        void *(*const fn)(void *) = s_during_open;
        s_during_open = NULL;
        if (pthread_create(&s_open_thread, NULL, fn, NULL) != 0) abort();
        s_open_thread_started = true;
    }
}

static void join_the_task_started_during_the_open(void)
{
    TEST_ASSERT_TRUE(s_open_thread_started);
    TEST_ASSERT_EQUAL(0, pthread_join(s_open_thread, NULL));
    s_open_thread_started = false;
}

static void page_timeout_state(bool *applied_short, esp_err_t *last_error,
                               uint32_t *failures)
{
    bt_connection_manager_get_page_timeout_for_test(applied_short, last_error,
                                                    failures);
}

static void assert_page_timeout_is_default_everywhere(void)
{
    bool applied_short = true;
    page_timeout_state(&applied_short, NULL, NULL);
    TEST_ASSERT_FALSE(applied_short);
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
}

void test_r3_disconnect_while_the_open_is_being_submitted(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    s_during_open = clear_in_another_task;
    fake_reconnect_set_open_hook(open_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_open_hook(NULL);
    join_the_task_started_during_the_open();

    /* The disconnect let the open through and then closed it: one open, one
     * close, in that order, and the page timeout back to its default. */
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_close_mac(0));
    TEST_ASSERT_EQUAL_STRING("sOdC", fake_reconnect_stack_log());
    assert_page_timeout_is_default_everywhere();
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

    /* A late callback of the old wait finds the new operation armed, 4 s
     * before its time: it is not that operation's expiry and queues
     * nothing for it. Work queued under its name too early (as it could be
     * before the audit's F8) waits for what is left. */
    fake_reconnect_fire_timer_spurious();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    bt_connection_manager_reconnect_work(bt_connection_manager_get_armed_op_for_test());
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

    /* The other device leaves. (While its link is up nobody can be paged.) */
    bt_connection_manager_note_acl_disconnected(s_other);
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
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());   /* try 2: long */
}

/* Short pages let another headset in, but some headsets answer only a long
 * one. */
void test_a_round_has_short_and_long_pages(void)
{
    static const bool SHORT[5] = {true, false, true, false, false};
    lose_headset();
    for (int i = 0; i < 5; i++) {
        wait_and_submit();
        TEST_ASSERT_EQUAL(SHORT[i], fake_reconnect_page_timeout_is_short());
        open_fails();
    }
    assert_nothing_more_happens(5U);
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

/* ---------------- Audit F1: disconnect across page setup ---------------- */

static void headset_starts_connecting(void)
{
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
}


void test_f1_disconnect_during_page_timeout_setup_makes_no_open(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());      /* work queued */

    /* The work has asked the stack for the short page timeout; before that
     * takes effect, another task disconnects and returns. */
    s_during_page_setup = clear_in_another_task;
    fake_reconnect_set_page_timeout_hook(page_setup_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_page_timeout_hook(NULL);

    /* Nothing was paged, so there is nothing to close and nothing counted.
     * The two page-timeout settings finished in the opposite order to the
     * one they were wanted in; the stack's last one is the default. */
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
    TEST_ASSERT_EQUAL_STRING("sd", fake_reconnect_stack_log());
    assert_page_timeout_is_default_everywhere();
    assert_nothing_more_happens(0U);

    /* And the board is not left unable to connect. */
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
}

void test_f1_stop_during_page_timeout_setup_makes_no_open(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    s_during_page_setup = stop_in_another_task;
    fake_reconnect_set_page_timeout_hook(page_setup_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_page_timeout_hook(NULL);

    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING("sd", fake_reconnect_stack_log());
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
    assert_nothing_more_happens(0U);
}

/* A headset round with one open made and ended, and a second device that
 * linked up meanwhile: the next work is the takeover's first open. The
 * restore of the page timeout is refused once on the way, so that the
 * takeover has a setting of its own to make before it opens. */
static void takeover_work_queued_with_page_setup_ahead(void)
{
    lose_headset();
    wait_and_submit();                                  /* headset, short */
    const esp_err_t refuse_once[] = {ESP_FAIL};
    fake_reconnect_script_page_timeouts(refuse_once, 1U);
    bt_connection_manager_note_acl_connected(s_other);  /* closes the open */
    bool applied_short = false;
    page_timeout_state(&applied_short, NULL, NULL);
    TEST_ASSERT_TRUE(applied_short);                    /* restore refused */
    open_fails();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_queued());
    TEST_ASSERT_EQUAL_STRING("sOCx", fake_reconnect_stack_log());
}

void test_f1_disconnect_during_takeover_page_setup_makes_no_open(void)
{
    takeover_work_queued_with_page_setup_ahead();

    s_during_page_setup = clear_in_another_task;
    fake_reconnect_set_page_timeout_hook(page_setup_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_page_timeout_hook(NULL);

    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING("sOCxd", fake_reconnect_stack_log());
    assert_page_timeout_is_default_everywhere();
    assert_nothing_more_happens(1U);
}

void test_f1_takeover_work_cancelled_before_it_runs_and_after_dispatch(void)
{
    takeover_work_queued_with_page_setup_ahead();
    bt_connection_manager_clear_reconnect_target();
    TEST_ASSERT_TRUE(fake_reconnect_run_one());         /* the old work */
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_opens_to(OTHER_MAC));
    assert_page_timeout_is_default_everywhere();
    assert_nothing_more_happens(1U);
}

void test_f1_disconnect_inside_an_accepted_takeover_open_closes_it_once(void)
{
    takeover_work_queued_with_page_setup_ahead();
    s_during_open = clear_in_another_task;
    fake_reconnect_set_open_hook(open_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_open_hook(NULL);
    join_the_task_started_during_the_open();

    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(OTHER_MAC));
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_close_count());
    TEST_ASSERT_EQUAL_STRING(OTHER_MAC, fake_reconnect_close_mac(1));
    TEST_ASSERT_EQUAL_STRING("sOCxdOC", fake_reconnect_stack_log());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_other);
    assert_nothing_more_happens(2U);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_opens_to(HEADSET_MAC));
}

void test_f1_cancelled_preparation_is_not_charged_to_the_round(void)
{
    /* The first open is called off while it is being prepared, by a
     * connection coming in that then comes to nothing. All five opens of
     * the round are still owed, and there is no sixth. */
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    s_event_during_page_setup = headset_starts_connecting;
    fake_reconnect_set_page_timeout_hook(page_setup_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_page_timeout_hook(NULL);
    TEST_ASSERT_NULL(s_event_during_page_setup);        /* it did happen */
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());

    open_fails();                                        /* the incoming one */
    for (int i = 0; i < 5; i++) {
        wait_and_submit();
        TEST_ASSERT_EQUAL_UINT8((uint8_t)(i + 1), attempts());
        open_fails();
    }
    assert_nothing_more_happens(5U);
}

void test_f1_a_refused_short_page_timeout_is_not_reported_as_applied(void)
{
    const esp_err_t refuse_once[] = {ESP_ERR_INVALID_STATE};
    fake_reconnect_script_page_timeouts(refuse_once, 1U);
    lose_headset();
    wait_and_submit();

    bool applied_short = true;
    esp_err_t last_error = ESP_OK;
    uint32_t failures = 0U;
    page_timeout_state(&applied_short, &last_error, &failures);
    /* The open was made all the same, with the timeout the stack had: the
     * refusal ('x') comes before it. It was counted as a failure and was
     * not taken for applied; the setting was asked for again at the next
     * occasion (after the open) and taken then. */
    TEST_ASSERT_EQUAL_STRING("xOs", fake_reconnect_stack_log());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    TEST_ASSERT_EQUAL_UINT32(1U, failures);
    TEST_ASSERT_TRUE(applied_short);
    TEST_ASSERT_EQUAL(ESP_OK, last_error);
    TEST_ASSERT_TRUE(fake_reconnect_page_timeout_is_short());

    /* Refused every time: never reported as applied, the error stays. */
    open_fails();
    bt_connection_manager_clear_reconnect_target();
    assert_page_timeout_is_default_everywhere();
    const esp_err_t refuse_all[] = {ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_STATE};
    fake_reconnect_script_page_timeouts(refuse_all, 2U);
    lose_headset();
    wait_and_submit();
    page_timeout_state(&applied_short, &last_error, &failures);
    TEST_ASSERT_FALSE(applied_short);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, last_error);
    TEST_ASSERT_EQUAL_UINT32(3U, failures);
    TEST_ASSERT_FALSE(fake_reconnect_page_timeout_is_short());
    TEST_ASSERT_EQUAL_STRING("xOsdxOx", fake_reconnect_stack_log());
}

void test_f1_a_refused_restore_is_not_reported_as_done_and_is_retried(void)
{
    lose_headset();
    wait_and_submit();
    TEST_ASSERT_TRUE(fake_reconnect_page_timeout_is_short());

    const esp_err_t refuse_once[] = {ESP_FAIL};
    fake_reconnect_script_page_timeouts(refuse_once, 1U);
    bt_connection_manager_clear_reconnect_target();
    bool applied_short = false;
    esp_err_t last_error = ESP_OK;
    page_timeout_state(&applied_short, &last_error, NULL);
    TEST_ASSERT_TRUE(applied_short);                 /* still short, and known */
    TEST_ASSERT_EQUAL(ESP_FAIL, last_error);
    TEST_ASSERT_TRUE(fake_reconnect_page_timeout_is_short());
    TEST_ASSERT_EQUAL_STRING("sOxC", fake_reconnect_stack_log());

    /* The end of the cancelled open is the next occasion to try again. */
    open_fails();
    TEST_ASSERT_EQUAL_STRING("sOxCd", fake_reconnect_stack_log());
    assert_page_timeout_is_default_everywhere();
    page_timeout_state(NULL, &last_error, NULL);
    TEST_ASSERT_EQUAL(ESP_OK, last_error);
    assert_nothing_more_happens(1U);
}

/* ---------------- Audit F2: late results of a cancelled open ---------------- */

static uint32_t late_events(void)
{
    return bt_connection_manager_get_late_events_for_test();
}

void test_f2_connected_after_a_disconnect_cancelled_the_open(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_clear_reconnect_target();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());
    TEST_ASSERT_TRUE(bt_connection_manager_open_unresolved(s_headset));
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_DISCONNECTED,
                      bt_get_connection_state_detailed());

    /* The open got through before the close: the production handler asks
     * first, then (in this test) the event is delivered regardless. */
    TEST_ASSERT_TRUE(bt_connection_manager_late_connected(s_headset));
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());   /* no second */
    TEST_ASSERT_EQUAL_STRING(
        "", bt_connection_manager_get_last_connected_addr_for_test());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_DISCONNECTED,
                      bt_get_connection_state_detailed());
    TEST_ASSERT_FALSE(is_connected());
    TEST_ASSERT_EQUAL_UINT32(3U, late_events());

    /* Its end frees the peer and starts no round. Twice over. */
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_FALSE(bt_connection_manager_open_unresolved(s_headset));
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    assert_nothing_more_happens(1U);
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
}

void test_f2_connected_after_a_stop(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_stop();

    TEST_ASSERT_TRUE(bt_connection_manager_late_connected(s_headset));
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_FALSE(is_connected());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());      /* no round */
    TEST_ASSERT_EQUAL_UINT32(3U, late_events());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    assert_nothing_more_happens(1U);

    /* Bluetooth comes up again: everything is as at boot. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connection_manager_start());
    TEST_ASSERT_FALSE(bt_connection_manager_late_connected(s_headset));
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_opens_to(HEADSET_MAC));
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_EQUAL_STRING(
        HEADSET_MAC, bt_connection_manager_get_last_connected_addr_for_test());
}

void test_f2_a_close_the_stack_refused_is_made_once_when_the_open_connects(void)
{
    lose_headset();
    wait_and_submit();
    mock_a2dp_set_disconnect_result(ESP_BT_STATUS_FAIL);
    bt_connection_manager_clear_reconnect_target();     /* close refused */
    mock_a2dp_set_disconnect_result(ESP_BT_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_close_count());

    TEST_ASSERT_TRUE(bt_connection_manager_late_connected(s_headset));
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_close_count());
    TEST_ASSERT_TRUE(bt_connection_manager_late_connected(s_headset));
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_close_count());
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    assert_nothing_more_happens(1U);
}

void test_f2_same_peer_waits_for_the_cancelled_open_and_another_peer_does_not(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_clear_reconnect_target();

    /* The same peer cannot be told apart from the cancelled open yet. */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    /* Another peer connecting in is a connection like any other. */
    TEST_ASSERT_FALSE(bt_connection_manager_late_connected(s_other));
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_other);
    TEST_ASSERT_EQUAL_STRING(
        OTHER_MAC, bt_connection_manager_get_last_connected_addr_for_test());
    TEST_ASSERT_TRUE(is_connected());

    /* The cancelled open ends meanwhile: not the connected peer's loss. */
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_TRUE(is_connected());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_FALSE(bt_connection_manager_open_unresolved(s_headset));
}

void test_f2_fresh_connect_to_the_same_peer_after_the_cancelled_open_ended(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_clear_reconnect_target();
    open_fails();                                        /* its end */

    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_FALSE(bt_connection_manager_late_connected(s_headset));
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    TEST_ASSERT_TRUE(is_connected());
    TEST_ASSERT_EQUAL_STRING(
        HEADSET_MAC, bt_connection_manager_get_last_connected_addr_for_test());
}

void test_f2_an_end_that_is_never_reported_does_not_block_the_peer_for_good(void)
{
    lose_headset();
    wait_and_submit();
    bt_connection_manager_clear_reconnect_target();
    fake_reconnect_advance_ms(29000U);
    TEST_ASSERT_TRUE(bt_connection_manager_open_unresolved(s_headset));
    fake_reconnect_advance_ms(2000U);
    TEST_ASSERT_FALSE(bt_connection_manager_open_unresolved(s_headset));
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
}

void test_f2_explicit_open_cancelled_outside_the_reconnect_logic(void)
{
    /* What bt_disconnect() reports for an explicit CONNECT in flight. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTING, s_headset);
    bt_connection_manager_note_cancelled_open(s_headset, true);
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_DISCONNECTED,
                      bt_get_connection_state_detailed());

    TEST_ASSERT_TRUE(bt_connection_manager_late_connected(s_headset));
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_EQUAL_STRING(
        "", bt_connection_manager_get_last_connected_addr_for_test());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_close_count());
    assert_nothing_more_happens(0U);
}

/* ---------------- Audit F3: a connection coming in ---------------- */

void test_f3_connection_coming_in_while_the_open_is_prepared_holds_it(void)
{
    lose_headset();
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    s_event_during_page_setup = headset_starts_connecting;
    fake_reconnect_set_page_timeout_hook(page_setup_paused);
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    fake_reconnect_set_page_timeout_hook(NULL);

    /* No open on top of the connection that is coming in, nothing counted. */
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(0U, attempts());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());

    /* It comes to nothing: the attempt that was held is made, once. */
    open_fails();
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
}

void test_f3_the_opens_own_connecting_event_is_not_a_second_connection(void)
{
    lose_headset();
    wait_and_submit();
    headset_starts_connecting();                 /* the stack, about our open */
    TEST_ASSERT_EQUAL_UINT8(1U, attempts());
    open_fails();
    /* Still the round's first attempt ended: the second is scheduled. */
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_UINT32(4000U, fake_reconnect_timer_delay_ms());
    wait_and_submit();
    TEST_ASSERT_EQUAL_UINT8(2U, attempts());
    TEST_ASSERT_EQUAL_size_t(2U, fake_reconnect_open_count());
}

/* ---------------- Audit F8: expiries, stop and failures ---------------- */

static void a_different_headset_is_lost(void)
{
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_third);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_third);
}

void test_f8_an_old_expiry_cannot_act_for_an_operation_armed_after_it(void)
{
    lose_headset();
    const uint32_t old_op = bt_connection_manager_get_armed_op_for_test();
    fake_reconnect_advance_ms(4000U);            /* the wait is over... */
    /* ...and its timer callback has been started but has not looked at
     * anything yet, when a different headset is lost and a new operation
     * armed. The old callback then runs. */
    fake_reconnect_set_expiry_hook(a_different_headset_is_lost);
    fake_reconnect_fire_timer_spurious();

    const uint32_t new_op = bt_connection_manager_get_armed_op_for_test();
    TEST_ASSERT_NOT_EQUAL(old_op, new_op);
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_open_count());

    /* The new operation's own expiry works as ever. */
    wait_and_submit();
    TEST_ASSERT_EQUAL_STRING(THIRD_MAC, fake_reconnect_open_mac(0));
}

static void stop_now(void)
{
    bt_connection_manager_stop();
}

void test_f8_no_delivery_and_no_rearm_once_stopping(void)
{
    /* Stop before the callback looks. */
    lose_headset();
    fake_reconnect_advance_ms(4000U);
    const unsigned starts = fake_reconnect_timer_starts();
    fake_reconnect_set_expiry_hook(stop_now);
    fake_reconnect_fire_timer_spurious();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    TEST_ASSERT_EQUAL_UINT(starts, fake_reconnect_timer_starts());

    /* Stop between a refused delivery and the attempt to deliver again. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connection_manager_start());
    lose_headset();
    fake_reconnect_advance_ms(4000U);
    const unsigned starts2 = fake_reconnect_timer_starts();
    fake_reconnect_refuse_dispatches(1U);
    fake_reconnect_set_refused_hook(stop_now);
    fake_reconnect_fire_timer_spurious();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    TEST_ASSERT_EQUAL_UINT(starts2, fake_reconnect_timer_starts());
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());

    /* Stopped: work that was queued earlier, and events, do nothing. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    assert_nothing_more_happens(0U);

    /* Up again, scheduling works. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connection_manager_start());
    lose_headset();
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
}

void test_f8_an_expiry_that_can_be_neither_queued_nor_rearmed_is_visible(void)
{
    lose_headset();
    fake_reconnect_refuse_dispatches(1U);
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    TEST_ASSERT_TRUE(fake_reconnect_timer_armed());      /* delivered again */

    fake_reconnect_refuse_dispatches(1U);
    fake_reconnect_fail_timer_starts(true);
    TEST_ASSERT_TRUE(fake_reconnect_fire_timer());
    fake_reconnect_fail_timer_starts(false);
    TEST_ASSERT_EQUAL_UINT32(
        2U, bt_connection_manager_get_undelivered_expiries_for_test());
    TEST_ASSERT_EQUAL_UINT32(
        1U, bt_connection_manager_get_lost_expiries_for_test());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED,
                      bt_get_connection_state_detailed());
    assert_nothing_more_happens(0U);

    /* Recoverable: the next connect starts cleanly. */
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    TEST_ASSERT_TRUE(fake_reconnect_run_one());
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
}

void test_f8_start_fails_cleanly_without_its_locks(void)
{
    bt_connection_manager_fail_next_lock_create_for_test();
    TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, bt_connection_manager_start());

    /* Nothing runs without them. */
    event(ESP_A2D_CONNECTION_STATE_CONNECTED, s_headset);
    event(ESP_A2D_CONNECTION_STATE_DISCONNECTED, s_headset);
    TEST_ASSERT_FALSE(fake_reconnect_timer_armed());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bt_connection_manager_connect_with_retries(HEADSET_MAC));
    fake_reconnect_fire_timer_spurious();
    TEST_ASSERT_EQUAL_size_t(0U, fake_reconnect_queued());
    bt_connection_manager_clear_reconnect_target();
    bt_connection_manager_stop();

    /* The next start succeeds and everything works. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_connection_manager_start());
    lose_headset();
    wait_and_submit();
    TEST_ASSERT_EQUAL_size_t(1U, fake_reconnect_open_count());
    TEST_ASSERT_EQUAL_STRING(HEADSET_MAC, fake_reconnect_open_mac(0));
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
    RUN_TEST(test_a_round_has_short_and_long_pages);
    RUN_TEST(test_r6_a_connection_resets_the_round);
    RUN_TEST(test_r6_terminal_events_do_not_consume_the_budget_twice);
    RUN_TEST(test_r6_cancelling_a_waiting_attempt_consumes_nothing);
    RUN_TEST(test_boot_connect_opens_at_once_and_retries_a_failed_open);
    RUN_TEST(test_boot_connect_gives_up_after_five_opens);
    RUN_TEST(test_boot_connect_is_cancelled_by_a_disconnect);
    RUN_TEST(test_boot_connect_waits_for_a_connection_that_is_coming_in);
    RUN_TEST(test_boot_connect_headset_connecting_in_during_the_wait_holds_the_page);
    RUN_TEST(test_boot_connect_is_refused_while_connected_or_busy);
    RUN_TEST(test_f1_disconnect_during_page_timeout_setup_makes_no_open);
    RUN_TEST(test_f1_stop_during_page_timeout_setup_makes_no_open);
    RUN_TEST(test_f1_disconnect_during_takeover_page_setup_makes_no_open);
    RUN_TEST(test_f1_takeover_work_cancelled_before_it_runs_and_after_dispatch);
    RUN_TEST(test_f1_disconnect_inside_an_accepted_takeover_open_closes_it_once);
    RUN_TEST(test_f1_cancelled_preparation_is_not_charged_to_the_round);
    RUN_TEST(test_f1_a_refused_short_page_timeout_is_not_reported_as_applied);
    RUN_TEST(test_f1_a_refused_restore_is_not_reported_as_done_and_is_retried);
    RUN_TEST(test_f2_connected_after_a_disconnect_cancelled_the_open);
    RUN_TEST(test_f2_connected_after_a_stop);
    RUN_TEST(test_f2_a_close_the_stack_refused_is_made_once_when_the_open_connects);
    RUN_TEST(test_f2_same_peer_waits_for_the_cancelled_open_and_another_peer_does_not);
    RUN_TEST(test_f2_fresh_connect_to_the_same_peer_after_the_cancelled_open_ended);
    RUN_TEST(test_f2_an_end_that_is_never_reported_does_not_block_the_peer_for_good);
    RUN_TEST(test_f2_explicit_open_cancelled_outside_the_reconnect_logic);
    RUN_TEST(test_f3_connection_coming_in_while_the_open_is_prepared_holds_it);
    RUN_TEST(test_f3_the_opens_own_connecting_event_is_not_a_second_connection);
    RUN_TEST(test_f8_an_old_expiry_cannot_act_for_an_operation_armed_after_it);
    RUN_TEST(test_f8_no_delivery_and_no_rearm_once_stopping);
    RUN_TEST(test_f8_an_expiry_that_can_be_neither_queued_nor_rearmed_is_visible);
    RUN_TEST(test_f8_start_fails_cleanly_without_its_locks);
    return UNITY_END();
}
