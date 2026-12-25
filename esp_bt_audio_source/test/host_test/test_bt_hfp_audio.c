#include "unity.h"

void test_callback_registration_success_and_failure_are_visible(void);
void test_callback_registration_reentry_is_rejected_until_success_is_published(void);
void test_activation_requires_same_peer_slc_cvsd_and_running_i2s(void);
void test_wrong_peer_event_does_not_disable_active_session(void);
void test_null_zero_odd_oversize_and_capacity_mismatch_are_rejected(void);
void test_inactive_and_deactivated_callbacks_are_rejected(void);
void test_wrong_sync_handle_is_rejected(void);
void test_bad_frame_is_rejected(void);
void test_msbc_route_activates(void);
void test_mismatched_state_and_codec_do_not_activate(void);
void test_msbc_frame_is_decoded_and_pushed_at_16k(void);
void test_msbc_frame_is_found_after_an_unstripped_header_byte(void);
void test_msbc_frame_without_sync_byte_counts_as_bad(void);
void test_msbc_frame_flagged_bad_by_the_stack_is_dropped(void);
void test_msbc_frame_of_wrong_length_is_invalid(void);
void test_cvsd_session_does_not_decode_msbc(void);
void test_codec_change_between_calls_switches_the_route(void);
void test_msbc_find_frame_rules(void);
void test_valid_unaligned_cvsd_frame_is_copied_whole(void);
void test_ring_rejection_counts_exact_frame_and_bytes(void);
void test_stale_generation_is_rejected_by_generation_bound_i2s(void);
void test_callback_timing_tracks_last_max_and_budget(void);
void test_cleanup_refuses_while_full_callback_lifetime_is_active(void);
void test_callback_lifetime_metrics_survive_profile_teardown(void);

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_callback_registration_success_and_failure_are_visible);
    RUN_TEST(test_callback_registration_reentry_is_rejected_until_success_is_published);
    RUN_TEST(test_activation_requires_same_peer_slc_cvsd_and_running_i2s);
    RUN_TEST(test_wrong_peer_event_does_not_disable_active_session);
    RUN_TEST(test_null_zero_odd_oversize_and_capacity_mismatch_are_rejected);
    RUN_TEST(test_inactive_and_deactivated_callbacks_are_rejected);
    RUN_TEST(test_wrong_sync_handle_is_rejected);
    RUN_TEST(test_bad_frame_is_rejected);
    RUN_TEST(test_msbc_route_activates);
    RUN_TEST(test_mismatched_state_and_codec_do_not_activate);
    RUN_TEST(test_msbc_frame_is_decoded_and_pushed_at_16k);
    RUN_TEST(test_msbc_frame_is_found_after_an_unstripped_header_byte);
    RUN_TEST(test_msbc_frame_without_sync_byte_counts_as_bad);
    RUN_TEST(test_msbc_frame_flagged_bad_by_the_stack_is_dropped);
    RUN_TEST(test_msbc_frame_of_wrong_length_is_invalid);
    RUN_TEST(test_cvsd_session_does_not_decode_msbc);
    RUN_TEST(test_codec_change_between_calls_switches_the_route);
    RUN_TEST(test_msbc_find_frame_rules);
    RUN_TEST(test_valid_unaligned_cvsd_frame_is_copied_whole);
    RUN_TEST(test_ring_rejection_counts_exact_frame_and_bytes);
    RUN_TEST(test_stale_generation_is_rejected_by_generation_bound_i2s);
    RUN_TEST(test_callback_timing_tracks_last_max_and_budget);
    RUN_TEST(test_cleanup_refuses_while_full_callback_lifetime_is_active);
    RUN_TEST(test_callback_lifetime_metrics_survive_profile_teardown);
    return UNITY_END();
}
