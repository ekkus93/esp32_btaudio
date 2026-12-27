// Host-side FreeRTOS harness for bt_app_core queue handling
#include "unity.h"
#include "bt_app_core.h"
#include "freertos/task.h"
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

// Minimal osi_allocator stubs to satisfy bt_app_core dependencies
void *osi_malloc(size_t size) { return malloc(size); }
void osi_free(void *ptr) { free(ptr); }
void *osi_malloc_func(size_t size) { return malloc(size); }
void *osi_calloc_func(size_t size) { return calloc(1, size); }
void osi_free_func(void *ptr) { free(ptr); }

// The production code uses FreeRTOS queues/tasks; host mocks keep counts
//and never run the created task, which lets us fill the queue deterministically.

static unsigned s_cb_calls;
static uint16_t s_last_event;
static bool s_copy_called;
static bool s_free_called;
static void *s_last_param_ptr;
static uint8_t s_last_param_value;

static void dummy_cb(uint16_t event, void *param)
{
    (void)param;
    s_cb_calls++;
    s_last_event = event;
}

static void param_capture_cb(uint16_t event, void *param)
{
    (void)event;
    uint8_t *p = (uint8_t *)param;
    TEST_ASSERT_NOT_NULL(p);
    s_last_param_ptr = param;
    s_last_param_value = *p;
    s_cb_calls++;
    s_last_event = event;
}

static int failing_copy_cb(bt_app_msg_t *msg, void *dest, int len)
{
    (void)msg;
    (void)dest;
    (void)len;
    return BT_APP_WORK_FAIL;
}

static void test_free_cb(void *param)
{
    s_free_called = true;
    free(param);
}

static int custom_copy_cb(bt_app_msg_t *msg, void *p_dest, int len)
{
    s_copy_called = true;
    msg->param = malloc((size_t)len);
    if (!msg->param) {
        return BT_APP_WORK_FAIL;
    }
    memcpy(msg->param, p_dest, (size_t)len);
    msg->param_free_cb = test_free_cb;
    return BT_APP_WORK_OK;
}

void setUp(void)
{
    mock_task_reset();
    bt_app_task_shut_down();
    s_cb_calls = 0;
    s_last_event = 0;
    s_copy_called = false;
    s_free_called = false;
    s_last_param_ptr = NULL;
    s_last_param_value = 0;
}

void tearDown(void)
{
    bt_app_task_shut_down();
}

void test_bt_app_core_should_fail_when_queue_full_and_not_drained(void)
{
    bt_app_task_start_up();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_create_count());

    int payload = 0x55;
    unsigned sent = 0;
    for (; sent < 20; ++sent) {
        TEST_ASSERT_TRUE_MESSAGE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x100 + sent), &payload, sizeof(payload), NULL), "dispatch should succeed until queue capacity");
    }

    // One more dispatch should fail because the queue is never drained on host mocks.
    TEST_ASSERT_FALSE(bt_app_work_dispatch(dummy_cb, 0xFFFF, &payload, sizeof(payload), NULL));
    TEST_ASSERT_EQUAL_UINT(0, s_cb_calls);  // Task never ran; callbacks not executed
}

void test_bt_app_core_copy_callback_failure_should_not_enqueue(void)
{
    bt_app_task_start_up();

    int payload = 0x42;
    bool res = bt_app_work_dispatch(dummy_cb, 0x200, &payload, sizeof(payload), failing_copy_cb);
    TEST_ASSERT_FALSE(res);
    TEST_ASSERT_EQUAL_UINT(0, s_cb_calls);

    // Subsequent dispatch with default copy should still succeed, proving no stale queue entries were added.
    res = bt_app_work_dispatch(dummy_cb, 0x201, &payload, sizeof(payload), NULL);
    TEST_ASSERT_TRUE(res);
}

void test_bt_app_core_shutdown_clears_handles_and_blocks_dispatch(void)
{
    bt_app_task_start_up();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_create_count());

    bt_app_task_shut_down();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_delete_count());

    // After shutdown, dispatch should fail because the queue handle is cleared.
    bool res = bt_app_work_dispatch(dummy_cb, 0x300, NULL, 0, NULL);
    TEST_ASSERT_FALSE(res);
}

