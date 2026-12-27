#include "unity.h"

/* Compile the focused RF-03 fault-injection cases into the established control
 * runner without duplicating its large explicit CMake source list. */
#include "test_bt_hfp_audio_control_health_cases.c"

void test_audio_start_requires_slc_and_registered_callback(void);
void test_audio_start_starts_i2s_before_sco_and_waits_for_confirmation(void);
void test_duplicate_audio_start_is_rejected_without_second_request(void);
void test_i2s_start_failure_prevents_sco_request(void);
void test_start_i2s_double_fault_preserves_primary_error(void);
void test_immediate_sco_connect_failure_rolls_back_i2s(void);
void test_confirmed_connected_route_failure_rolls_back_and_disconnects(void);
void test_unsolicited_connected_event_is_rejected_without_fast_route(void);
void test_remote_audio_drop_after_start_degrades_health(void);
void test_expected_local_disconnect_cleans_up_without_degrading_health(void);
void test_expected_local_disconnect_covers_one_disconnect_only(void);
void test_expected_local_disconnect_lapses_when_audio_connects_again(void);
void test_next_successful_call_clears_a_dropped_call_health_flag(void);
void test_failed_next_call_keeps_the_dropped_call_health_flag(void);
void test_successful_call_does_not_clear_another_degraded_reason(void);
void test_audio_stop_handles_connecting_and_connected_states(void);
void test_audio_disconnect_timeout_faults_but_stops_i2s_and_preserves_peer(void);
void test_i2s_stop_timeout_is_quarantined_and_takes_precedence(void);
void test_stop_i2s_double_fault_preserves_primary_error(void);
void test_late_old_connected_event_after_timeout_is_ignored(void);
void test_dispatch_failure_rolls_back_without_lower_request(void);
void test_stop_after_a_start_timeout_recovers_and_the_next_call_works(void);
void test_stop_after_a_disconnect_timeout_recovers(void);
void test_recovery_does_not_depend_on_the_stack_accepting_the_disconnect(void);
void test_late_event_of_the_faulted_attempt_is_stale_after_recovery(void);
void test_quarantined_i2s_is_not_recovered_by_a_stop(void);
void test_msbc_confirmation_completes_the_start(void);
void test_msbc_route_failure_rolls_back_and_disconnects(void);
void test_wrong_peer_event_does_not_complete_operation(void);
void test_profile_stopping_closes_fast_gate_before_control_init(void);

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_audio_start_requires_slc_and_registered_callback);
    RUN_TEST(test_audio_start_starts_i2s_before_sco_and_waits_for_confirmation);
    RUN_TEST(test_duplicate_audio_start_is_rejected_without_second_request);
    RUN_TEST(test_i2s_start_failure_prevents_sco_request);
    RUN_TEST(test_start_i2s_double_fault_preserves_primary_error);
    RUN_TEST(test_immediate_sco_connect_failure_rolls_back_i2s);
    RUN_TEST(test_confirmed_connected_route_failure_rolls_back_and_disconnects);
    RUN_TEST(test_unsolicited_connected_event_is_rejected_without_fast_route);
    RUN_TEST(test_remote_audio_drop_after_start_degrades_health);
    RUN_TEST(test_expected_local_disconnect_cleans_up_without_degrading_health);
    RUN_TEST(test_expected_local_disconnect_covers_one_disconnect_only);
    RUN_TEST(test_expected_local_disconnect_lapses_when_audio_connects_again);
    RUN_TEST(test_next_successful_call_clears_a_dropped_call_health_flag);
    RUN_TEST(test_failed_next_call_keeps_the_dropped_call_health_flag);
    RUN_TEST(test_successful_call_does_not_clear_another_degraded_reason);
    RUN_TEST(test_audio_stop_handles_connecting_and_connected_states);
    RUN_TEST(test_audio_disconnect_timeout_faults_but_stops_i2s_and_preserves_peer);
    RUN_TEST(test_i2s_stop_timeout_is_quarantined_and_takes_precedence);
    RUN_TEST(test_stop_i2s_double_fault_preserves_primary_error);
    RUN_TEST(test_late_old_connected_event_after_timeout_is_ignored);
    RUN_TEST(test_dispatch_failure_rolls_back_without_lower_request);
    RUN_TEST(test_stop_after_a_start_timeout_recovers_and_the_next_call_works);
    RUN_TEST(test_stop_after_a_disconnect_timeout_recovers);
    RUN_TEST(test_recovery_does_not_depend_on_the_stack_accepting_the_disconnect);
    RUN_TEST(test_late_event_of_the_faulted_attempt_is_stale_after_recovery);
    RUN_TEST(test_quarantined_i2s_is_not_recovered_by_a_stop);
    RUN_TEST(test_msbc_confirmation_completes_the_start);
    RUN_TEST(test_msbc_route_failure_rolls_back_and_disconnects);
    RUN_TEST(test_wrong_peer_event_does_not_complete_operation);
    RUN_TEST(test_profile_stopping_closes_fast_gate_before_control_init);
    RUN_TEST(test_health_report_failure_after_i2s_start_failure_is_visible);
    RUN_TEST(test_health_report_failure_after_i2s_stop_failure_is_visible);
    RUN_TEST(test_health_report_failure_after_connect_event_timeout_is_visible);
    RUN_TEST(test_health_report_failure_after_disconnect_event_timeout_is_visible);
    RUN_TEST(test_health_report_failure_during_rollback_is_visible);
    RUN_TEST(test_health_report_failure_during_remote_cleanup_is_visible);
    return UNITY_END();
}
