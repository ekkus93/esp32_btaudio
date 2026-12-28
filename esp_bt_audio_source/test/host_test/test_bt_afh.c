/* Bluetooth channel map (AFH): map helpers, the Wi-Fi to map rule, and when a
 * map is handed to the controller. */
#include <string.h>

#include "unity.h"

#include "bt_afh.h"

static unsigned s_applies;
static uint8_t s_last_map[BT_AFH_MAP_BYTES];
static esp_err_t s_apply_result;

static void (*s_during_apply)(void);
static unsigned s_accepted;

/* The controller: s_last_map is the map it last accepted. A call is counted
 * when it is made; what s_during_apply does happens while the call is in the
 * controller, before it takes effect. */
static esp_err_t apply_spy(const uint8_t map[BT_AFH_MAP_BYTES])
{
    s_applies++;
    const esp_err_t result = s_apply_result;
    if (s_during_apply != NULL) {
        void (*const fn)(void) = s_during_apply;
        s_during_apply = NULL;
        fn();
    }
    if (result == ESP_OK) {
        memcpy(s_last_map, map, sizeof(s_last_map));
        s_accepted++;
    }
    return result;
}

void setUp(void)
{
    bt_afh_reset_for_test();
    bt_afh_set_apply_hook_for_test(apply_spy);
    s_applies = 0U;
    s_accepted = 0U;
    s_during_apply = NULL;
    s_apply_result = ESP_OK;
    memset(s_last_map, 0, sizeof(s_last_map));
}

void tearDown(void)
{
    bt_afh_set_apply_hook_for_test(NULL);
}

static bool open_in(const uint8_t map[BT_AFH_MAP_BYTES], unsigned ch)
{
    return (map[ch / 8U] & (uint8_t)(1U << (ch % 8U))) != 0U;
}

static void wifi(uint8_t strength[BT_AFH_WIFI_CHANNELS])
{
    memset(strength, 0, BT_AFH_WIFI_CHANNELS);
}

/* ---- map helpers ---- */

static void test_all_channels_is_79_and_valid(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    bt_afh_map_all(map);
    TEST_ASSERT_EQUAL_UINT(79U, bt_afh_count(map));
    TEST_ASSERT_TRUE(bt_afh_map_valid(map));
    TEST_ASSERT_EQUAL_HEX8(0x7f, map[9]);
}

static void test_map_text_round_trip_channel_0_is_bit_0_of_byte_0(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    TEST_ASSERT_TRUE(bt_afh_map_parse("0100000000000000ff7F", map));
    TEST_ASSERT_TRUE(open_in(map, 0U));
    TEST_ASSERT_FALSE(open_in(map, 1U));
    TEST_ASSERT_TRUE(open_in(map, 64U));
    TEST_ASSERT_TRUE(open_in(map, 78U));
    char text[21];
    bt_afh_map_format(map, text);
    TEST_ASSERT_EQUAL_STRING("0100000000000000FF7F", text);
}

static void test_map_text_rejects_wrong_length_and_non_hex(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    memset(map, 0xAA, sizeof(map));
    TEST_ASSERT_FALSE(bt_afh_map_parse(NULL, map));
    TEST_ASSERT_FALSE(bt_afh_map_parse("", map));
    TEST_ASSERT_FALSE(bt_afh_map_parse("FFFFFFFFFFFFFFFFFF7", map));
    TEST_ASSERT_FALSE(bt_afh_map_parse("FFFFFFFFFFFFFFFFFF7F0", map));
    TEST_ASSERT_FALSE(bt_afh_map_parse("FFFFFFFFFFFFFFFFFFG0", map));
    TEST_ASSERT_EQUAL_HEX8(0xAA, map[0]);   /* untouched on failure */
}

