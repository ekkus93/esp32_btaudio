#include "unity.h"

void test_hfp_profile_init_requires_callback_confirmation(void);
void test_hfp_callback_registration_failure_is_visible(void);
void test_hfp_audio_callback_registration_failure_is_visible(void);
void test_hfp_audio_control_initializes_after_callback_registration(void);
void test_hfp_audio_control_initialization_failure_is_visible(void);
void test_hfp_init_request_failure_is_visible(void);
void test_hfp_init_callback_failure_is_visible(void);
void test_hfp_init_timeout_does_not_claim_ready(void);
void test_hfp_repeated_init_is_rejected(void);
void test_hfp_profile_deinit_requires_callback_confirmation(void);
void test_hfp_deinit_request_failure_is_visible(void);
void test_hfp_audio_cleanup_failure_preserves_callback_owned_state(void);
void test_hfp_events_update_authoritative_same_peer_state(void);
void test_hfp_wrong_peer_and_response_failures_are_visible(void);
void test_hfp_invalid_and_unhandled_events_are_counted(void);
void test_hfp_link_reported_before_the_session_is_taken_over(void);
void test_hfp_link_up_before_the_session_is_taken_over(void);
void test_hfp_resync_ignores_a_link_that_has_ended(void);

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hfp_profile_init_requires_callback_confirmation);
    RUN_TEST(test_hfp_callback_registration_failure_is_visible);
    RUN_TEST(test_hfp_audio_callback_registration_failure_is_visible);
    RUN_TEST(test_hfp_audio_control_initializes_after_callback_registration);
    RUN_TEST(test_hfp_audio_control_initialization_failure_is_visible);
    RUN_TEST(test_hfp_init_request_failure_is_visible);
    RUN_TEST(test_hfp_init_callback_failure_is_visible);
    RUN_TEST(test_hfp_init_timeout_does_not_claim_ready);
    RUN_TEST(test_hfp_repeated_init_is_rejected);
    RUN_TEST(test_hfp_profile_deinit_requires_callback_confirmation);
    RUN_TEST(test_hfp_deinit_request_failure_is_visible);
    RUN_TEST(test_hfp_audio_cleanup_failure_preserves_callback_owned_state);
    RUN_TEST(test_hfp_events_update_authoritative_same_peer_state);
    RUN_TEST(test_hfp_wrong_peer_and_response_failures_are_visible);
    RUN_TEST(test_hfp_invalid_and_unhandled_events_are_counted);
    RUN_TEST(test_hfp_link_reported_before_the_session_is_taken_over);
    RUN_TEST(test_hfp_link_up_before_the_session_is_taken_over);
    RUN_TEST(test_hfp_resync_ignores_a_link_that_has_ended);
    return UNITY_END();
}
