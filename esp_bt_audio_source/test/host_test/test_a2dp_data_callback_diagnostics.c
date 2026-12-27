#include <string.h>

#include "unity.h"
#include "bt_events_a2dp.h"

extern void bt_manager_test_reset_btstate_mock(void);
extern void bt_manager_test_set_audio_processor_read_result(
    esp_err_t result, size_t bytes_read);
extern unsigned bt_manager_test_get_audio_processor_read_calls(void);

void setUp(void)
{
    bt_manager_test_reset_btstate_mock();
    bt_events_a2dp_test_reset_data_diagnostics();
}

void tearDown(void)
{
}

static bt_events_a2dp_data_diag_snapshot_t data_snapshot(void)
{
    bt_events_a2dp_data_diag_snapshot_t snapshot;
    TEST_ASSERT_EQUAL(ESP_OK,
                      bt_events_a2dp_test_get_data_diagnostics(&snapshot));
    return snapshot;
}

static void test_success_returns_bytes_without_failure_diagnostic(void)
{
    uint8_t buffer[32];
    memset(buffer, 0xA5, sizeof(buffer));
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 12U);

    TEST_ASSERT_EQUAL_INT32(12, bt_events_a2dp_data_callback(buffer, 32));
    TEST_ASSERT_EQUAL_UINT(1U,
                           bt_manager_test_get_audio_processor_read_calls());
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL(ESP_OK, snapshot.last_audio_read_error);
    TEST_ASSERT_EQUAL_UINT32(0U, snapshot.suppressed_audio_read_error_logs);
}

static void test_failure_returns_zero_and_records_exact_error(void)
{
    uint8_t buffer[32];
    bt_manager_test_set_audio_processor_read_result(ESP_ERR_TIMEOUT, 0U);

    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 32));
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(1U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, snapshot.last_audio_read_error);
    TEST_ASSERT_EQUAL_UINT32(0U, snapshot.suppressed_audio_read_error_logs);
}

static void test_repeated_failures_are_counted_with_bounded_logging(void)
{
    uint8_t buffer[8];
    bt_manager_test_set_audio_processor_read_result(ESP_ERR_NOT_SUPPORTED, 0U);

    for (unsigned i = 0U; i < 65U; ++i) {
        TEST_ASSERT_EQUAL_INT32(0,
                                bt_events_a2dp_data_callback(buffer, 8));
    }

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(65U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, snapshot.last_audio_read_error);
    TEST_ASSERT_EQUAL_UINT32(63U,
                             snapshot.suppressed_audio_read_error_logs);
}

static void test_invalid_requests_do_not_call_audio_processor_or_count_read_failure(void)
{
    uint8_t buffer[8];
    bt_manager_test_set_audio_processor_read_result(ESP_ERR_TIMEOUT, 0U);

    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(NULL, 8));
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, -1));
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 0));
    TEST_ASSERT_EQUAL_UINT(0U,
                           bt_manager_test_get_audio_processor_read_calls());
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL(ESP_OK, snapshot.last_audio_read_error);
}

/* The feed is held back while free heap is below the reserve (12 KiB). */

static void test_low_heap_returns_no_audio_but_still_consumes_it(void)
{
    uint8_t buffer[32];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 32U);
    bt_events_a2dp_test_set_free_heap(12U * 1024U - 1U);

    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 32));
    /* The audio was taken from the source, so nothing is delayed. */
    TEST_ASSERT_EQUAL_UINT(1U,
                           bt_manager_test_get_audio_processor_read_calls());
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(1U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_hold_episodes);
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.audio_read_failures);
}

static void test_heap_at_reserve_feeds_normally(void)
{
    uint8_t buffer[32];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 32U);
    bt_events_a2dp_test_set_free_heap(12U * 1024U);

    TEST_ASSERT_EQUAL_INT32(32, bt_events_a2dp_data_callback(buffer, 32));
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(0U, snapshot.heap_hold_episodes);
}

static void test_hold_ends_when_heap_recovers_and_episodes_are_counted(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 16U);

    bt_events_a2dp_test_set_free_heap(4000U);
    for (unsigned i = 0U; i < 5U; ++i) {
        TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    }
    bt_events_a2dp_test_set_free_heap(30000U);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(100U);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(6U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(2U, snapshot.heap_hold_episodes);
    TEST_ASSERT_EQUAL_UINT(8U,
                           bt_manager_test_get_audio_processor_read_calls());
}

/* A standing queue in the stack: free heap rests two buffers low, and every
 * further packet takes it under the reserve. Seen on a WROOM-32 with an LG
 * HBS750 after STOP and START: 24 KB with the queue empty, 15.3 KB with two
 * packets queued, 10.9 KB with three. */
#define HEAP_QUEUE_EMPTY 24028U
#define HEAP_ONE_QUEUED 19676U
#define HEAP_TWO_QUEUED 15300U
#define HEAP_THREE_QUEUED 10924U

static void test_hold_lasts_until_the_stack_queue_has_emptied(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 16U);

    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    /* Back above the reserve, but two and then one are still queued. */
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_ONE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_QUEUE_EMPTY);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));
    /* From here one packet at a time: never under the reserve again. */
    bt_events_a2dp_test_set_free_heap(HEAP_ONE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(3U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_hold_episodes);
}

static void test_wait_for_an_empty_queue_is_bounded(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 16U);

    /* The heap is short for another reason: it never reaches the target. */
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    for (unsigned i = 0U; i < 11U; ++i) {
        TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    }
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(12U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_hold_episodes);
}

static void test_after_a_wait_that_ran_out_the_plain_reserve_rule_applies(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 16U);

    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    for (unsigned i = 0U; i < 12U; ++i) {
        TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    }
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));

    /* The next dip is held for exactly as long as it lasts, as before. */
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));

    /* Once the heap has been seen above the target, draining is tried again. */
    bt_events_a2dp_test_set_free_heap(HEAP_QUEUE_EMPTY);
    TEST_ASSERT_EQUAL_INT32(16, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(15U, snapshot.heap_held_reads);
    TEST_ASSERT_EQUAL_UINT32(3U, snapshot.heap_hold_episodes);
}

static void test_low_heap_does_not_mask_a_read_failure(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_ERR_TIMEOUT, 0U);
    bt_events_a2dp_test_set_free_heap(100U);

    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(1U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.heap_held_reads);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_success_returns_bytes_without_failure_diagnostic);
    RUN_TEST(test_failure_returns_zero_and_records_exact_error);
    RUN_TEST(test_repeated_failures_are_counted_with_bounded_logging);
    RUN_TEST(test_invalid_requests_do_not_call_audio_processor_or_count_read_failure);
    RUN_TEST(test_low_heap_returns_no_audio_but_still_consumes_it);
    RUN_TEST(test_heap_at_reserve_feeds_normally);
    RUN_TEST(test_hold_ends_when_heap_recovers_and_episodes_are_counted);
    RUN_TEST(test_hold_lasts_until_the_stack_queue_has_emptied);
    RUN_TEST(test_wait_for_an_empty_queue_is_bounded);
    RUN_TEST(test_after_a_wait_that_ran_out_the_plain_reserve_rule_applies);
    RUN_TEST(test_low_heap_does_not_mask_a_read_failure);
    return UNITY_END();
}
