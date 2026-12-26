#include "bt_link_role.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

/* Which peers may be asked for the ACL central role. No stack calls here
 * (the request itself is bt_link_request_central_role() in bt_link_role.c),
 * so host tests run this file as it is.
 *
 * Why this exists: a role switch is an LMP transaction, and a peer that
 * never answers it cannot be told to forget it. The link carries nothing
 * while the request is open, and after the 30 s LMP response timeout the
 * controller drops it (HCI reason 0x22 or 0x24). Measured against a BlueZ
 * peer that was also central to a second device: every link to it ended
 * 30.6 to 30.7 s after it came up, A2DP never finished connecting, and the
 * reconnect logic repeated that for as long as it was allowed to.
 *
 * So a peer that lets the request die with the link is not asked again until
 * reboot. Its links then stay in the role the peer chose. A2DP works that
 * way; call audio as the ACL peripheral is poor on this controller (see
 * bt_link_role.c), which is still better than no link.
 *
 * A peer that refuses quickly is asked again next time: a refusal costs
 * nothing.
 *
 * Threads: everything runs on the Bluetooth callback task except
 * bt_link_central_note_result(), which the stack calls from its own task.
 * That one only writes the mailbox below. */

#define BLOCKED_PEERS 4U

static struct {
    bool pending;                 /* one request at a time, as in the stack */
    uint8_t bda[6];
    uint64_t requested_ms;
    uint8_t blocked[BLOCKED_PEERS][6];
    bool blocked_used[BLOCKED_PEERS];
    unsigned next_blocked;
} s_central;

/* Result from the stack: bit 40 = present, bits 32-39 = HCI status,
 * bits 0-31 = time of the result (ms, truncated). */
static _Atomic uint64_t s_result_mail;
#define MAIL_PRESENT (1ULL << 40)

#ifdef UNIT_TEST
void bt_link_central_reset_for_test(void)
{
    memset(&s_central, 0, sizeof(s_central));
    atomic_store(&s_result_mail, 0U);
}
#endif

static bool is_blocked(const uint8_t *remote_bda)
{
    for (unsigned i = 0U; i < BLOCKED_PEERS; i++) {
        if (s_central.blocked_used[i] &&
            memcmp(s_central.blocked[i], remote_bda, 6U) == 0) {
            return true;
        }
    }
    return false;
}

static void block_pending_peer(uint64_t open_ms)
{
    if (!is_blocked(s_central.bda)) {
        const unsigned slot = s_central.next_blocked;
        memcpy(s_central.blocked[slot], s_central.bda, 6U);
        s_central.blocked_used[slot] = true;
        s_central.next_blocked = (slot + 1U) % BLOCKED_PEERS;
    }
    ESP_LOGW("BT_LINK_ROLE",
             "%02x:%02x:%02x:%02x:%02x:%02x left the central-role request "
             "unanswered for %u s and the link was lost: not asking this "
             "device again until reboot",
             s_central.bda[0], s_central.bda[1], s_central.bda[2],
             s_central.bda[3], s_central.bda[4], s_central.bda[5],
             (unsigned)(open_ms / 1000U));
}

/* Close the pending request. lost_with_link: it ended without the peer
 * accepting it. */
static void close_pending(bool lost_with_link, uint64_t open_ms)
{
    if (lost_with_link && open_ms >= BT_LINK_CENTRAL_UNANSWERED_MS) {
        block_pending_peer(open_ms);
    }
    s_central.pending = false;
}

/* Apply a result the stack left in the mailbox, if any. */
static void take_result(void)
{
    const uint64_t mail = atomic_exchange(&s_result_mail, 0U);
    if ((mail & MAIL_PRESENT) == 0U || !s_central.pending) return;
    const uint8_t hci_status = (uint8_t)(mail >> 32);
    const uint32_t open_ms =
        (uint32_t)mail - (uint32_t)s_central.requested_ms;
    /* A failure that comes when the timeout has run out is the link going
     * down, not an answer. */
    close_pending(hci_status != 0U, open_ms);
}

bool bt_link_central_may_request(const uint8_t *remote_bda)
{
    if (remote_bda == NULL) return false;
    take_result();
    return !s_central.pending && !is_blocked(remote_bda);
}

void bt_link_central_note_requested(const uint8_t *remote_bda, uint64_t now_ms)
{
    if (remote_bda == NULL) return;
    take_result();
    memcpy(s_central.bda, remote_bda, sizeof(s_central.bda));
    s_central.requested_ms = now_ms;
    s_central.pending = true;
}

void bt_link_central_note_result(uint8_t hci_status, uint64_t now_ms)
{
    atomic_store(&s_result_mail,
                 MAIL_PRESENT | ((uint64_t)hci_status << 32) |
                 (uint64_t)(uint32_t)now_ms);
}

void bt_link_central_note_acl_down(const uint8_t *remote_bda, uint64_t now_ms)
{
    if (remote_bda == NULL) return;
    take_result();
    if (!s_central.pending ||
        memcmp(s_central.bda, remote_bda, sizeof(s_central.bda)) != 0) {
        return;
    }
    close_pending(true, now_ms - s_central.requested_ms);
}

bool bt_link_central_is_blocked(const uint8_t *remote_bda)
{
    if (remote_bda == NULL) return false;
    take_result();
    return is_blocked(remote_bda);
}
