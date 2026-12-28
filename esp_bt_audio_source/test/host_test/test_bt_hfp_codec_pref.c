#include "unity.h"

#include "bt_hfp_codec_pref.h"

static int s_selects;
static bool s_last_msbc;

static void on_select(bool msbc)
{
    s_selects++;
    s_last_msbc = msbc;
}

void setUp(void)
{
    bt_hfp_codec_pref_test_reset();
    bt_hfp_codec_pref_test_set_select_hook(on_select);
    s_selects = 0;
    s_last_msbc = false;
}

void tearDown(void)
{
    bt_hfp_codec_pref_test_reset();
}

/* The stack answers each selection with one codec report. */
static void echo(bool msbc)
{
    bt_hfp_codec_pref_on_stack_codec(msbc);
}

static void test_starts_as_auto_with_nothing_known(void)
{
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_UNKNOWN, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_cvsd_reason());
}

static void test_set_rejects_values_outside_the_enum(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_COUNT));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_hfp_codec_pref_set((bt_hfp_codec_pref_t)-1));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL_INT(0, s_selects);
}

static void test_set_without_a_connection_does_not_call_the_stack(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_CVSD, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL_INT(0, s_selects);
}

static void test_auto_leaves_the_stack_choice_alone(void)
{
    bt_hfp_codec_pref_on_stack_codec(true);
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_YES, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL_INT(0, s_selects);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_on_audio(true, false));
}

static void test_cvsd_preference_overrides_a_peer_that_offers_msbc(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    bt_hfp_codec_pref_on_stack_codec(true);   /* peer's codec list has mSBC */
    TEST_ASSERT_EQUAL_INT(1, s_selects);
    TEST_ASSERT_FALSE(s_last_msbc);
    echo(false);
    /* The echo is not news about the peer and triggers nothing further. */
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_YES, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL_INT(1, s_selects);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_FORCED,
                      bt_hfp_codec_pref_on_audio(true, true));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_FORCED,
                      bt_hfp_codec_pref_last_cvsd_reason());
}

static void test_cvsd_preference_needs_no_call_when_peer_lacks_msbc(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    bt_hfp_codec_pref_on_stack_codec(false);
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_NO, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL_INT(0, s_selects);
}

static void test_change_on_a_live_connection_is_sent_to_the_stack(void)
{
    bt_hfp_codec_pref_on_stack_codec(true);
    bt_hfp_codec_pref_on_link_up();

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(1, s_selects);
    TEST_ASSERT_FALSE(s_last_msbc);
    echo(false);

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL_INT(2, s_selects);
    TEST_ASSERT_TRUE(s_last_msbc);
    echo(true);

    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_YES, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL_INT(2, s_selects);
}

static void test_change_on_a_live_connection_without_msbc_is_not_sent(void)
{
    bt_hfp_codec_pref_on_stack_codec(false);
    bt_hfp_codec_pref_on_link_up();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL_INT(0, s_selects);

    /* Same for a peer that never sent a codec list. */
    bt_hfp_codec_pref_on_link_down();
    bt_hfp_codec_pref_on_link_up();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(0, s_selects);
}

static void test_peer_resending_its_codec_list_reapplies_cvsd(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    bt_hfp_codec_pref_on_stack_codec(true);
    echo(false);
    TEST_ASSERT_EQUAL_INT(1, s_selects);

    bt_hfp_codec_pref_on_stack_codec(true);   /* new list: stack picks mSBC */
    TEST_ASSERT_EQUAL_INT(2, s_selects);
    TEST_ASSERT_FALSE(s_last_msbc);
}

static void test_each_cvsd_reason(void)
{
    /* No codec list at all. */
    bt_hfp_codec_pref_on_link_up();
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION,
                      bt_hfp_codec_pref_on_audio(true, true));

    /* A list without mSBC. */
    bt_hfp_codec_pref_on_stack_codec(false);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_PEER_NO_MSBC,
                      bt_hfp_codec_pref_on_audio(true, true));

    /* A list with mSBC, yet the link came up on CVSD. */
    bt_hfp_codec_pref_on_stack_codec(true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED,
                      bt_hfp_codec_pref_on_audio(true, true));

    /* Forced wins over what the peer offers. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_FORCED,
                      bt_hfp_codec_pref_on_audio(true, true));
}

static void test_reason_clears_when_audio_ends_or_is_wideband(void)
{
    bt_hfp_codec_pref_on_link_up();
    (void)bt_hfp_codec_pref_on_audio(true, true);
    TEST_ASSERT_NOT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                          bt_hfp_codec_pref_last_cvsd_reason());
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_on_audio(false, false));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_cvsd_reason());

    (void)bt_hfp_codec_pref_on_audio(true, true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_on_audio(true, false));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_cvsd_reason());
}

static void test_disconnect_forgets_the_peer_but_keeps_the_preference(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    bt_hfp_codec_pref_on_stack_codec(true);   /* selection left unanswered */
    (void)bt_hfp_codec_pref_on_audio(true, true);
    bt_hfp_codec_pref_on_link_down();

    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_CVSD, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_UNKNOWN, bt_hfp_codec_pref_peer_msbc());
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_cvsd_reason());

    /* The unanswered selection must not swallow the next peer's list. */
    bt_hfp_codec_pref_on_stack_codec(false);
    TEST_ASSERT_EQUAL(BT_HFP_PEER_MSBC_NO, bt_hfp_codec_pref_peer_msbc());
}

