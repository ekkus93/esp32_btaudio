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
    /* Set by bt_link_note_profile() only: no profile is left on the link. */
    BT_LINK_ACTIVE_UNTIL_CLOSED = 1U << 2,
} bt_link_active_reason_t;

/* The profiles this firmware opens on a link. */
typedef enum {
    BT_LINK_PROFILE_A2DP = 1U << 0,
    BT_LINK_PROFILE_HFP = 1U << 1,
} bt_link_profile_t;

/* Tell the sniff tracking that a profile to remote_bda opened or closed.
 *
 * When the last profile closes, the link is woken and kept out of sniff mode
 * until it ends: Bluedroid asks for sniff the moment A2DP closes and
 * disconnects the idle ACL 4 s later. As ACL central the ESP32 controller
 * then takes 31 s to finish that disconnect (LMP response timeout, HCI 0x22)
 * and a BlueZ peer is left refusing and ignoring connections until its
 * adapter is restarted. Awake, the same disconnect completes in 0.1 s.
 * A profile that opens on the same link gives sniff back.
 *
 * Call it for a close before dropping that profile's audio reason, so the
 * policy is not switched on and off again. Bluetooth callback task only. */
void bt_link_note_profile(const uint8_t *remote_bda, bt_link_profile_t profile,
                          bool open, const char *tag);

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

/* The link to remote_bda changed its power mode. A wake-up that meets a sniff
 * request on its way is lost and the link ends up in sniff mode although it
 * must not: it is then woken again. */
void bt_link_note_mode(const uint8_t *remote_bda, bool sniff);

/* ACL handles by peer (bt_link_acl.c), kept from the GAP link events. */
void bt_link_acl_note_up(const uint8_t *remote_bda, uint16_t handle);
void bt_link_acl_note_down(const uint8_t *remote_bda);
/* The handle noted for remote_bda, which is then forgotten. False if none. */
bool bt_link_acl_take_handle(const uint8_t *remote_bda, uint16_t *handle);

/* HCI role values, as in Accept Connection Request. */
#define BT_LINK_ACCEPT_CENTRAL 0x00U
#define BT_LINK_ACCEPT_PERIPHERAL 0x01U
/* The role to accept an incoming link with. can_switch: the peer is not known
 * to lack role switch; links: number of ACL links up; paging: this device is
 * opening one; failed_before: bt_link_accept_central_failed(). Central only
 * with nothing else going on; see bt_acl_accept_role.c. */
uint8_t bt_link_accept_role(bool can_switch, unsigned links, bool paging,
                            bool failed_before);

/* Learning which peers cannot take the role change (bt_link_acl.c). A link
 * accepted as central that ends without any profile having opened, after at
 * least this long, was dead: a working one has a profile within a second, and
 * one opened only for a service search is closed again within about 4 s. */
#define BT_LINK_ACCEPT_DEAD_MS 5000U
void bt_link_accept_note(const uint8_t *remote_bda, uint8_t role,
                         uint32_t now_ms);
void bt_link_accept_note_profile_open(const uint8_t *remote_bda);
/* The link ended. True if that marked the peer just now. lost: by supervision
 * timeout; the peer was out of range, which says nothing about the role. */
bool bt_link_accept_note_closed(const uint8_t *remote_bda, uint32_t now_ms,
                                bool lost);
bool bt_link_accept_central_failed(const uint8_t *remote_bda);
/* The current link to this peer was accepted as peripheral. */
bool bt_link_accepted_as_peripheral(const uint8_t *remote_bda);

#if BT_MANAGER_REAL_STACK
/* Call when a profile reports remote_bda disconnected. If the stack has no
 * link to it but no ACL disconnect was reported either, the controller is
 * still holding one: tell it to drop it. No-op otherwise. */
void bt_link_drop_forgotten_acl(const uint8_t *remote_bda);

/* Log which ACL role this device has on the link to remote_bda (6-byte
 * address). The role a link comes up with is kept; see bt_link_role.c.
 * tag names the caller in the log line. */
void bt_link_log_role(const uint8_t *remote_bda, const char *tag);
/* Allow no role switch on a link once it is up; see bt_link_role.c. Once, after the stack is enabled. */
void bt_link_keep_central_role(void);

/* The one place that touches Bluedroid's link policy (bt_link_role.c). */
void bt_link_policy_set_sniff(const uint8_t *remote_bda, bool allowed);
#else
static inline void bt_link_log_role(const uint8_t *remote_bda, const char *tag)
{
    (void)remote_bda;
    (void)tag;
}
static inline void bt_link_keep_central_role(void) {}
static inline void bt_link_drop_forgotten_acl(const uint8_t *remote_bda)
{
    (void)remote_bda;
}
#endif

#ifdef UNIT_TEST
/* Host tests: see the policy calls the real stack would get, and start each
 * test with nothing remembered. */
typedef void (*bt_link_sniff_policy_hook_t)(const uint8_t *remote_bda,
                                            bool allowed);
void bt_link_sniff_set_policy_hook_for_test(bt_link_sniff_policy_hook_t hook);
void bt_link_sniff_reset_for_test(void);
void bt_link_acl_reset_for_test(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_LINK_ROLE_H */
