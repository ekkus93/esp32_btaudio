#include "bt_link_role.h"

#include <stdatomic.h>
#include <stddef.h>

/* Which ACL handle the controller gave each connected peer, from the GAP
 * link events. The stack keeps this itself, but there is one case where it
 * throws its record away while the controller keeps the link (see
 * bt_link_drop_forgotten_acl in bt_link_role.c), and then this is the only
 * place the handle is still known.
 *
 * One word per peer so the two tasks that use it need no lock: bit 63 marks
 * the slot used, bits 48-59 hold the handle, the low 48 bits the address. */
#define ACL_SLOTS 4U
#define SLOT_USED (1ULL << 63)
#define ADDR_MASK 0xFFFFFFFFFFFFULL

static _Atomic uint64_t s_slot[ACL_SLOTS];

static uint64_t addr_bits(const uint8_t *bda)
{
    uint64_t v = 0;
    for (size_t i = 0; i < 6U; i++) v = (v << 8) | bda[i];
    return v;
}

#ifdef UNIT_TEST
void bt_link_acl_reset_for_test(void)
{
    for (size_t i = 0; i < ACL_SLOTS; i++) atomic_store(&s_slot[i], 0);
}
#endif

bool bt_link_acl_take_handle(const uint8_t *remote_bda, uint16_t *handle)
{
    if (remote_bda == NULL) return false;
    const uint64_t addr = addr_bits(remote_bda);
    bool found = false;
    for (size_t i = 0; i < ACL_SLOTS; i++) {
        uint64_t v = atomic_load(&s_slot[i]);
        if ((v & SLOT_USED) == 0 || (v & ADDR_MASK) != addr) continue;
        if (!atomic_compare_exchange_strong(&s_slot[i], &v, 0)) continue;
        if (handle != NULL) *handle = (uint16_t)((v >> 48) & 0x0FFFU);
        found = true;
    }
    return found;
}

void bt_link_acl_note_up(const uint8_t *remote_bda, uint16_t handle)
{
    if (remote_bda == NULL) return;
    (void)bt_link_acl_take_handle(remote_bda, NULL);
    const uint64_t v = SLOT_USED | ((uint64_t)(handle & 0x0FFFU) << 48) |
                       addr_bits(remote_bda);
    for (size_t i = 0; i < ACL_SLOTS; i++) {
        uint64_t empty = 0;
        if (atomic_compare_exchange_strong(&s_slot[i], &empty, v)) return;
    }
    /* More links than the controller can hold: the table has gone stale. */
    atomic_store(&s_slot[0], v);
}

void bt_link_acl_note_down(const uint8_t *remote_bda)
{
    (void)bt_link_acl_take_handle(remote_bda, NULL);
}

/* How the last incoming link was accepted: the address, and since when it has
 * been waiting for its first profile. Written when the link is accepted (the
 * stack's own task), read and cleared by the Bluetooth callback task. */
static _Atomic uint64_t s_last_accepted;
static _Atomic bool s_last_peripheral;
static _Atomic bool s_last_unproven;
static _Atomic uint32_t s_last_ms;

/* Peers whose link came to nothing when this device took the central role.
 * Kept until the next restart. */
#define ACCEPT_FAILED_SLOTS 4U
static _Atomic uint64_t s_accept_failed[ACCEPT_FAILED_SLOTS];
static _Atomic unsigned s_accept_failed_next;

#ifdef UNIT_TEST
void bt_link_accept_reset_for_test(void)
{
    atomic_store(&s_last_accepted, 0);
    atomic_store(&s_last_unproven, false);
    atomic_store(&s_accept_failed_next, 0);
    for (size_t i = 0; i < ACCEPT_FAILED_SLOTS; i++) {
        atomic_store(&s_accept_failed[i], 0);
    }
}
#endif

static bool is_last_accepted(const uint8_t *remote_bda)
{
    return remote_bda != NULL &&
           atomic_load(&s_last_accepted) == (SLOT_USED | addr_bits(remote_bda));
}

bool bt_link_accept_central_failed(const uint8_t *remote_bda)
{
    if (remote_bda == NULL) return false;
    const uint64_t v = SLOT_USED | addr_bits(remote_bda);
    for (size_t i = 0; i < ACCEPT_FAILED_SLOTS; i++) {
        if (atomic_load(&s_accept_failed[i]) == v) return true;
    }
    return false;
}

void bt_link_accept_note(const uint8_t *remote_bda, uint8_t role,
                         uint32_t now_ms)
{
    if (remote_bda == NULL) return;
    atomic_store(&s_last_unproven, false);
    atomic_store(&s_last_accepted, SLOT_USED | addr_bits(remote_bda));
    atomic_store(&s_last_peripheral, role == BT_LINK_ACCEPT_PERIPHERAL);
    atomic_store(&s_last_ms, now_ms);
    atomic_store(&s_last_unproven, role == BT_LINK_ACCEPT_CENTRAL);
}

void bt_link_accept_note_profile_open(const uint8_t *remote_bda)
{
    if (is_last_accepted(remote_bda)) atomic_store(&s_last_unproven, false);
}

bool bt_link_accept_note_closed(const uint8_t *remote_bda, uint32_t now_ms,
                                bool lost)
{
    if (!is_last_accepted(remote_bda)) return false;
    const bool failed =
        atomic_exchange(&s_last_unproven, false) && !lost &&
        now_ms - atomic_load(&s_last_ms) >= BT_LINK_ACCEPT_DEAD_MS;
    atomic_store(&s_last_accepted, 0);
    if (!failed || bt_link_accept_central_failed(remote_bda)) return false;
    const unsigned i =
        atomic_fetch_add(&s_accept_failed_next, 1U) % ACCEPT_FAILED_SLOTS;
    atomic_store(&s_accept_failed[i], SLOT_USED | addr_bits(remote_bda));
    return true;
}

bool bt_link_accepted_as_peripheral(const uint8_t *remote_bda)
{
    return is_last_accepted(remote_bda) && atomic_load(&s_last_peripheral);
}

uint8_t bt_link_accept_role(bool can_switch, unsigned links, bool paging,
                            bool failed_before)
{
    if (can_switch && links == 0U && !paging && !failed_before) {
        return BT_LINK_ACCEPT_CENTRAL;
    }
    return BT_LINK_ACCEPT_PERIPHERAL;
}
