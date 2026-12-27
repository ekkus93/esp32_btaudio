/* ACL handles by peer (bt_link_acl.c): the handle noted when a link comes up
 * is what lets a link the stack forgot be dropped in the controller. */
#include <stdint.h>

#include "unity.h"
#include "bt_link_role.h"

static const uint8_t HEADSET[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
static const uint8_t OTHER[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

void setUp(void) { bt_link_acl_reset_for_test(); }
void tearDown(void) {}

static void test_nothing_noted_nothing_taken(void)
{
    uint16_t handle = 0x123;
    TEST_ASSERT_FALSE(bt_link_acl_take_handle(HEADSET, &handle));
    TEST_ASSERT_EQUAL_HEX16(0x123, handle);
    TEST_ASSERT_FALSE(bt_link_acl_take_handle(NULL, &handle));
}

static void test_handle_is_taken_once(void)
{
    uint16_t handle = 0;
    bt_link_acl_note_up(HEADSET, 0x80);
    TEST_ASSERT_TRUE(bt_link_acl_take_handle(HEADSET, &handle));
    TEST_ASSERT_EQUAL_HEX16(0x80, handle);
    TEST_ASSERT_FALSE(bt_link_acl_take_handle(HEADSET, &handle));
}

static void test_reported_disconnect_forgets_the_handle(void)
{
    bt_link_acl_note_up(HEADSET, 0x80);
    bt_link_acl_note_down(HEADSET);
    TEST_ASSERT_FALSE(bt_link_acl_take_handle(HEADSET, NULL));
}

static void test_peers_are_kept_apart(void)
{
    uint16_t handle = 0;
    bt_link_acl_note_up(HEADSET, 0x80);
    bt_link_acl_note_up(OTHER, 0x81);
    bt_link_acl_note_down(OTHER);
    TEST_ASSERT_TRUE(bt_link_acl_take_handle(HEADSET, &handle));
    TEST_ASSERT_EQUAL_HEX16(0x80, handle);
}

static void test_new_link_replaces_the_old_handle(void)
{
    uint16_t handle = 0;
    bt_link_acl_note_up(HEADSET, 0x80);
    bt_link_acl_note_up(HEADSET, 0x81);
    TEST_ASSERT_TRUE(bt_link_acl_take_handle(HEADSET, &handle));
    TEST_ASSERT_EQUAL_HEX16(0x81, handle);
    TEST_ASSERT_FALSE(bt_link_acl_take_handle(HEADSET, NULL));
}

static void test_full_table_still_notes_the_newest(void)
{
    uint16_t handle = 0;
    for (uint8_t i = 0; i < 6U; i++) {
        const uint8_t peer[6] = {i, 1, 2, 3, 4, 5};
        bt_link_acl_note_up(peer, (uint16_t)(0x80U + i));
    }
    const uint8_t newest[6] = {5, 1, 2, 3, 4, 5};
    TEST_ASSERT_TRUE(bt_link_acl_take_handle(newest, &handle));
    TEST_ASSERT_EQUAL_HEX16(0x85, handle);
}

/* Central only for a lone incoming link: the switch kills a link that joins
 * another one or meets a page. */
void test_accept_role(void)
{
    const uint8_t central = BT_LINK_ACCEPT_CENTRAL;
    const uint8_t peripheral = BT_LINK_ACCEPT_PERIPHERAL;
    TEST_ASSERT_EQUAL_UINT8(central, bt_link_accept_role(true, 0U, false));
    TEST_ASSERT_EQUAL_UINT8(peripheral, bt_link_accept_role(true, 1U, false));
    TEST_ASSERT_EQUAL_UINT8(peripheral, bt_link_accept_role(true, 0U, true));
    TEST_ASSERT_EQUAL_UINT8(peripheral, bt_link_accept_role(true, 1U, true));
    /* A peer known to lack role switch. */
    TEST_ASSERT_EQUAL_UINT8(peripheral,
                            bt_link_accept_role(false, 0U, false));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_noted_nothing_taken);
    RUN_TEST(test_handle_is_taken_once);
    RUN_TEST(test_reported_disconnect_forgets_the_handle);
    RUN_TEST(test_peers_are_kept_apart);
    RUN_TEST(test_new_link_replaces_the_old_handle);
    RUN_TEST(test_full_table_still_notes_the_newest);
    RUN_TEST(test_accept_role);
    return UNITY_END();
}
