#include <string.h>

#include "unity.h"
#include "bt_a2dp_tx_shrink.h"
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

/* Finished packets are dropped while free heap is below the reserve (12 KiB). */
#define DROPPED() TEST_ASSERT_TRUE(bt_events_a2dp_drop_packet_for_heap())
#define SENT() TEST_ASSERT_FALSE(bt_events_a2dp_drop_packet_for_heap())

/* Answering 0 would make the stack repeat the frames in a burst. */
static void test_low_heap_never_refuses_audio(void)
{
    uint8_t buffer[32];
    bt_manager_test_set_audio_processor_read_result(ESP_OK, 32U);
    bt_events_a2dp_test_set_free_heap(100U);

    TEST_ASSERT_EQUAL_INT32(32, bt_events_a2dp_data_callback(buffer, 32));
    DROPPED();
    TEST_ASSERT_EQUAL_INT32(32, bt_events_a2dp_data_callback(buffer, 32));
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(1U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_drop_episodes);
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.audio_read_failures);
}

static void test_heap_at_reserve_sends_normally(void)
{
    bt_events_a2dp_test_set_free_heap(12U * 1024U);

    SENT();
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(0U, snapshot.heap_drop_episodes);
}

static void test_hold_ends_when_heap_recovers_and_episodes_are_counted(void)
{
    bt_events_a2dp_test_set_free_heap(4000U);
    for (unsigned i = 0U; i < 5U; ++i) {
        DROPPED();
    }
    bt_events_a2dp_test_set_free_heap(30000U);
    SENT();
    SENT();
    bt_events_a2dp_test_set_free_heap(100U);
    DROPPED();

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(6U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(2U, snapshot.heap_drop_episodes);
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
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    SENT();
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    DROPPED();
    /* Back above the reserve, but two and then one are still queued. */
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    DROPPED();
    bt_events_a2dp_test_set_free_heap(HEAP_ONE_QUEUED);
    DROPPED();
    bt_events_a2dp_test_set_free_heap(HEAP_QUEUE_EMPTY);
    SENT();
    /* From here one packet at a time: never under the reserve again. */
    bt_events_a2dp_test_set_free_heap(HEAP_ONE_QUEUED);
    SENT();

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(3U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_drop_episodes);
}

static void test_wait_for_an_empty_queue_is_bounded(void)
{
    /* The heap is short for another reason: it never reaches the target. */
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    DROPPED();
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    for (unsigned i = 0U; i < 11U; ++i) {
        DROPPED();
    }
    SENT();

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(12U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(1U, snapshot.heap_drop_episodes);
}

static void test_after_a_wait_that_ran_out_the_plain_reserve_rule_applies(void)
{
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    for (unsigned i = 0U; i < 12U; ++i) {
        DROPPED();
    }
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    SENT();

    /* The next dip is held for exactly as long as it lasts, as before. */
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    DROPPED();
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    SENT();

    /* Once the heap has been seen above the target, draining is tried again. */
    bt_events_a2dp_test_set_free_heap(HEAP_QUEUE_EMPTY);
    SENT();
    bt_events_a2dp_test_set_free_heap(HEAP_THREE_QUEUED);
    DROPPED();
    bt_events_a2dp_test_set_free_heap(HEAP_TWO_QUEUED);
    DROPPED();

    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(15U, snapshot.heap_dropped_packets);
    TEST_ASSERT_EQUAL_UINT32(3U, snapshot.heap_drop_episodes);
}

static void test_low_heap_does_not_mask_a_read_failure(void)
{
    uint8_t buffer[16];
    bt_manager_test_set_audio_processor_read_result(ESP_ERR_TIMEOUT, 0U);
    bt_events_a2dp_test_set_free_heap(100U);

    TEST_ASSERT_EQUAL_INT32(0, bt_events_a2dp_data_callback(buffer, 16));
    const bt_events_a2dp_data_diag_snapshot_t snapshot = data_snapshot();
    TEST_ASSERT_EQUAL_UINT64(1U, snapshot.audio_read_failures);
    TEST_ASSERT_EQUAL_UINT64(0U, snapshot.heap_dropped_packets);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_success_returns_bytes_without_failure_diagnostic);
    RUN_TEST(test_failure_returns_zero_and_records_exact_error);
    RUN_TEST(test_repeated_failures_are_counted_with_bounded_logging);
    RUN_TEST(test_invalid_requests_do_not_call_audio_processor_or_count_read_failure);
    RUN_TEST(test_low_heap_never_refuses_audio);
    RUN_TEST(test_heap_at_reserve_sends_normally);
    RUN_TEST(test_hold_ends_when_heap_recovers_and_episodes_are_counted);
    RUN_TEST(test_hold_lasts_until_the_stack_queue_has_emptied);
    RUN_TEST(test_wait_for_an_empty_queue_is_bounded);
    RUN_TEST(test_after_a_wait_that_ran_out_the_plain_reserve_rule_applies);
    RUN_TEST(test_low_heap_does_not_mask_a_read_failure);
    return UNITY_END();
}
