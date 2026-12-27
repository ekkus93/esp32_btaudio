#include "bt_link_role.h"

/* Real stack only: everything here calls into Bluedroid. Other builds use the
 * inline no-ops in bt_link_role.h. */
#if BT_MANAGER_REAL_STACK

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"

/* Bluedroid stack-internal: ESP-IDF 6.1 has no public call for the ACL role. */
extern uint8_t BTM_GetRole(uint8_t *remote_bd_addr, uint8_t *p_role);
#define BT_LINK_ROLE_CENTRAL 0U

/* The role decision: a link keeps the role it comes up with.
 *
 *  - Links this device opens: central, no role switch offered to the peer.
 *  - Links a peer opens: peripheral, also when another link is up or being
 *    opened (bt_acl_accept_role.c says why).
 *  - Page and incoming link at the same moment: whichever link survives has
 *    the role of its kind above.
 *  - Role switch is off in the link policy, so neither side changes it later.
 *
 * Both roles carry music and calls. mSBC calls with a BlueZ peer lost 0.4 to
 * 1.4% of packets with this device as peripheral; the "under 10% arrive"
 * once measured there did not recur after the sniff and codec fixes.
 *
 * Never call BTM_SwitchRole() on such a link. The controller refuses the
 * command at once ("command disallowed", opcode 0x080b), but Bluedroid does
 * not end its role switch on that answer, and BTM_CreateSco() holds every
 * call for as long as one is open (SCO_ST_PEND_ROLECHANGE). Seen on hardware:
 * HFP AUDIO START timed out on every link a peer had opened, until the link
 * was lost. */
void bt_link_log_role(const uint8_t *remote_bda, const char *tag)
{
    if (remote_bda == NULL) return;
    uint8_t bda[6];
    memcpy(bda, remote_bda, sizeof(bda));
    uint8_t role = BT_LINK_ROLE_CENTRAL;
    if (BTM_GetRole(bda, &role) != 0U) return;
    ESP_LOGI("BT_LINK_ROLE", "%s: ACL role is %s", tag != NULL ? tag : "?",
             role == BT_LINK_ROLE_CENTRAL ? "central" : "peripheral");
}

/* Stack-internal: the role Bluedroid takes and what it lets a peer do. */
extern uint8_t L2CA_SetDesireRole(uint8_t new_role);
extern void bta_sys_clear_default_policy(uint8_t id, uint8_t policy);
#define BT_LINK_L2CAP_DISALLOW_SWITCH 0x40U   /* L2CAP_ROLE_DISALLOW_SWITCH */
#define BT_LINK_POLICY_ROLE_SWITCH 0x01U      /* HCI_ENABLE_MASTER_SLAVE_SWITCH */
#define BT_LINK_POLICY_OWNER 5U               /* BTA_ID_AG: AV restores its own bit */

/* Settle the role when the link is set up, so that no switch is needed.
 *
 * Asking afterwards is what lost links: a BlueZ computer took the central
 * role on every link, left the request to switch back unanswered, and the
 * controller dropped the link when the 30 s LMP timeout ran out (reason
 * 0x24), 30 s after every first connection since boot.
 *
 * Three settings, made once when the stack is up:
 *  - links this device opens do not offer the peer a role switch;
 *  - the stack is told to prefer central for links a peer opens. On ESP-IDF
 *    6.1 bt_acl_accept_role.c overrides this with peripheral; it counts only
 *    on a release that file does not cover;
 *  - role switch is off in the default link policy, for both sides.
 *
 * Call once, after esp_bluedroid_enable(). */
void bt_link_keep_central_role(void)
{
    (void)L2CA_SetDesireRole(BT_LINK_L2CAP_DISALLOW_SWITCH);
    (void)L2CA_SetDesireRole(BT_LINK_ROLE_CENTRAL);
    bta_sys_clear_default_policy(BT_LINK_POLICY_OWNER,
                                 BT_LINK_POLICY_ROLE_SWITCH);
}

/* More stack-internal calls: ESP-IDF 6.1 has no public way to ask whether an
 * ACL exists or to disconnect one by handle. */