static void test_map_needs_24_channels_and_no_bit_79(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    TEST_ASSERT_TRUE(bt_afh_map_parse("FFFFFF00000000000000", map));  /* 24 */
    TEST_ASSERT_TRUE(bt_afh_map_valid(map));
    TEST_ASSERT_TRUE(bt_afh_map_parse("FFFF7F00000000000000", map));  /* 23 */
    TEST_ASSERT_FALSE(bt_afh_map_valid(map));
    TEST_ASSERT_TRUE(bt_afh_map_parse("FFFFFFFFFFFFFFFFFFFF", map));
    TEST_ASSERT_FALSE(bt_afh_map_valid(map));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_afh_set_map(map));
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);
}

static void test_wifi_text_is_13_bytes_each_at_most_100(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    TEST_ASSERT_TRUE(bt_afh_wifi_parse("3C000000002D0000000000001E", strength));
    TEST_ASSERT_EQUAL_UINT8(60U, strength[0]);
    TEST_ASSERT_EQUAL_UINT8(45U, strength[5]);
    TEST_ASSERT_EQUAL_UINT8(30U, strength[12]);
    TEST_ASSERT_FALSE(bt_afh_wifi_parse("65000000000000000000000000", strength));
    TEST_ASSERT_FALSE(bt_afh_wifi_parse("3C00", strength));
    TEST_ASSERT_FALSE(bt_afh_wifi_parse(NULL, strength));
}

/* ---- Wi-Fi to map ---- */

static void test_no_wifi_leaves_every_channel_open(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    uint8_t map[BT_AFH_MAP_BYTES];
    wifi(strength);
    bt_afh_map_from_wifi(strength, map);
    TEST_ASSERT_EQUAL_UINT(79U, bt_afh_count(map));
}

static void test_one_network_closes_the_22_mhz_under_it(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    uint8_t map[BT_AFH_MAP_BYTES];
    wifi(strength);
    strength[5] = 60U;                /* channel 6: 2437 MHz, BT 24..46 */
    bt_afh_map_from_wifi(strength, map);
    TEST_ASSERT_TRUE(open_in(map, 23U));
    TEST_ASSERT_FALSE(open_in(map, 24U));
    TEST_ASSERT_FALSE(open_in(map, 35U));
    TEST_ASSERT_FALSE(open_in(map, 46U));
    TEST_ASSERT_TRUE(open_in(map, 47U));
    TEST_ASSERT_EQUAL_UINT(79U - 23U, bt_afh_count(map));
}

static void test_a_network_too_weak_to_matter_closes_nothing(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    uint8_t map[BT_AFH_MAP_BYTES];
    wifi(strength);
    strength[0] = (uint8_t)(BT_AFH_WIFI_IGNORE_BELOW - 1U);
    bt_afh_map_from_wifi(strength, map);
    TEST_ASSERT_EQUAL_UINT(79U, bt_afh_count(map));
}

/* The room this was written in: strong networks on 1, 6, 9 and 11. Only
 * BT 22, 23 and 72..78 are clear, so 15 more are reopened: the edges of the
 * weakest network first. */
static void test_crowded_band_keeps_24_channels_the_least_disturbed(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    uint8_t map[BT_AFH_MAP_BYTES];
    wifi(strength);
    strength[0] = 77U;    /* ch 1:  BT 0..21  */
    strength[5] = 95U;    /* ch 6:  BT 24..46 */
    strength[8] = 100U;   /* ch 9:  BT 39..61 */
    strength[10] = 40U;   /* ch 11: BT 49..71 */
    bt_afh_map_from_wifi(strength, map);
    TEST_ASSERT_EQUAL_UINT(BT_AFH_MIN_CHANNELS, bt_afh_count(map));
    TEST_ASSERT_TRUE(bt_afh_map_valid(map));
    for (unsigned ch = 72U; ch <= 78U; ++ch) TEST_ASSERT_TRUE(open_in(map, ch));
    TEST_ASSERT_TRUE(open_in(map, 22U));
    TEST_ASSERT_TRUE(open_in(map, 23U));
    /* Reopened: under the weak network only, its edge (70, 71) first. */
    TEST_ASSERT_TRUE(open_in(map, 70U));
    TEST_ASSERT_TRUE(open_in(map, 71U));
    TEST_ASSERT_TRUE(open_in(map, 62U));
    /* Under the strong ones nothing is reopened. */
    TEST_ASSERT_FALSE(open_in(map, 10U));
    TEST_ASSERT_FALSE(open_in(map, 35U));
    TEST_ASSERT_FALSE(open_in(map, 52U));
}

