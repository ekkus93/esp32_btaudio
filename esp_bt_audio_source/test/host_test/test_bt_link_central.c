/* Central-role requests (bt_link_central.c): a peer that leaves the request
 * unanswered until the link is lost costs itself the link every time, so it
 * is not asked again. A peer that answers, yes or no, is. */
#include <stdint.h>

#include "unity.h"
#include "bt_link_role.h"

static const uint8_t HEADSET[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

#define HCI_OK 0x00U
#define HCI_ROLE_SWITCH_NOT_ALLOWED 0x21U
#define HCI_NO_CONNECTION 0x02U
#define LMP_TIMEOUT_MS 30600U

void setUp(void) { bt_link_central_reset_for_test(); }
void tearDown(void) {}

static void test_unknown_peer_may_be_asked(void)
{
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(HEADSET));
    TEST_ASSERT_FALSE(bt_link_central_may_request(NULL));
}

static void test_no_second_request_while_one_is_open(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    TEST_ASSERT_FALSE(bt_link_central_may_request(HEADSET));
    TEST_ASSERT_FALSE(bt_link_central_may_request(OTHER));
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(HEADSET));
}

static void test_accepted_request_leaves_peer_askable(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_result(HCI_OK, 1400U);
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
    /* The link ending later says nothing about the request. */
    bt_link_central_note_acl_down(HEADSET, 90000U);
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
}

static void test_quick_refusal_leaves_peer_askable(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_result(HCI_ROLE_SWITCH_NOT_ALLOWED, 1300U);
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
}

static void test_link_lost_with_request_unanswered_blocks_peer(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_acl_down(HEADSET, 1000U + LMP_TIMEOUT_MS);
    TEST_ASSERT_TRUE(bt_link_central_is_blocked(HEADSET));
    TEST_ASSERT_FALSE(bt_link_central_may_request(HEADSET));
    TEST_ASSERT_TRUE(bt_link_central_may_request(OTHER));
}

/* The stack reports the dead request as a failure when the link goes; that
 * may be seen before the ACL event. */
static void test_late_failure_result_blocks_peer(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_result(HCI_NO_CONNECTION, 1000U + LMP_TIMEOUT_MS);
    TEST_ASSERT_FALSE(bt_link_central_may_request(HEADSET));
    TEST_ASSERT_TRUE(bt_link_central_is_blocked(HEADSET));
    bt_link_central_note_acl_down(HEADSET, 1050U + LMP_TIMEOUT_MS);
    TEST_ASSERT_TRUE(bt_link_central_may_request(OTHER));
}

/* A link that ends soon after the request (user switched it off, out of
 * range) is no verdict on the peer. */
static void test_link_lost_early_does_not_block(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_acl_down(HEADSET, 1000U + BT_LINK_CENTRAL_UNANSWERED_MS - 1U);
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(HEADSET));
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
}

static void test_other_link_going_down_changes_nothing(void)
{
    bt_link_central_note_requested(HEADSET, 1000U);
    bt_link_central_note_acl_down(OTHER, 1000U + LMP_TIMEOUT_MS);
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(HEADSET));
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(OTHER));
    TEST_ASSERT_FALSE(bt_link_central_may_request(OTHER));   /* still open */
}

static void test_result_without_request_is_ignored(void)
{
    bt_link_central_note_result(HCI_NO_CONNECTION, 99000U);
    TEST_ASSERT_TRUE(bt_link_central_may_request(HEADSET));
    bt_link_central_note_requested(HEADSET, 100000U);
    /* The stale result must not close the new request. */
    TEST_ASSERT_FALSE(bt_link_central_may_request(HEADSET));
}

static void test_time_past_32_bits(void)
{
    const uint64_t t0 = 0x100000000ULL - 5000U;   /* 49.7 days, wraps */
    bt_link_central_note_requested(HEADSET, t0);
    bt_link_central_note_result(HCI_NO_CONNECTION, t0 + LMP_TIMEOUT_MS);
    TEST_ASSERT_TRUE(bt_link_central_is_blocked(HEADSET));
}

static void test_oldest_blocked_peer_is_forgotten_first(void)
{
    uint8_t peer[6] = {0x02, 0, 0, 0, 0, 0};
    for (uint8_t i = 0U; i < 5U; i++) {
        peer[5] = i;
        bt_link_central_note_requested(peer, 1000U);
        bt_link_central_note_acl_down(peer, 1000U + LMP_TIMEOUT_MS);
    }
    peer[5] = 0U;
    TEST_ASSERT_FALSE(bt_link_central_is_blocked(peer));
    for (uint8_t i = 1U; i < 5U; i++) {
        peer[5] = i;
        TEST_ASSERT_TRUE(bt_link_central_is_blocked(peer));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_unknown_peer_may_be_asked);
    RUN_TEST(test_no_second_request_while_one_is_open);
    RUN_TEST(test_accepted_request_leaves_peer_askable);
    RUN_TEST(test_quick_refusal_leaves_peer_askable);
    RUN_TEST(test_link_lost_with_request_unanswered_blocks_peer);
    RUN_TEST(test_late_failure_result_blocks_peer);
    RUN_TEST(test_link_lost_early_does_not_block);
    RUN_TEST(test_other_link_going_down_changes_nothing);
    RUN_TEST(test_result_without_request_is_ignored);
    RUN_TEST(test_time_past_32_bits);
    RUN_TEST(test_oldest_blocked_peer_is_forgotten_first);
    return UNITY_END();
}