void test_bt_app_core_custom_copy_and_free_processed_via_helper(void)
{
    bt_app_task_start_up();

    int payload = 0x33;
    bool res = bt_app_work_dispatch(dummy_cb, 0x350, &payload, sizeof(payload), custom_copy_cb);
    TEST_ASSERT_TRUE(res);
    TEST_ASSERT_EQUAL_UINT(1, bt_app_core_queue_depth());

    // Drive a single queue iteration without spinning the task loop.
    TEST_ASSERT_TRUE(bt_app_core_process_once());
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_queue_depth());
    TEST_ASSERT_TRUE(s_copy_called);
    TEST_ASSERT_TRUE(s_free_called);
    TEST_ASSERT_EQUAL_UINT(1, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(0x350, s_last_event);
}

void test_bt_app_core_process_once_drains_multiple_messages(void)
{
    bt_app_task_start_up();

    int payload = 0x44;
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x360 + i), &payload, sizeof(payload), NULL));
    }
    TEST_ASSERT_EQUAL_UINT(3, bt_app_core_queue_depth());

    unsigned drained = 0;
    while (bt_app_core_process_once()) {
        drained++;
    }

    TEST_ASSERT_EQUAL_UINT(3, drained);
    TEST_ASSERT_EQUAL_UINT(3, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_queue_depth());
}

void test_bt_app_core_default_copy_runs_when_copy_cb_is_null(void)
{
    bt_app_task_start_up();

    uint8_t payload = 0xAA;
    bool res = bt_app_work_dispatch(param_capture_cb, 0x390, &payload, sizeof(payload), NULL);
    TEST_ASSERT_TRUE(res);
    TEST_ASSERT_EQUAL_UINT(1, bt_app_core_queue_depth());

    TEST_ASSERT_TRUE(bt_app_core_process_once());
    TEST_ASSERT_EQUAL_UINT(1, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(0x390, s_last_event);
    TEST_ASSERT_NOT_NULL(s_last_param_ptr);
    TEST_ASSERT_FALSE(s_last_param_ptr == &payload);
    TEST_ASSERT_EQUAL_UINT8(payload, s_last_param_value);
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_queue_depth());
}

void test_bt_app_core_start_stop_is_idempotent(void)
{
    bt_app_task_start_up();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_create_count());

    // Second start should not create another task or queue
    bt_app_task_start_up();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_create_count());

    bt_app_task_shut_down();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_delete_count());

    // Second shutdown should be a no-op
    bt_app_task_shut_down();
    TEST_ASSERT_EQUAL_UINT(1, mock_task_delete_count());

    // Dispatch after shutdown should fail
    bool res = bt_app_work_dispatch(dummy_cb, 0x3A0, NULL, 0, NULL);
    TEST_ASSERT_FALSE(res);
}

void test_bt_app_core_queue_recovers_after_partial_drain(void)
{
    bt_app_task_start_up();

    int payload = 0x77;
    for (int i = 0; i < 20; ++i) {
        TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x3B0 + i), &payload, sizeof(payload), NULL));
    }
    TEST_ASSERT_EQUAL_UINT(20, bt_app_core_queue_depth());

    // Drain half and ensure further dispatch succeeds
    size_t drained = bt_app_core_drain(10);
    TEST_ASSERT_EQUAL_UINT(10, drained);
    TEST_ASSERT_EQUAL_UINT(10, bt_app_core_queue_depth());

    TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, 0x3BF, &payload, sizeof(payload), NULL));
    TEST_ASSERT_EQUAL_UINT(11, bt_app_core_queue_depth());
}

void test_bt_app_core_queue_recovers_after_full_drain(void)
{
    bt_app_task_start_up();

    int payload = 0x88;
    for (int i = 0; i < 20; ++i) {
        TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x3C8 + i), &payload, sizeof(payload), NULL));
    }
    TEST_ASSERT_EQUAL_UINT(20, bt_app_core_queue_depth());

    size_t drained = bt_app_core_drain(30);
    TEST_ASSERT_EQUAL_UINT(20, drained);
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_queue_depth());

    // After full drain, the queue should accept new work
    TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, 0x3D0, &payload, sizeof(payload), NULL));
    TEST_ASSERT_EQUAL_UINT(1, bt_app_core_queue_depth());
}

void test_bt_app_core_burst_dispatch_stress_with_periodic_drain(void)
{
    bt_app_task_start_up();

    const unsigned total_msgs = 40;
    unsigned sent = 0;
    unsigned processed = 0;

    for (unsigned i = 0; i < total_msgs; ++i) {
        bool res = bt_app_work_dispatch(dummy_cb, (uint16_t)(0x3C0 + i), NULL, 0, NULL);
        TEST_ASSERT_TRUE_MESSAGE(res, "dispatch should not fail under periodic draining");
        sent++;

        if (i % 5 == 4) {
            processed += bt_app_core_drain(3);
        }
    }

    processed += bt_app_core_drain(total_msgs);

    TEST_ASSERT_EQUAL_UINT(total_msgs, sent);
    TEST_ASSERT_EQUAL_UINT(total_msgs, processed);
    TEST_ASSERT_EQUAL_UINT(total_msgs, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_queue_depth());
}