static void test_same_report_gives_the_same_map(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    uint8_t a[BT_AFH_MAP_BYTES];
    uint8_t b[BT_AFH_MAP_BYTES];
    for (unsigned i = 0U; i < BT_AFH_WIFI_CHANNELS; ++i) strength[i] = 50U;
    bt_afh_map_from_wifi(strength, a);
    bt_afh_map_from_wifi(strength, b);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, BT_AFH_MAP_BYTES);
    TEST_ASSERT_EQUAL_UINT(BT_AFH_MIN_CHANNELS, bt_afh_count(a));
}

/* ---- handing the map over ---- */

static void test_status_starts_with_all_channels_and_nothing_applied(void)
{
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(BT_AFH_SOURCE_DEFAULT, status.source);
    TEST_ASSERT_EQUAL_UINT(79U, status.channels);
    TEST_ASSERT_FALSE(status.pending);
    TEST_ASSERT_EQUAL_UINT32(0U, status.applied);
    /* Asking for the default again tells the controller nothing new. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_default());
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);
}

static void test_a_map_is_handed_over_once_and_a_repeat_is_not(void)
{
    uint8_t strength[BT_AFH_WIFI_CHANNELS];
    wifi(strength);
    strength[5] = 60U;
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_from_wifi(strength));
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
    TEST_ASSERT_FALSE(open_in(s_last_map, 35U));
    /* The S3 reports every minute; the same answer is not sent again. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_from_wifi(strength));
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);

    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(BT_AFH_SOURCE_WIFI, status.source);
    TEST_ASSERT_EQUAL_UINT(56U, status.channels);
    TEST_ASSERT_EQUAL_UINT32(1U, status.applied);

    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_default());
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    TEST_ASSERT_EQUAL_UINT(79U, bt_afh_count(s_last_map));
}

static void test_a_map_asked_for_during_a_call_waits_for_its_end(void)
{
    uint8_t first[BT_AFH_MAP_BYTES];
    uint8_t second[BT_AFH_MAP_BYTES];
    TEST_ASSERT_TRUE(bt_afh_map_parse("FFFFFF00000000000000", first));
    TEST_ASSERT_TRUE(bt_afh_map_parse("000000000000FFFFFF7F", second));

    bt_afh_note_call_active(true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(first));
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(second));   /* the newer wins */
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);

    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_TRUE(status.pending);
    TEST_ASSERT_EQUAL_UINT32(1U, status.deferred);

    bt_afh_note_call_active(false);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(second, s_last_map, BT_AFH_MAP_BYTES);
    bt_afh_get_status(&status);
    TEST_ASSERT_FALSE(status.pending);
    TEST_ASSERT_EQUAL_UINT32(1U, status.applied);

    /* A call end with nothing waiting hands nothing over. */
    bt_afh_note_call_active(true);
    bt_afh_note_call_active(false);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
}

static void test_a_refused_map_is_tried_again_when_asked_again(void)
{
    uint8_t map[BT_AFH_MAP_BYTES];
    TEST_ASSERT_TRUE(bt_afh_map_parse("FFFFFF00000000000000", map));
    s_apply_result = ESP_ERR_INVALID_STATE;     /* stack not up yet */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bt_afh_set_map(map));
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, status.last_result);
    TEST_ASSERT_EQUAL_UINT32(0U, status.applied);

    s_apply_result = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(map));
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL_UINT32(1U, status.applied);
}

/* ---- PR #5 audit, F9: overlapping requests ---- */

#define MAP_71 "FFFFFFFFFFFFFFFF7F00"      /* channels 0..70 */
#define MAP_OTHER "000000FFFFFFFFFFFF7F"   /* channels 24..78 */

static uint8_t s_map71[BT_AFH_MAP_BYTES];
static uint8_t s_other[BT_AFH_MAP_BYTES];
static uint8_t s_all[BT_AFH_MAP_BYTES];
static esp_err_t s_results_during[3];

