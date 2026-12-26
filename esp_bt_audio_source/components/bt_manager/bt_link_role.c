#include "bt_link_role.h"

/* Real stack only: everything here calls into Bluedroid. Other builds use the
 * inline no-ops in bt_link_role.h. */
#if BT_MANAGER_REAL_STACK

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "platform_timing.h"

/* Bluedroid stack-internal role API. ESP-IDF 6.1 has no public call for an
 * ACL role switch, and neither the A2DP source nor the HFP AG profile makes
 * Bluedroid's role manager ask for the central role against a single peer. */
extern uint8_t BTM_GetRole(uint8_t *remote_bd_addr, uint8_t *p_role);
extern uint8_t BTM_SwitchRole(uint8_t *remote_bd_addr, uint8_t new_role,
                              void (*p_cb)(void *));
#define BT_LINK_ROLE_CENTRAL 0U
#define BT_LINK_BTM_CMD_STARTED 1U        /* BTM_CMD_STARTED */

/* Bluedroid calls this from its own task when the role switch ends, with a
 * tBTM_ROLE_SWITCH_CMPL: the HCI status is its first byte. It also calls it
 * with a failure status when the link goes down with the request open. */
static void role_switch_done(void *p_cmpl)
{
    if (p_cmpl == NULL) return;
    bt_link_central_note_result(*(const uint8_t *)p_cmpl,
                                platform_get_time_ms());
}

/* Why the central role, and why early:
 *
 * 1. The ESP32 controller only carries (e)SCO audio reliably as the ACL
 *    central. A peer that takes the central role when it accepts or opens the
 *    link (BlueZ does) leaves the SCO link connected but empty: measured on a
 *    WROOM-32 against an Intel/BlueZ hands-free peer, under 10% of packets
 *    arrived as peripheral and 99% as central.
 *
 * 2. A role switch pauses the ACL for a few hundred milliseconds. If A2DP is
 *    streaming at that moment, Bluedroid queues about ten media packets in
 *    4112-byte buffers (BTC_MEDIA_AA_BUF_SIZE), which took free DRAM from
 *    42 KB to under 5 KB on a WROOM-32 and once to zero (assert in
 *    host_recv_pkt_cb). So the switch is requested when the A2DP connection
 *    comes up, before the stream starts, and again at the HFP service level
 *    connection in case the peer took the role back. */
void bt_link_request_central_role(const uint8_t *remote_bda, const char *tag)
{
    if (remote_bda == NULL) return;
    uint8_t bda[6];
    memcpy(bda, remote_bda, sizeof(bda));
    uint8_t role = BT_LINK_ROLE_CENTRAL;
    if (BTM_GetRole(bda, &role) != 0U) return;
    if (role == BT_LINK_ROLE_CENTRAL) return;
    if (!bt_link_central_may_request(bda)) {
        ESP_LOGI("BT_LINK_ROLE",
                 "%s: ACL role is peripheral; central role not requested (%s)",
                 tag != NULL ? tag : "?",
                 bt_link_central_is_blocked(bda)
                     ? "this device left an earlier request unanswered"
                     : "another request is open");
        return;
    }
    uint8_t status = BTM_SwitchRole(bda, BT_LINK_ROLE_CENTRAL,
                                    role_switch_done);
    if (status == BT_LINK_BTM_CMD_STARTED) {
        bt_link_central_note_requested(bda, platform_get_time_ms());
    }
    ESP_LOGI("BT_LINK_ROLE",
             "%s: ACL role is peripheral; central role requested (status %u)",
             tag != NULL ? tag : "?", (unsigned)status);
}

/* Stack-internal: the role Bluedroid takes and what it lets a peer do. */
extern uint8_t L2CA_SetDesireRole(uint8_t new_role);
extern void bta_sys_clear_default_policy(uint8_t id, uint8_t policy);
#define BT_LINK_L2CAP_DISALLOW_SWITCH 0x40U   /* L2CAP_ROLE_DISALLOW_SWITCH */
#define BT_LINK_POLICY_ROLE_SWITCH 0x01U      /* HCI_ENABLE_MASTER_SLAVE_SWITCH */
#define BT_LINK_POLICY_OWNER 5U               /* BTA_ID_AG: AV restores its own bit */

/* Be the ACL central from the start of every link, so that no role switch
 * has to be asked for afterwards.
 *
 * Asking afterwards is what lost links: a BlueZ computer took the central
 * role on every link, left the request to switch back unanswered, and the
 * controller dropped the link when the 30 s LMP timeout ran out (reason
 * 0x24), 30 s after every first connection since boot. The five reconnect
 * attempts that followed then failed as well.
 *
 * Three settings, made once when the stack is up:
 *  - links this device opens do not offer the peer a role switch;
 *  - links a peer opens are accepted as central (the switch is part of the
 *    connection setup, which that computer does answer);
 *  - role switch is off in the default link policy, so a peer cannot take
 *    the role later.
 *
 * With the last one the controller also refuses this device's own switch
 * command ("command disallowed"), so bt_link_request_central_role() above
 * no longer opens an LMP request. It stays for the one case left, a peer
 * that refuses the switch while connecting in: the refusal is immediate and
 * the link stays up with this device as peripheral.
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