static void test_msbc_preference_keeps_msbc_selected(void)
{
    TEST_ASSERT_FALSE(bt_hfp_codec_pref_requires_msbc());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    TEST_ASSERT_TRUE(bt_hfp_codec_pref_requires_msbc());
    bt_hfp_codec_pref_on_stack_codec(true);   /* stack already picked mSBC */
    TEST_ASSERT_EQUAL_INT(0, s_selects);

    /* Coming from forced CVSD on a live link, mSBC is selected again. */
    bt_hfp_codec_pref_on_link_up();
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    echo(false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    TEST_ASSERT_EQUAL_INT(2, s_selects);
    TEST_ASSERT_TRUE(s_last_msbc);
}

static void test_msbc_preference_blocks_start_only_for_a_known_bad_peer(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    /* No connection: the start fails for its own reason. */
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_start_blocker());

    bt_hfp_codec_pref_on_link_up();           /* connected, no codec list */
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION,
                      bt_hfp_codec_pref_start_blocker());
    bt_hfp_codec_pref_on_stack_codec(false);  /* list without mSBC */
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_PEER_NO_MSBC,
                      bt_hfp_codec_pref_start_blocker());
    bt_hfp_codec_pref_on_stack_codec(true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_start_blocker());

    /* The other preferences never block. */
    bt_hfp_codec_pref_on_stack_codec(false);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_start_blocker());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_start_blocker());
}

static void test_msbc_preference_records_why_a_cvsd_call_was_rejected(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    bt_hfp_codec_pref_on_stack_codec(true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED,
                      bt_hfp_codec_pref_on_audio(true, true));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED,
                      bt_hfp_codec_pref_last_reject_reason());

    /* It outlives the audio link it closed... */
    (void)bt_hfp_codec_pref_on_audio(false, false);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_cvsd_reason());
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED,
                      bt_hfp_codec_pref_last_reject_reason());
    /* ...until a wideband call succeeds. */
    (void)bt_hfp_codec_pref_on_audio(true, false);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_reject_reason());

    /* A change of preference or the end of the connection clears it too. */
    (void)bt_hfp_codec_pref_on_audio(true, true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_reject_reason());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    (void)bt_hfp_codec_pref_on_audio(true, true);
    bt_hfp_codec_pref_on_link_down();
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_reject_reason());
}

static void test_other_preferences_never_record_a_rejection(void)
{
    bt_hfp_codec_pref_on_link_up();
    (void)bt_hfp_codec_pref_on_audio(true, true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_reject_reason());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    (void)bt_hfp_codec_pref_on_audio(true, true);
    TEST_ASSERT_EQUAL(BT_HFP_CVSD_REASON_NONE,
                      bt_hfp_codec_pref_last_reject_reason());
}

/* ---- storage ---- */

static esp_err_t s_load_result;
static uint8_t s_load_value;
static esp_err_t s_save_result;
static int s_saves;
static uint8_t s_saved_value;

static esp_err_t fake_load(uint8_t *value)
{
    if (s_load_result == ESP_OK) *value = s_load_value;
    return s_load_result;
}

static esp_err_t fake_save(uint8_t value)
{
    s_saves++;
    s_saved_value = value;
    return s_save_result;
}

static const bt_hfp_codec_pref_storage_t s_fake_storage = {
    .load = fake_load,
    .save = fake_save,
};

static void attach_storage(esp_err_t load_result, uint8_t load_value)
{
    s_load_result = load_result;
    s_load_value = load_value;
    s_save_result = ESP_OK;
    s_saves = 0;
    s_saved_value = 0xFFU;
    bt_hfp_codec_pref_set_storage(&s_fake_storage);
}

static void test_without_storage_nothing_is_loaded_or_saved(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_CVSD, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, bt_hfp_codec_pref_save_result());
}

static void test_stored_preference_is_adopted(void)
{
    attach_storage(ESP_OK, (uint8_t)BT_HFP_CODEC_PREF_MSBC);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_MSBC, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL_INT(0, s_selects);   /* no connection yet */
    TEST_ASSERT_EQUAL_INT(0, s_saves);
}

static void test_nothing_stored_keeps_the_default(void)
{
    attach_storage(ESP_ERR_NOT_FOUND, 0U);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
}

static void test_unusable_stored_value_keeps_the_default(void)
{
    attach_storage(ESP_OK, (uint8_t)BT_HFP_CODEC_PREF_COUNT);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());

    attach_storage(ESP_FAIL, (uint8_t)BT_HFP_CODEC_PREF_CVSD);
    TEST_ASSERT_EQUAL(ESP_FAIL, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
}