extern uint8_t BTM_IsAclConnectionUp(uint8_t *remote_bda, uint8_t transport);
extern uint8_t btsnd_hcic_disconnect(uint16_t handle, uint8_t reason);
#define BT_LINK_TRANSPORT_BR_EDR 1U       /* BT_TRANSPORT_BR_EDR */
#define BT_LINK_HCI_PEER_USER 0x13U       /* remote user terminated */

/* When this device pages a peer and the peer connects in at the same moment,
 * the stack accepts the incoming link but the ESP32 controller goes on paging.
 * 5.12 s later the page times out, and Bluedroid takes that "connection
 * failed" for the link it is using (l2c_link_hci_conn_comp, "got conn_comp in
 * bad state"): it closes A2DP and HFP and forgets the link without telling the
 * controller and without an ACL disconnect event. The controller and the peer
 * keep the link, so every reconnect is refused with "connection exists" until
 * the peer gives up, which took kawa 26 s. Cancelling the page does not help:
 * the controller answers "connection exists" and keeps paging.
 *
 * So: when a profile reports the peer gone, the stack has no link, and no ACL
 * disconnect came, disconnect the handle noted when the link came up. The
 * next reconnect then finds the controller free. */
void bt_link_drop_forgotten_acl(const uint8_t *remote_bda)
{
    if (remote_bda == NULL) return;
    uint8_t bda[6];
    memcpy(bda, remote_bda, sizeof(bda));
    if (BTM_IsAclConnectionUp(bda, BT_LINK_TRANSPORT_BR_EDR) != 0U) return;
    uint16_t handle = 0;
    if (!bt_link_acl_take_handle(bda, &handle)) return;
    const uint8_t sent = btsnd_hcic_disconnect(handle, BT_LINK_HCI_PEER_USER);
    ESP_LOGW("BT_LINK_ROLE",
             "stack dropped its link to %02x:%02x:%02x:%02x:%02x:%02x without "
             "an ACL disconnect: telling the controller to drop handle 0x%x "
             "(sent %u)",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5],
             (unsigned)handle, (unsigned)sent);
}

/* Bluedroid-internal link policy hooks (BTA system manager). The profiles use
 * these themselves; there is no public API for them in ESP-IDF 6.1. */
extern void bta_sys_set_policy(uint8_t id, uint8_t policy, uint8_t *peer_addr);
extern void bta_sys_clear_policy(uint8_t id, uint8_t policy, uint8_t *peer_addr);
#define BT_LINK_BTA_ID_AG 5U              /* BTA_ID_AG */
#define BT_LINK_POLICY_SNIFF 0x04U        /* HCI_ENABLE_SNIFF_MODE */

/* Bluedroid's power manager puts the ACL into sniff mode 7 s after a SCO link
 * opens (AG "sco open" spec, interval 50-150 slots). As ACL central the ESP32
 * controller then misses one eSCO packet at every sniff anchor: measured on a
 * WROOM-32, 0.7% of call packets were missing before sniff started and 7.8%
 * after (one per 97.5 ms sniff interval, all counted as "not received").
 * Removing sniff from the link policy wakes the link and keeps it active.
 *
 * The same goes for a link that is streaming A2DP. Bluedroid does not ask for
 * sniff there by itself, but a second device that links up and leaves again
 * restarts its 7 s "connection open" sniff timer for the streaming link. The
 * request is then answered "command disallowed" 8 s later and the link drops
 * (HCI reason 0x22 or 0x24): a healthy headset lost because another device
 * knocked.
 *
 * Which link and for how long is decided in bt_link_sniff.c. */
void bt_link_policy_set_sniff(const uint8_t *remote_bda, bool allowed)
{
    if (remote_bda == NULL) return;
    uint8_t bda[6];
    memcpy(bda, remote_bda, sizeof(bda));
    if (allowed) {
        bta_sys_set_policy(BT_LINK_BTA_ID_AG, BT_LINK_POLICY_SNIFF, bda);
    } else {
        bta_sys_clear_policy(BT_LINK_BTA_ID_AG, BT_LINK_POLICY_SNIFF, bda);
    }
}

#endif /* BT_MANAGER_REAL_STACK */
