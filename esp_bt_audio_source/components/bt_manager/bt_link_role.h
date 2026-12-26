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

#if BT_MANAGER_REAL_STACK
/* Ask for the ACL central role on the link to remote_bda (6-byte address) if
 * this device is currently the peripheral. No-op when already central or when
 * there is no link. tag names the caller in the log line. */
void bt_link_request_central_role(const uint8_t *remote_bda, const char *tag);

/* Add (allowed=false) or drop (allowed=true) one reason for keeping the link
 * to remote_bda out of ACL sniff mode. Block it while a SCO/eSCO audio link
 * is open (sniff costs one call packet per sniff interval) and while A2DP is
 * streaming (a sniff request then drops the link); see bt_link_role.c. */
void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                               bt_link_active_reason_t reason, bool allowed,
                               const char *tag);
#else
static inline void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                                             bt_link_active_reason_t reason,
                                             bool allowed, const char *tag)
{
    (void)remote_bda;
    (void)reason;
    (void)allowed;
    (void)tag;
}

static inline void bt_link_request_central_role(const uint8_t *remote_bda,
                                                const char *tag)
{
    (void)remote_bda;
    (void)tag;
}
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_LINK_ROLE_H */
