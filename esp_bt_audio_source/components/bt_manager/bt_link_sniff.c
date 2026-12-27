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
    unsigned profiles;      /* bt_link_profile_t bits that are open */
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
        if ((s_link.reasons & (unsigned)reason) == 0U) return;
        s_link.reasons &= ~(unsigned)reason;
        /* Another reason still holds the link awake. Say so again: the stack
         * switches sniff back on by itself when a stream stops (bta_av sets
         * the policy on suspend), which would undo the block under a call
         * that began while music was playing. The link then sniffed at
         * 100 ms and the call lost one frame in ten in both directions. */
        apply_policy(remote_bda, s_link.reasons == 0U, tag);
        return;
    }
    if (!is_tracked(remote_bda)) {
        memcpy(s_link.bda, remote_bda, sizeof(s_link.bda));
        s_link.valid = true;
        s_link.reasons = 0U;
        s_link.profiles = 0U;
    }
    const bool was_blocked = s_link.reasons != 0U;
    s_link.reasons |= (unsigned)reason;
    if (!was_blocked) apply_policy(remote_bda, false, tag);
}

void bt_link_note_profile(const uint8_t *remote_bda, bt_link_profile_t profile,
                          bool open, const char *tag)
{
    if (remote_bda == NULL) return;
    if (open) {
        if (!is_tracked(remote_bda)) {
            /* Another device's profile must not take the tracking away from
             * a link that has something noted against it. */
            if (s_link.valid && (s_link.reasons != 0U || s_link.profiles != 0U)) {
                return;
            }
            memcpy(s_link.bda, remote_bda, sizeof(s_link.bda));
            s_link.valid = true;
            s_link.reasons = 0U;
            s_link.profiles = 0U;
        }
        s_link.profiles |= (unsigned)profile;
        if ((s_link.reasons & (unsigned)BT_LINK_ACTIVE_UNTIL_CLOSED) != 0U) {
            s_link.reasons &= ~(unsigned)BT_LINK_ACTIVE_UNTIL_CLOSED;
            if (s_link.reasons == 0U) apply_policy(remote_bda, true, tag);
        }
        return;
    }
    /* A close for a link that is not tracked: another device, a failed open,
     * or a link that is already gone. Nothing to keep awake. */
    if (!is_tracked(remote_bda)) return;
    const bool was_open = (s_link.profiles & (unsigned)profile) != 0U;
    s_link.profiles &= ~(unsigned)profile;
    if (s_link.profiles != 0U) return;
    /* An open that was never noted (it came while another device's link was
     * the tracked one) still counts if audio ran on it. A failed open on a
     * link with nothing against it does not. */
    if (!was_open && s_link.reasons == 0U) return;
    /* The stack has just switched sniff back on for this link by itself, so
     * make the call even when a reason was already held. No audio without a
     * profile: this reason replaces the audio ones. */
    s_link.reasons = (unsigned)BT_LINK_ACTIVE_UNTIL_CLOSED;
    apply_policy(remote_bda, false, tag);
}

void bt_link_note_acl_changed(const uint8_t *remote_bda)
{
    if (remote_bda == NULL || !is_tracked(remote_bda)) return;
    memset(&s_link, 0, sizeof(s_link));
}

void bt_link_note_mode(const uint8_t *remote_bda, bool sniff)
{
    if (remote_bda == NULL || !sniff) return;
    if (!is_tracked(remote_bda) || s_link.reasons == 0U) return;
    apply_policy(remote_bda, false, "link went to sniff");
}