void test_bt_app_core_bounded_drain_stops_at_limit(void)
{
    bt_app_task_start_up();

    int payload = 0x55;
    for (int i = 0; i < 4; ++i) {
        TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x370 + i), &payload, sizeof(payload), NULL));
    }
    TEST_ASSERT_EQUAL_UINT(4, bt_app_core_queue_depth());

    size_t drained = bt_app_core_drain(2);
    TEST_ASSERT_EQUAL_UINT(2, drained);
    TEST_ASSERT_EQUAL_UINT(2, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(2, bt_app_core_queue_depth());
}

void test_bt_app_core_zero_drain_leaves_queue_intact(void)
{
    bt_app_task_start_up();

    int payload = 0x66;
    for (int i = 0; i < 2; ++i) {
        TEST_ASSERT_TRUE(bt_app_work_dispatch(dummy_cb, (uint16_t)(0x380 + i), &payload, sizeof(payload), NULL));
    }
    TEST_ASSERT_EQUAL_UINT(2, bt_app_core_queue_depth());

    size_t drained = bt_app_core_drain(0);
    TEST_ASSERT_EQUAL_UINT(0, drained);
    TEST_ASSERT_EQUAL_UINT(0, s_cb_calls);
    TEST_ASSERT_EQUAL_UINT(2, bt_app_core_queue_depth());
}

/* ── bt_app_work_copy_cb error branches (called directly) ──────────────── */

void test_bt_app_work_copy_cb_rejects_bad_args(void)
{
    bt_app_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    int dest = 7;
    TEST_ASSERT_EQUAL_INT(BT_APP_WORK_FAIL, bt_app_work_copy_cb(NULL, &dest, sizeof(dest)));
    TEST_ASSERT_EQUAL_INT(BT_APP_WORK_FAIL, bt_app_work_copy_cb(&msg, NULL, sizeof(dest)));
    TEST_ASSERT_EQUAL_INT(BT_APP_WORK_FAIL, bt_app_work_copy_cb(&msg, &dest, -1));
}

void test_bt_app_work_copy_cb_rejects_when_param_already_set(void)
{
    bt_app_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    int already = 1;
    msg.param = &already; /* non-NULL → "already has param" rejection */
    int dest = 7;
    TEST_ASSERT_EQUAL_INT(BT_APP_WORK_FAIL, bt_app_work_copy_cb(&msg, &dest, sizeof(dest)));
}

/* ── bt_app_param_free_cb NULL branch ─────────────────────────────────── */

void test_bt_app_param_free_cb_handles_null(void)
{
    bt_app_param_free_cb(NULL); /* must not crash (the if(param) false branch) */
    TEST_PASS();
}

/* ── bt_app_task_get_stack_high_water_mark ────────────────────────────── */

void test_stack_high_water_mark_rejects_null_out_arg(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_app_task_get_stack_high_water_mark(NULL));
}

void test_stack_high_water_mark_not_supported_on_host(void)
{
    /* Host builds don't define ESP_PLATFORM, so this always reports
     * "not supported" rather than a real FreeRTOS stack watermark. */
    size_t bytes = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, bt_app_task_get_stack_high_water_mark(&bytes));
}

/* ---- PR #5 audit, F8: producers and the deletion of the queue ---- */

static pthread_t s_shutdown_thread;
static atomic_bool s_shutdown_returned;
static bool s_shutdown_returned_while_producer_was_in;
static bool s_second_producer_let_in;
static uint32_t s_producers_seen_in_hook;

static void *shutdown_in_another_task(void *arg)
{
    (void)arg;
    bt_app_task_shut_down();
    atomic_store(&s_shutdown_returned, true);
    return NULL;
}

/* Runs in a producer that has been let in and has not sent yet. */
static void producer_paused_before_the_send(void)
{
    bt_app_core_set_producer_hook_for_test(NULL);
    s_producers_seen_in_hook = bt_app_core_producers_for_test();
    if (pthread_create(&s_shutdown_thread, NULL, shutdown_in_another_task,
                       NULL) != 0) {
        abort();
    }
    /* Barrier, not a sleep: wait until the shutdown has begun (it refuses
     * newcomers as its first step). */
    while (bt_app_core_accepting_for_test()) {
        (void)sched_yield();
    }
    /* A producer arriving now is turned away... */
    s_second_producer_let_in = bt_app_work_post_token(dummy_cb, 0x402, 2U);
    /* ...and the shutdown has to wait for the one that is in: it cannot
     * have deleted the queue this producer is about to use. */
    s_shutdown_returned_while_producer_was_in =
        atomic_load(&s_shutdown_returned);
}

