/* bt_a2dp_tx_shrink(): a media packet moves to a buffer of its own size. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "bt_a2dp_tx_shrink.h"

#define FULL 4112U

void *__real_malloc(size_t size);
static size_t s_last_malloc;
static int s_fail_malloc;
void *__wrap_malloc(size_t size)
{
    s_last_malloc = size;
    return s_fail_malloc ? NULL : __real_malloc(size);
}

void setUp(void) { s_fail_malloc = 0; s_last_malloc = 0U; }
void tearDown(void) { s_fail_malloc = 0; }

/* event, len, offset, layer_specific, then offset area and data */
static uint8_t *packet(uint16_t len, uint16_t offset)
{
    uint8_t *buf = calloc(1U, FULL);
    TEST_ASSERT_NOT_NULL(buf);
    const uint16_t hdr[4] = {7U, len, offset, 5U};
    memcpy(buf, hdr, sizeof(hdr));
    for (size_t i = sizeof(hdr); i < sizeof(hdr) + offset + len; i++) {
        buf[i] = (uint8_t)(i * 31U + 1U);
    }
    return buf;
}

static void check_kept(uint16_t len, uint16_t offset, int fail_malloc)
{
    const size_t used = 8U + (size_t)offset + len;
    uint8_t *buf = packet(len, offset);
    uint8_t *expected = packet(len, offset);
    s_fail_malloc = fail_malloc;
    s_last_malloc = 0U;
    uint8_t *out = bt_a2dp_tx_shrink(buf);
    s_fail_malloc = 0;
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_MEMORY(expected, out, used);
    free(expected);
    free(out);
}

void test_packet_moves_with_header_timestamp_and_data(void)
{
    check_kept(900U, 51U, 0);
    uint8_t *buf = packet(900U, 51U);
    uint8_t *out = bt_a2dp_tx_shrink(buf);
    TEST_ASSERT_EQUAL_UINT(975U, s_last_malloc);
    TEST_ASSERT_NOT_EQUAL(buf, out);     /* the big block is free again */
    free(out);
}

void test_without_a_gap_it_shrinks_in_place(void)
{
    check_kept(900U, 51U, 1);
}

void test_full_packet_and_null_stay(void)
{
    uint8_t *buf = packet(4040U, 51U);
    s_last_malloc = 0U;
    TEST_ASSERT_EQUAL_PTR(buf, bt_a2dp_tx_shrink(buf));
    TEST_ASSERT_EQUAL_UINT(0U, s_last_malloc);
    free(buf);
    TEST_ASSERT_NULL(bt_a2dp_tx_shrink(NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_packet_moves_with_header_timestamp_and_data);
    RUN_TEST(test_without_a_gap_it_shrinks_in_place);
    RUN_TEST(test_full_packet_and_null_stay);
    return UNITY_END();
}