static void maps(void)
{
    TEST_ASSERT_TRUE(bt_afh_map_parse(MAP_71, s_map71));
    TEST_ASSERT_TRUE(bt_afh_map_parse(MAP_OTHER, s_other));
    bt_afh_map_all(s_all);
    TEST_ASSERT_EQUAL_UINT(71U, bt_afh_count(s_map71));
    s_results_during[0] = s_results_during[1] = s_results_during[2] = ESP_FAIL;
}

/* What the controller has is what the status says is wanted, and nothing
 * is waiting. */
static void assert_settled_on(const uint8_t map[BT_AFH_MAP_BYTES])
{
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(map, status.map, BT_AFH_MAP_BYTES);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(status.map, s_last_map, BT_AFH_MAP_BYTES);
    TEST_ASSERT_EQUAL_UINT(bt_afh_count(map), status.channels);
    TEST_ASSERT_FALSE(status.pending);
    TEST_ASSERT_EQUAL(ESP_OK, status.last_result);
    TEST_ASSERT_EQUAL_UINT32(s_accepted, status.applied);
}

static void default_is_asked_for_twice(void)
{
    s_results_during[0] = bt_afh_set_default();
    s_results_during[1] = bt_afh_set_default();
}

static void test_f9_default_asked_for_during_the_call_end_hand_over_wins(void)
{
    maps();
    bt_afh_note_call_active(true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);

    /* The call ends and the map that waited goes to the controller. While
     * it is there, the default is asked for, twice. */
    s_during_apply = default_is_asked_for_twice;
    bt_afh_note_call_active(false);

    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[0]);
    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[1]);
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);       /* the 71, then the default */
    assert_settled_on(s_all);
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(BT_AFH_SOURCE_DEFAULT, status.source);

    /* Asked for once more: the controller has it. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_default());
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
}

static void a_call_starts_and_another_map_is_asked_for(void)
{
    bt_afh_note_call_active(true);
    s_results_during[0] = bt_afh_set_map(s_other);
}

static void test_f9_a_call_starting_during_a_hand_over_defers_the_newer_map(void)
{
    maps();
    s_during_apply = a_call_starts_and_another_map_is_asked_for;
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));

    /* The first map was already with the controller; the newer one is not
     * handed over during the call. */
    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[0]);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(s_map71, s_last_map, BT_AFH_MAP_BYTES);
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(s_other, status.map, BT_AFH_MAP_BYTES);
    TEST_ASSERT_TRUE(status.pending);
    TEST_ASSERT_EQUAL_UINT32(1U, status.deferred);
    TEST_ASSERT_EQUAL_UINT32(1U, status.applied);

    /* The same map again while it waits: still one deferral, no call. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_other));
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL_UINT32(1U, status.deferred);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);

    bt_afh_note_call_active(false);
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    assert_settled_on(s_other);
}

static uint8_t s_wifi_report[BT_AFH_WIFI_CHANNELS];

static void a_wifi_report_arrives(void)
{
    s_results_during[0] = bt_afh_set_from_wifi(s_wifi_report);
}

static void test_f9_a_newer_wifi_report_during_a_hand_over_wins(void)
{
    maps();
    wifi(s_wifi_report);
    s_wifi_report[5] = 60U;
    uint8_t from_wifi[BT_AFH_MAP_BYTES];
    bt_afh_map_from_wifi(s_wifi_report, from_wifi);

    s_during_apply = a_wifi_report_arrives;
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));
    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[0]);
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    assert_settled_on(from_wifi);
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(BT_AFH_SOURCE_WIFI, status.source);
}

static void the_same_map_is_asked_for_again(void)
{
    s_results_during[0] = bt_afh_set_map(s_map71);
}

static void test_f9_the_same_map_during_its_own_hand_over_is_not_sent_twice(void)
{
    maps();
    s_during_apply = the_same_map_is_asked_for_again;
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));
    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[0]);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
    assert_settled_on(s_map71);
}

static void test_f9_a_map_wanted_and_dropped_again_during_a_call_sends_nothing(void)
{
    maps();
    bt_afh_note_call_active(true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_default());   /* what the controller has */
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_FALSE(status.pending);
    bt_afh_note_call_active(false);
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);
}