void test_f8_shutdown_waits_for_a_producer_that_is_about_to_send(void)
{
    bt_app_task_start_up();
    atomic_store(&s_shutdown_returned, false);
    s_shutdown_returned_while_producer_was_in = true;
    s_second_producer_let_in = true;

    bt_app_core_set_producer_hook_for_test(producer_paused_before_the_send);
    /* The send goes to the queue the producer saw: still there. (Under the
     * address sanitizer a deleted queue would end the test here.) */
    TEST_ASSERT_TRUE(bt_app_work_post_token(dummy_cb, 0x401, 1U));
    TEST_ASSERT_EQUAL(0, pthread_join(s_shutdown_thread, NULL));

    TEST_ASSERT_EQUAL_UINT32(1U, s_producers_seen_in_hook);
    TEST_ASSERT_FALSE(s_shutdown_returned_while_producer_was_in);
    TEST_ASSERT_FALSE(s_second_producer_let_in);
    TEST_ASSERT_TRUE(atomic_load(&s_shutdown_returned));
    TEST_ASSERT_EQUAL_UINT32(0U, bt_app_core_producers_for_test());
    TEST_ASSERT_EQUAL_UINT(1, mock_task_delete_count());

    /* Down: nothing is accepted. */
    TEST_ASSERT_FALSE(bt_app_work_post_token(dummy_cb, 0x403, 3U));
    TEST_ASSERT_FALSE(bt_app_work_dispatch(dummy_cb, 0x404, NULL, 0, NULL));

    /* Up again: the message of the old queue went with it; the new queue
     * starts empty and works. */
    bt_app_task_start_up();
    TEST_ASSERT_EQUAL_UINT(0, bt_app_core_drain(100U));
    TEST_ASSERT_EQUAL_UINT(0, s_cb_calls);
    TEST_ASSERT_TRUE(bt_app_work_post_token(dummy_cb, 0x405, 5U));
    TEST_ASSERT_EQUAL_UINT(1, bt_app_core_drain(100U));
    TEST_ASSERT_EQUAL_UINT(1, s_cb_calls);
    TEST_ASSERT_EQUAL_HEX16(0x405, s_last_event);
}

void test_f8_a_refused_dispatch_frees_its_copied_parameter(void)
{
    /* Down: the copy that was made for the message must not leak. */
    uint8_t payload = 7U;
    TEST_ASSERT_FALSE(bt_app_work_dispatch(dummy_cb, 0x406, &payload,
                                           sizeof(payload), custom_copy_cb));
    TEST_ASSERT_TRUE(s_copy_called);
    TEST_ASSERT_TRUE(s_free_called);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bt_app_core_should_fail_when_queue_full_and_not_drained);
    RUN_TEST(test_bt_app_core_copy_callback_failure_should_not_enqueue);
    RUN_TEST(test_bt_app_core_shutdown_clears_handles_and_blocks_dispatch);
    RUN_TEST(test_bt_app_core_custom_copy_and_free_processed_via_helper);
    RUN_TEST(test_bt_app_core_default_copy_runs_when_copy_cb_is_null);
    RUN_TEST(test_bt_app_core_process_once_drains_multiple_messages);
    RUN_TEST(test_bt_app_core_bounded_drain_stops_at_limit);
    RUN_TEST(test_bt_app_core_zero_drain_leaves_queue_intact);
    RUN_TEST(test_bt_app_core_start_stop_is_idempotent);
    RUN_TEST(test_bt_app_core_queue_recovers_after_partial_drain);
    RUN_TEST(test_bt_app_core_queue_recovers_after_full_drain);
    RUN_TEST(test_bt_app_core_burst_dispatch_stress_with_periodic_drain);
    RUN_TEST(test_bt_app_work_copy_cb_rejects_bad_args);
    RUN_TEST(test_bt_app_work_copy_cb_rejects_when_param_already_set);
    RUN_TEST(test_bt_app_param_free_cb_handles_null);
    RUN_TEST(test_stack_high_water_mark_rejects_null_out_arg);
    RUN_TEST(test_stack_high_water_mark_not_supported_on_host);
    RUN_TEST(test_f8_shutdown_waits_for_a_producer_that_is_about_to_send);
    RUN_TEST(test_f8_a_refused_dispatch_frees_its_copied_parameter);
    return UNITY_END();
}
