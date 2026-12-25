#include "bt_hfp_codec_pref.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

/* State is a handful of independent atomics: the stack's callback task and
 * the command task both touch it, and neither may block the other. */
static atomic_uint s_pref = BT_HFP_CODEC_PREF_AUTO;
static atomic_uint s_peer_msbc = BT_HFP_PEER_MSBC_UNKNOWN;
static atomic_uint s_last_reason = BT_HFP_CVSD_REASON_NONE;
static atomic_uint s_last_reject = BT_HFP_CVSD_REASON_NONE;
static atomic_bool s_link_up = false;
/* Codec selections this module has sent to the stack and not yet seen
 * reported back. See bt_hfp_codec_pref_on_stack_codec(). */
static atomic_int s_own_selections = 0;

/* Storage is attached once at start-up and written from the command task
 * only, so these need no atomics. s_stored is the value known to be in
 * storage, or -1: an unchanged preference is not written again. */
static const bt_hfp_codec_pref_storage_t *s_storage;
static int s_stored = -1;
static esp_err_t s_save_result = ESP_ERR_NOT_SUPPORTED;

#ifdef UNIT_TEST
static void (*s_select_hook)(bool msbc);
#endif

#if defined(ESP_PLATFORM) && CONFIG_BT_HFP_WBS_ENABLE
/* Bluedroid-internal: ESP-IDF 6.1 has no public call to choose the HFP codec.
 * Bluedroid keeps one AG control block (BTA_AG_NUM_SCB is 1), so its handle
 * is always 1; a call for a handle that is not in use is ignored. */
extern void BTA_AgSetCodec(uint16_t handle, uint16_t codec);
#define BT_HFP_BTA_AG_HANDLE 1U
#define BT_HFP_BTA_CODEC_CVSD 0x0001U   /* BTM_SCO_CODEC_CVSD */
#define BT_HFP_BTA_CODEC_MSBC 0x0002U   /* BTM_SCO_CODEC_MSBC */
#endif

/* Ask the stack to use this codec for the next audio connection. The stack
 * answers every request with one codec report, which is counted here so the
 * report is not mistaken for news about the peer. */
static void select_codec(bool msbc)
{
#ifdef UNIT_TEST
    atomic_fetch_add(&s_own_selections, 1);
    if (s_select_hook != NULL) s_select_hook(msbc);
#elif defined(ESP_PLATFORM) && CONFIG_BT_HFP_WBS_ENABLE
    atomic_fetch_add(&s_own_selections, 1);
    BTA_AgSetCodec(BT_HFP_BTA_AG_HANDLE,
                   msbc ? BT_HFP_BTA_CODEC_MSBC : BT_HFP_BTA_CODEC_CVSD);
#else
    (void)msbc;   /* narrowband-only build: there is nothing to choose */
#endif
}

bt_hfp_codec_pref_t bt_hfp_codec_pref_get(void)
{
    return (bt_hfp_codec_pref_t)atomic_load(&s_pref);
}

bt_hfp_peer_msbc_t bt_hfp_codec_pref_peer_msbc(void)
{
    return (bt_hfp_peer_msbc_t)atomic_load(&s_peer_msbc);
}

bt_hfp_cvsd_reason_t bt_hfp_codec_pref_last_cvsd_reason(void)
{
    return (bt_hfp_cvsd_reason_t)atomic_load(&s_last_reason);
}

bt_hfp_cvsd_reason_t bt_hfp_codec_pref_last_reject_reason(void)
{
    return (bt_hfp_cvsd_reason_t)atomic_load(&s_last_reject);
}

bool bt_hfp_codec_pref_requires_msbc(void)
{
    return bt_hfp_codec_pref_get() == BT_HFP_CODEC_PREF_MSBC;
}

bt_hfp_cvsd_reason_t bt_hfp_codec_pref_cvsd_reason_now(void)
{
    if (bt_hfp_codec_pref_get() == BT_HFP_CODEC_PREF_CVSD) {
        return BT_HFP_CVSD_REASON_FORCED;
    }
    switch (bt_hfp_codec_pref_peer_msbc()) {
    case BT_HFP_PEER_MSBC_YES: return BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED;
    case BT_HFP_PEER_MSBC_NO: return BT_HFP_CVSD_REASON_PEER_NO_MSBC;
    default: return BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION;
    }
}

bt_hfp_cvsd_reason_t bt_hfp_codec_pref_start_blocker(void)
{
    /* Without a connection the start fails for its own reason; with a peer
     * that offers mSBC it is worth trying. */
    if (!bt_hfp_codec_pref_requires_msbc() || !atomic_load(&s_link_up) ||
        bt_hfp_codec_pref_peer_msbc() == BT_HFP_PEER_MSBC_YES) {
        return BT_HFP_CVSD_REASON_NONE;
    }
    return bt_hfp_codec_pref_cvsd_reason_now();
}

