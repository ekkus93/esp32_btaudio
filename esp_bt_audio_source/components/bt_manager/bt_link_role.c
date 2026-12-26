#include "bt_link_role.h"

/* Real stack only: everything here calls into Bluedroid. Other builds use the
 * inline no-ops in bt_link_role.h. */
#if BT_MANAGER_REAL_STACK

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"

/* Bluedroid stack-internal role API. ESP-IDF 6.1 has no public call for an
 * ACL role switch, and neither the A2DP source nor the HFP AG profile makes
 * Bluedroid's role manager ask for the central role against a single peer. */
extern uint8_t BTM_GetRole(uint8_t *remote_bd_addr, uint8_t *p_role);
extern uint8_t BTM_SwitchRole(uint8_t *remote_bd_addr, uint8_t new_role,
                              void *p_cb);
#define BT_LINK_ROLE_CENTRAL 0U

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
    uint8_t status = BTM_SwitchRole(bda, BT_LINK_ROLE_CENTRAL, NULL);
    ESP_LOGI("BT_LINK_ROLE",
             "%s: ACL role is peripheral; central role requested (status %u)",
             tag != NULL ? tag : "?", (unsigned)status);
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
 * One peer at a time: the reasons belong to the last address passed in.
 * Called from the Bluetooth callback task only. */
void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                               bt_link_active_reason_t reason, bool allowed,
                               const char *tag)
{
    static uint8_t s_bda[6];
    static unsigned s_reasons;

    if (remote_bda == NULL) return;
    if (memcmp(s_bda, remote_bda, sizeof(s_bda)) != 0) {
        memcpy(s_bda, remote_bda, sizeof(s_bda));
        s_reasons = 0;
    }
    const unsigned before = s_reasons;
    if (allowed) {
        s_reasons &= ~(unsigned)reason;
    } else {
        s_reasons |= (unsigned)reason;
    }
    if ((before != 0U) == (s_reasons != 0U)) {
        return; /* nothing changes for the link */
    }
    uint8_t bda[6];
    memcpy(bda, remote_bda, sizeof(bda));
    if (s_reasons == 0U) {
        bta_sys_set_policy(BT_LINK_BTA_ID_AG, BT_LINK_POLICY_SNIFF, bda);
    } else {
        bta_sys_clear_policy(BT_LINK_BTA_ID_AG, BT_LINK_POLICY_SNIFF, bda);
    }
    ESP_LOGI("BT_LINK_ROLE", "%s: sniff mode %s", tag != NULL ? tag : "?",
             s_reasons == 0U ? "allowed" : "blocked");
}

#endif /* BT_MANAGER_REAL_STACK */