static void test_set_stores_the_preference_once(void)
{
    attach_storage(ESP_ERR_NOT_FOUND, 0U);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_load());

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(1, s_saves);
    TEST_ASSERT_EQUAL_UINT8(BT_HFP_CODEC_PREF_CVSD, s_saved_value);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_save_result());

    /* Setting the same value again does not write flash again. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(1, s_saves);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_save_result());

    /* Nothing was stored at first, so even the default is written. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL_INT(2, s_saves);
    TEST_ASSERT_EQUAL_UINT8(BT_HFP_CODEC_PREF_AUTO, s_saved_value);
}

static void test_set_of_the_loaded_value_does_not_write(void)
{
    attach_storage(ESP_OK, (uint8_t)BT_HFP_CODEC_PREF_CVSD);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_load());
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(0, s_saves);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_save_result());
}

static void test_failed_store_still_applies_and_is_retried(void)
{
    attach_storage(ESP_ERR_NOT_FOUND, 0U);
    s_save_result = ESP_ERR_NO_MEM;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_CVSD, bt_hfp_codec_pref_get());
    TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, bt_hfp_codec_pref_save_result());

    s_save_result = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_INT(2, s_saves);
    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_save_result());
}

static void test_rejected_value_is_not_stored(void)
{
    attach_storage(ESP_ERR_NOT_FOUND, 0U);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_COUNT));
    TEST_ASSERT_EQUAL_INT(0, s_saves);
}

static void test_wire_names_are_stable(void)
{
    TEST_ASSERT_EQUAL_STRING("AUTO",
        bt_hfp_codec_pref_wire(BT_HFP_CODEC_PREF_AUTO));
    TEST_ASSERT_EQUAL_STRING("CVSD",
        bt_hfp_codec_pref_wire(BT_HFP_CODEC_PREF_CVSD));
    TEST_ASSERT_EQUAL_STRING("MSBC",
        bt_hfp_codec_pref_wire(BT_HFP_CODEC_PREF_MSBC));
    TEST_ASSERT_NULL(bt_hfp_codec_pref_wire(BT_HFP_CODEC_PREF_COUNT));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN",
        bt_hfp_peer_msbc_wire(BT_HFP_PEER_MSBC_UNKNOWN));
    TEST_ASSERT_EQUAL_STRING("NO", bt_hfp_peer_msbc_wire(BT_HFP_PEER_MSBC_NO));
    TEST_ASSERT_EQUAL_STRING("YES",
        bt_hfp_peer_msbc_wire(BT_HFP_PEER_MSBC_YES));
    TEST_ASSERT_EQUAL_STRING("NONE",
        bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_NONE));
    TEST_ASSERT_EQUAL_STRING("FORCED",
        bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_FORCED));
    TEST_ASSERT_EQUAL_STRING("PEER_NO_CODEC_NEGOTIATION",
        bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION));
    TEST_ASSERT_EQUAL_STRING("PEER_NO_MSBC",
        bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_PEER_NO_MSBC));
    TEST_ASSERT_EQUAL_STRING("MSBC_SETUP_FAILED",
        bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED));
    TEST_ASSERT_NULL(bt_hfp_cvsd_reason_wire(BT_HFP_CVSD_REASON_COUNT));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_starts_as_auto_with_nothing_known);
    RUN_TEST(test_set_rejects_values_outside_the_enum);
    RUN_TEST(test_set_without_a_connection_does_not_call_the_stack);
    RUN_TEST(test_auto_leaves_the_stack_choice_alone);
    RUN_TEST(test_cvsd_preference_overrides_a_peer_that_offers_msbc);
    RUN_TEST(test_cvsd_preference_needs_no_call_when_peer_lacks_msbc);
    RUN_TEST(test_change_on_a_live_connection_is_sent_to_the_stack);
    RUN_TEST(test_change_on_a_live_connection_without_msbc_is_not_sent);
    RUN_TEST(test_peer_resending_its_codec_list_reapplies_cvsd);
    RUN_TEST(test_each_cvsd_reason);
    RUN_TEST(test_reason_clears_when_audio_ends_or_is_wideband);
    RUN_TEST(test_disconnect_forgets_the_peer_but_keeps_the_preference);
    RUN_TEST(test_msbc_preference_keeps_msbc_selected);
    RUN_TEST(test_msbc_preference_blocks_start_only_for_a_known_bad_peer);
    RUN_TEST(test_msbc_preference_records_why_a_cvsd_call_was_rejected);
    RUN_TEST(test_other_preferences_never_record_a_rejection);
    RUN_TEST(test_without_storage_nothing_is_loaded_or_saved);
    RUN_TEST(test_stored_preference_is_adopted);
    RUN_TEST(test_nothing_stored_keeps_the_default);
    RUN_TEST(test_unusable_stored_value_keeps_the_default);
    RUN_TEST(test_set_stores_the_preference_once);
    RUN_TEST(test_set_of_the_loaded_value_does_not_write);
    RUN_TEST(test_failed_store_still_applies_and_is_retried);
    RUN_TEST(test_rejected_value_is_not_stored);
    RUN_TEST(test_wire_names_are_stable);
    return UNITY_END();
}
