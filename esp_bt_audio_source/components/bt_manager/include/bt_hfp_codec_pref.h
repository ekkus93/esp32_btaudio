#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Which call-audio codec the firmware asks for.
 *   AUTO: mSBC when the hands-free peer offers it, else CVSD.
 *   CVSD: always CVSD, even when the peer offers mSBC.
 *   MSBC: mSBC or nothing. A call whose audio comes up on CVSD is closed
 *         again and reported as rejected; audio is not started at all when
 *         the peer is already known not to offer mSBC.
 * A change takes effect at the next audio connection, never in the middle of
 * one. It starts as AUTO, or as the stored value once storage is attached
 * and bt_hfp_codec_pref_load() has run. */
typedef enum {
    BT_HFP_CODEC_PREF_AUTO = 0,
    BT_HFP_CODEC_PREF_CVSD,
    BT_HFP_CODEC_PREF_MSBC,
    BT_HFP_CODEC_PREF_COUNT,
} bt_hfp_codec_pref_t;

/* Whether the connected peer listed mSBC in its codec list (AT+BAC). */
typedef enum {
    BT_HFP_PEER_MSBC_UNKNOWN = 0,   /* no codec list seen on this connection */
    BT_HFP_PEER_MSBC_NO,
    BT_HFP_PEER_MSBC_YES,
} bt_hfp_peer_msbc_t;

/* Why a call's audio came up on CVSD. */
typedef enum {
    BT_HFP_CVSD_REASON_NONE = 0,            /* audio is not on CVSD */
    BT_HFP_CVSD_REASON_FORCED,              /* preference is CVSD */
    BT_HFP_CVSD_REASON_PEER_NO_CODEC_NEGOTIATION,
    BT_HFP_CVSD_REASON_PEER_NO_MSBC,
    BT_HFP_CVSD_REASON_MSBC_SETUP_FAILED,   /* peer offers mSBC, link fell back */
    BT_HFP_CVSD_REASON_COUNT,
} bt_hfp_cvsd_reason_t;

bt_hfp_codec_pref_t bt_hfp_codec_pref_get(void);
bt_hfp_peer_msbc_t bt_hfp_codec_pref_peer_msbc(void);
bt_hfp_cvsd_reason_t bt_hfp_codec_pref_last_cvsd_reason(void);

/* True when the preference is MSBC: CVSD audio must not be kept. */
bool bt_hfp_codec_pref_requires_msbc(void);
/* Why audio would come up on CVSD given the preference and what is known of
 * the peer. Does not change any state. */
bt_hfp_cvsd_reason_t bt_hfp_codec_pref_cvsd_reason_now(void);
/* Why starting audio is pointless right now, or NONE if it may be tried:
 * the preference is MSBC and the connected peer does not offer it. */
bt_hfp_cvsd_reason_t bt_hfp_codec_pref_start_blocker(void);
/* Why the last CVSD call was closed under the MSBC preference. Kept until the
 * next mSBC call, a change of preference or the end of the connection. */
bt_hfp_cvsd_reason_t bt_hfp_codec_pref_last_reject_reason(void);

/* Store the preference and, if a hands-free connection is up, tell the stack.
 * ESP_ERR_INVALID_ARG for a value outside the enum. */
esp_err_t bt_hfp_codec_pref_set(bt_hfp_codec_pref_t pref);

/* Where the preference is kept across reboots. Both functions must outlive
 * the module's use of them; NULL detaches storage. */
typedef struct {
    esp_err_t (*load)(uint8_t *value);   /* ESP_ERR_NOT_FOUND: none stored */
    esp_err_t (*save)(uint8_t value);
} bt_hfp_codec_pref_storage_t;
void bt_hfp_codec_pref_set_storage(const bt_hfp_codec_pref_storage_t *storage);

/* Adopt the stored preference. Nothing stored is not an error and leaves the
 * current value; a stored value outside the enum is ESP_ERR_INVALID_STATE and
 * also leaves it. ESP_ERR_NOT_SUPPORTED without storage. */
esp_err_t bt_hfp_codec_pref_load(void);

/* Result of storing the last bt_hfp_codec_pref_set(): ESP_OK when the value
 * is in storage (including when it already was), ESP_ERR_NOT_SUPPORTED
 * without storage, otherwise the storage error. The preference applies for
 * this boot either way. */
esp_err_t bt_hfp_codec_pref_save_result(void);

/* Stack events, fed from the HFP AG callback. */
void bt_hfp_codec_pref_on_link_up(void);
void bt_hfp_codec_pref_on_link_down(void);
/* The stack reported the codec it will use next (ESP_HF_WBS_RESPONSE_EVT). */
void bt_hfp_codec_pref_on_stack_codec(bool msbc);
/* Call audio connected (cvsd) or connected on mSBC / disconnected (!cvsd).
 * Returns the reason to report, NONE when there is nothing to report. When
 * bt_hfp_codec_pref_requires_msbc() the caller must then close the audio. */
bt_hfp_cvsd_reason_t bt_hfp_codec_pref_on_audio(bool connected, bool cvsd);

const char *bt_hfp_codec_pref_wire(bt_hfp_codec_pref_t pref);
const char *bt_hfp_peer_msbc_wire(bt_hfp_peer_msbc_t value);
const char *bt_hfp_cvsd_reason_wire(bt_hfp_cvsd_reason_t reason);

#ifdef UNIT_TEST
/* Replaces the call into the stack; msbc is the codec asked for. */
void bt_hfp_codec_pref_test_set_select_hook(void (*hook)(bool msbc));
void bt_hfp_codec_pref_test_reset(void);
#endif

#ifdef __cplusplus
}
#endif
