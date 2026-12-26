#include "bt_link_role.h"

#include <string.h>

#include "esp_log.h"

/* Which reasons keep which ACL out of sniff mode. No stack calls here (the
 * policy call itself is bt_link_policy_set_sniff() in bt_link_role.c), so
 * host tests run this file as it is.
 *
 * One peer at a time: the firmware carries audio to one headset. The state
 * belongs to one ACL, not to an address: bt_link_note_acl_changed() voids it
 * when that link ends, so the same headset's next link starts with nothing
 * remembered and gets its own policy call.
 *
 * Bluetooth callback task only (A2DP, HFP and GAP callbacks), hence no lock. */
static struct {
    bool valid;
    uint8_t bda[6];
    unsigned reasons;
} s_link;

#ifdef UNIT_TEST
static bt_link_sniff_policy_hook_t s_policy_hook;

void bt_link_sniff_set_policy_hook_for_test(bt_link_sniff_policy_hook_t hook)
{
    s_policy_hook = hook;
}

void bt_link_sniff_reset_for_test(void)
{
    memset(&s_link, 0, sizeof(s_link));
}
#endif

static void apply_policy(const uint8_t *remote_bda, bool allowed,
                         const char *tag)
{
#if BT_MANAGER_REAL_STACK
    bt_link_policy_set_sniff(remote_bda, allowed);
#elif defined(UNIT_TEST)
    if (s_policy_hook != NULL) s_policy_hook(remote_bda, allowed);
#else
    (void)remote_bda;   /* device image without the stack: nothing to tell */
#endif
    ESP_LOGI("BT_LINK_ROLE", "%s: sniff mode %s", tag != NULL ? tag : "?",
             allowed ? "allowed" : "blocked");
}

static bool is_tracked(const uint8_t *remote_bda)
{
    return s_link.valid &&
           memcmp(s_link.bda, remote_bda, sizeof(s_link.bda)) == 0;
}

void bt_link_set_sniff_allowed(const uint8_t *remote_bda,
                               bt_link_active_reason_t reason, bool allowed,
                               const char *tag)
{
    if (remote_bda == NULL) return;
    if (allowed) {
        /* Nothing is held against a link that is not the tracked one, so
         * there is nothing to give back: a stop for another device, or one
         * that arrives after its link is gone, must not touch the policy of
         * the link that is streaming. */
        if (!is_tracked(remote_bda) || s_link.reasons == 0U) return;
        s_link.reasons &= ~(unsigned)reason;
        if (s_link.reasons == 0U) apply_policy(remote_bda, true, tag);
        return;
    }
    if (!is_tracked(remote_bda)) {
        memcpy(s_link.bda, remote_bda, sizeof(s_link.bda));
        s_link.valid = true;
        s_link.reasons = 0U;
    }
    const bool was_blocked = s_link.reasons != 0U;
    s_link.reasons |= (unsigned)reason;
    if (!was_blocked) apply_policy(remote_bda, false, tag);
}

void bt_link_note_acl_changed(const uint8_t *remote_bda)
{
    if (remote_bda == NULL || !is_tracked(remote_bda)) return;
    memset(&s_link, 0, sizeof(s_link));
}