static void test_f9_a_refused_map_stays_wanted_and_the_call_end_tries_again(void)
{
    maps();
    s_apply_result = ESP_ERR_INVALID_STATE;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bt_afh_set_map(s_map71));
    bt_afh_status_t status;
    bt_afh_get_status(&status);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, status.last_result);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(s_map71, status.map, BT_AFH_MAP_BYTES);
    TEST_ASSERT_FALSE(status.pending);
    TEST_ASSERT_EQUAL_UINT32(0U, status.applied);
    TEST_ASSERT_EQUAL_UINT(0U, s_accepted);

    /* A call comes and goes: its end is an occasion to try again. */
    s_apply_result = ESP_OK;
    bt_afh_note_call_active(true);
    TEST_ASSERT_EQUAL_UINT(1U, s_applies);
    bt_afh_note_call_active(false);
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    assert_settled_on(s_map71);
}

static void the_default_is_asked_for_and_the_controller_recovers(void)
{
    s_results_during[0] = bt_afh_set_map(s_other);
    s_apply_result = ESP_OK;
}

static void test_f9_a_refusal_of_a_superseded_map_does_not_hold_up_the_newer(void)
{
    maps();
    s_apply_result = ESP_FAIL;      /* the hand-over of the 71 is refused... */
    s_during_apply = the_default_is_asked_for_and_the_controller_recovers;
    /* ...but by then another map is the wanted one. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_afh_set_map(s_map71));
    TEST_ASSERT_EQUAL(ESP_OK, s_results_during[0]);
    TEST_ASSERT_EQUAL_UINT(2U, s_applies);
    TEST_ASSERT_EQUAL_UINT(1U, s_accepted);
    assert_settled_on(s_other);
}

static void test_null_arguments_are_refused(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_afh_set_map(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_afh_set_from_wifi(NULL));
    bt_afh_get_status(NULL);
    TEST_ASSERT_EQUAL_UINT(0U, s_applies);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_all_channels_is_79_and_valid);
    RUN_TEST(test_map_text_round_trip_channel_0_is_bit_0_of_byte_0);
    RUN_TEST(test_map_text_rejects_wrong_length_and_non_hex);
    RUN_TEST(test_map_needs_24_channels_and_no_bit_79);
    RUN_TEST(test_wifi_text_is_13_bytes_each_at_most_100);
    RUN_TEST(test_no_wifi_leaves_every_channel_open);
    RUN_TEST(test_one_network_closes_the_22_mhz_under_it);
    RUN_TEST(test_a_network_too_weak_to_matter_closes_nothing);
    RUN_TEST(test_crowded_band_keeps_24_channels_the_least_disturbed);
    RUN_TEST(test_same_report_gives_the_same_map);
    RUN_TEST(test_status_starts_with_all_channels_and_nothing_applied);
    RUN_TEST(test_a_map_is_handed_over_once_and_a_repeat_is_not);
    RUN_TEST(test_a_map_asked_for_during_a_call_waits_for_its_end);
    RUN_TEST(test_a_refused_map_is_tried_again_when_asked_again);
    RUN_TEST(test_f9_default_asked_for_during_the_call_end_hand_over_wins);
    RUN_TEST(test_f9_a_call_starting_during_a_hand_over_defers_the_newer_map);
    RUN_TEST(test_f9_a_newer_wifi_report_during_a_hand_over_wins);
    RUN_TEST(test_f9_the_same_map_during_its_own_hand_over_is_not_sent_twice);
    RUN_TEST(test_f9_a_map_wanted_and_dropped_again_during_a_call_sends_nothing);
    RUN_TEST(test_f9_a_refused_map_stays_wanted_and_the_call_end_tries_again);
    RUN_TEST(test_f9_a_refusal_of_a_superseded_map_does_not_hold_up_the_newer);
    RUN_TEST(test_null_arguments_are_refused);
    return UNITY_END();
}
