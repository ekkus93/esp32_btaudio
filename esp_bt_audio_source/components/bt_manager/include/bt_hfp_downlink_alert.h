#ifndef BT_HFP_DOWNLINK_ALERT_H
#define BT_HFP_DOWNLINK_ALERT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_HFP_DOWNLINK_UNDERRUN_TEXT "HFP downlink underrun"

/* Carry a change of the downlink underrun alert into the duplex session's
 * health. No Bluetooth stack calls, so host tests run the same code.
 *
 * raised: the session goes DEGRADED, but only from OK: a degraded or faulted
 * session keeps the reason it already has. Cleared: the session goes back to
 * OK only if this alert is what degraded it and nothing has replaced the
 * reason since. An alert for a generation that is no longer the session's is
 * dropped.
 *
 * *owned is the caller's memory of whether its alert set the health; keep one
 * per sender and pass the same one every time. */
void bt_hfp_downlink_alert_report(bool raised, uint32_t generation,
                                  bool *owned);

#ifdef UNIT_TEST
/* Runs once, at the next report, after the report is decided on and before
 * the health is changed: another task reporting at that moment. */
void bt_hfp_downlink_alert_set_before_change_hook_for_test(void (*hook)(void));
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_HFP_DOWNLINK_ALERT_H */