esp_err_t bt_hfp_codec_pref_set(bt_hfp_codec_pref_t pref)
{
    if ((unsigned)pref >= (unsigned)BT_HFP_CODEC_PREF_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    atomic_store(&s_pref, (unsigned)pref);
    atomic_store(&s_last_reject, (unsigned)BT_HFP_CVSD_REASON_NONE);
    if (s_storage == NULL || s_storage->save == NULL) {
        s_save_result = ESP_ERR_NOT_SUPPORTED;
    } else if (s_stored == (int)pref) {
        s_save_result = ESP_OK;
    } else {
        s_save_result = s_storage->save((uint8_t)pref);
        s_stored = s_save_result == ESP_OK ? (int)pref : -1;
    }
    /* With no connection there is nothing to tell the stack: the preference
     * is applied when the next peer sends its codec list. A peer that does
     * not offer mSBC gets CVSD from the stack whatever is asked. */
    if (atomic_load(&s_link_up) &&
        atomic_load(&s_peer_msbc) == (unsigned)BT_HFP_PEER_MSBC_YES) {
        select_codec(pref != BT_HFP_CODEC_PREF_CVSD);
    }
    return ESP_OK;
}

void bt_hfp_codec_pref_set_storage(const bt_hfp_codec_pref_storage_t *storage)
{
    s_storage = storage;
    s_stored = -1;
    s_save_result = ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bt_hfp_codec_pref_load(void)
{
    if (s_storage == NULL || s_storage->load == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint8_t value = 0U;
    esp_err_t err = s_storage->load(&value);
    if (err == ESP_ERR_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    if (value >= (uint8_t)BT_HFP_CODEC_PREF_COUNT) {
        return ESP_ERR_INVALID_STATE;
    }
    atomic_store(&s_pref, (unsigned)value);
    s_stored = (int)value;
    return ESP_OK;
}

esp_err_t bt_hfp_codec_pref_save_result(void)
{
    return s_save_result;
}

void bt_hfp_codec_pref_on_link_up(void)
{
    atomic_store(&s_link_up, true);
}

void bt_hfp_codec_pref_on_link_down(void)
{
    atomic_store(&s_link_up, false);
    atomic_store(&s_peer_msbc, (unsigned)BT_HFP_PEER_MSBC_UNKNOWN);
    atomic_store(&s_own_selections, 0);
    atomic_store(&s_last_reason, (unsigned)BT_HFP_CVSD_REASON_NONE);
    atomic_store(&s_last_reject, (unsigned)BT_HFP_CVSD_REASON_NONE);
}

void bt_hfp_codec_pref_on_stack_codec(bool msbc)
{
    /* A report that answers one of our own selections says nothing about the
     * peer (the stack echoes the codec asked for). */
    int own = atomic_load(&s_own_selections);
    while (own > 0) {
        if (atomic_compare_exchange_weak(&s_own_selections, &own, own - 1)) {
            return;
        }
    }

    /* Otherwise it follows the peer's codec list: Bluedroid picks mSBC when
     * the list has it and CVSD when it does not. The list arrives during
     * connection setup, so this also marks the link as up. */
    atomic_store(&s_link_up, true);
    atomic_store(&s_peer_msbc, (unsigned)(msbc ? BT_HFP_PEER_MSBC_YES
                                                : BT_HFP_PEER_MSBC_NO));
    if (msbc && bt_hfp_codec_pref_get() == BT_HFP_CODEC_PREF_CVSD) {
        select_codec(false);
    }
}

bt_hfp_cvsd_reason_t bt_hfp_codec_pref_on_audio(bool connected, bool cvsd)
{
    bt_hfp_cvsd_reason_t reason = BT_HFP_CVSD_REASON_NONE;
    if (connected && cvsd) {
        reason = bt_hfp_codec_pref_cvsd_reason_now();
        if (bt_hfp_codec_pref_requires_msbc()) {
            atomic_store(&s_last_reject, (unsigned)reason);
        }
    } else if (connected) {
        atomic_store(&s_last_reject, (unsigned)BT_HFP_CVSD_REASON_NONE);
    }
    atomic_store(&s_last_reason, (unsigned)reason);
    return reason;
}

const char *bt_hfp_codec_pref_wire(bt_hfp_codec_pref_t pref)
{
    switch (pref) {
    case BT_HFP_CODEC_PREF_AUTO: return "AUTO";
    case BT_HFP_CODEC_PREF_CVSD: return "CVSD";
    case BT_HFP_CODEC_PREF_MSBC: return "MSBC";
    default: return NULL;
    }
}

const char *bt_hfp_peer_msbc_wire(bt_hfp_peer_msbc_t value)
{
    switch (value) {
    case BT_HFP_PEER_MSBC_UNKNOWN: return "UNKNOWN";
    case BT_HFP_PEER_MSBC_NO: return "NO";
    case BT_HFP_PEER_MSBC_YES: return "YES";
    default: return NULL;
    }
}

const char *bt_hfp_cvsd_reason_wire(bt_hfp_cvsd_reason_t reason)
{
    switch (reason) {
    case BT_HFP_CVSD_REASON_NONE: return "NONE";
    case BT_HFP_CVSD_REASON_FORCED: return "FORCED";
    case BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION:
        return "PEER_NO_CODEC_NEGOTIATION";
    case BT_HFP_CVSD_REASON_PEER_NO_MSBC: return "PEER_NO_MSBC";
    case BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED: return "MSBC_SETUP_FAILED";
    default: return NULL;
    }
}

#ifdef UNIT_TEST
void bt_hfp_codec_pref_test_set_select_hook(void (*hook)(bool msbc))
{
    s_select_hook = hook;
}

void bt_hfp_codec_pref_test_reset(void)
{
    s_select_hook = NULL;
    bt_hfp_codec_pref_set_storage(NULL);
    atomic_store(&s_pref, (unsigned)BT_HFP_CODEC_PREF_AUTO);
    bt_hfp_codec_pref_on_link_down();
}
#endif
