#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Which call-audio codec the firmware asks for.
 *   AUTO: mSBC when the hands-free peer offers it, else CVSD.
 *   CVSD: always CVSD, even when the peer offers mSBC.
 * The choice is not stored across reboots; it starts as AUTO. A change takes
 * effect at the next audio connection, never in the middle of one. */
typedef enum {
    BT_HFP_CODEC_PREF_AUTO = 0,
    BT_HFP_CODEC_PREF_CVSD,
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

/* Store the preference and, if a hands-free connection is up, tell the stack.
 * ESP_ERR_INVALID_ARG for a value outside the enum. */
esp_err_t bt_hfp_codec_pref_set(bt_hfp_codec_pref_t pref);

/* Stack events, fed from the HFP AG callback. */
void bt_hfp_codec_pref_on_link_up(void);
void bt_hfp_codec_pref_on_link_down(void);
/* The stack reported the codec it will use next (ESP_HF_WBS_RESPONSE_EVT). */
void bt_hfp_codec_pref_on_stack_codec(bool msbc);
/* Call audio connected (cvsd) or connected on mSBC / disconnected (!cvsd).
 * Returns the reason to report, NONE when there is nothing to report. */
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
