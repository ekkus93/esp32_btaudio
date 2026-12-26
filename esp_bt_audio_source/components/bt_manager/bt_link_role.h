#ifndef BT_LINK_ROLE_H
#define BT_LINK_ROLE_H

#include <stdbool.h>
#include <stdint.h>

#include "bt_real_stack.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Why a link must stay out of sniff mode. Sniff is allowed again only when
 * no reason is left. */
typedef enum {
    BT_LINK_ACTIVE_FOR_HFP_AUDIO = 1U << 0,
    BT_LINK_ACTIVE_FOR_A2DP_AUDIO = 1U << 1,
} bt_link_active_reason_t;

/* Add (allowed=false) or drop (allowed=true) one reason for keeping the link
 * to remote_bda out of ACL sniff mode. Block it while a SCO/eSCO audio link
 * is open (sniff costs one call packet per sniff interval) and while A2DP is
 * streaming (a sniff request then drops the link); see bt_link_role.c.
 *
 * The reasons are remembered for one ACL: the link policy is changed only
 * when the first reason arrives and when the last one goes. Dropping a reason
 * also covers a profile that disconnects while the ACL stays up. Bluetooth
 * callback task only. */
void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                               bt_link_active_reason_t reason, bool allowed,
                               const char *tag);

/* The ACL to remote_bda came up or went down: what was remembered for the
 * previous link to that address is void, with or without an audio stop
 * event (ESP-IDF 6.1 can drop a streaming link without one). No policy call
 * is made: an ACL that is gone has no policy and a new one starts with the
 * default. An event for any other address changes nothing. */
void bt_link_note_acl_changed(const uint8_t *remote_bda);

#if BT_MANAGER_REAL_STACK
/* Ask for the ACL central role on the link to remote_bda (6-byte address) if
 * this device is currently the peripheral. No-op when already central or when
 * there is no link. tag names the caller in the log line. */
void bt_link_request_central_role(const uint8_t *remote_bda, const char *tag);

/* The one place that touches Bluedroid's link policy (bt_link_role.c). */
void bt_link_policy_set_sniff(const uint8_t *remote_bda, bool allowed);
#else
static inline void bt_link_request_central_role(const uint8_t *remote_bda,
                                                const char *tag)
{
    (void)remote_bda;
    (void)tag;
}
#endif

#ifdef UNIT_TEST
/* Host tests: see the policy calls the real stack would get, and start each
 * test with nothing remembered. */
typedef void (*bt_link_sniff_policy_hook_t)(const uint8_t *remote_bda,
                                            bool allowed);
void bt_link_sniff_set_policy_hook_for_test(bt_link_sniff_policy_hook_t hook);
void bt_link_sniff_reset_for_test(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_LINK_ROLE_H */
