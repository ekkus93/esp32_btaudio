#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bt_duplex_state.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BT_DUPLEX_POLICY_SATISFIED = 0,
    BT_DUPLEX_POLICY_WAITING,
    BT_DUPLEX_POLICY_INCOMPATIBLE,
    BT_DUPLEX_POLICY_COMPATIBILITY_REQUIRED,
    BT_DUPLEX_POLICY_STATE_COUNT,
} bt_duplex_policy_state_t;

typedef enum {
    BT_DUPLEX_POLICY_REASON_REQUESTED_MODE = 0,
    BT_DUPLEX_POLICY_REASON_WAITING_A2DP_CONNECTION,
    BT_DUPLEX_POLICY_REASON_WAITING_A2DP_STREAM,
    BT_DUPLEX_POLICY_REASON_WAITING_HFP_SLC,
    BT_DUPLEX_POLICY_REASON_WAITING_SCO,
    BT_DUPLEX_POLICY_REASON_HFP_DOWNLINK_NOT_IMPLEMENTED,
    BT_DUPLEX_POLICY_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO,
    BT_DUPLEX_POLICY_REASON_A2DP_STOPPED_DURING_SCO,
    BT_DUPLEX_POLICY_REASON_A2DP_RESUMED,
    BT_DUPLEX_POLICY_REASON_SCO_STOPPED,
    BT_DUPLEX_POLICY_REASON_WAITING_A2DP_SUSPEND,
    BT_DUPLEX_POLICY_REASON_COUNT,
} bt_duplex_policy_reason_t;

typedef enum {
    BT_DUPLEX_DOWNLINK_OWNER_A2DP = 0,
    BT_DUPLEX_DOWNLINK_OWNER_HFP,
    BT_DUPLEX_DOWNLINK_OWNER_COUNT,
} bt_duplex_downlink_owner_t;

typedef struct {
    bt_duplex_mode_t requested;
    bt_duplex_mode_t current_effective;
    bool a2dp_connected;
    bool a2dp_streaming;
    bool hfp_slc_connected;
    bool sco_connected;
    /* The negotiated HFP codec has a downlink send path (CVSD as PCM, mSBC
     * through bt_hfp_msbc). Only meaningful while sco_connected. */
    bool hfp_downlink_supported;
    bool a2dp_interrupted_during_sco;
    bt_duplex_policy_reason_t interruption_reason;
} bt_duplex_policy_input_t;

typedef struct {
    bt_duplex_mode_t effective;
    bt_duplex_policy_state_t state;
    bt_duplex_policy_reason_t reason;
    bt_duplex_downlink_owner_t downlink_owner;
    bool request_hfp_downlink;
    /* The HFP downlink sender should be running now: HFP owns the downlink,
     * SCO is open with a supported codec, and A2DP is not streaming (the
     * playback ring has one consumer at a time). */
    bool run_hfp_downlink;
    /* A2DP is still streaming and is the only thing keeping the HFP downlink
     * from running: the firmware should suspend it. */
    bool request_a2dp_suspend;
} bt_duplex_policy_result_t;

typedef struct {
    bool initialized;
    uint32_t generation;
    bt_duplex_mode_t requested;
    bt_duplex_mode_t effective;
    bt_duplex_policy_state_t state;
    bt_duplex_policy_reason_t reason;
    bt_duplex_downlink_owner_t downlink_owner;
    bool request_hfp_downlink;
    uint64_t evaluations_lifetime;
    uint64_t effective_mode_changes_lifetime;
    uint64_t incompatibilities_lifetime;
    uint64_t a2dp_interruptions_lifetime;
    /* A2DP suspend or start requests made for a call that the stack refused
     * or failed. */
    uint64_t a2dp_handoff_failures_lifetime;
} bt_duplex_policy_snapshot_t;

/* Pure and allocation-free. The result always names exactly one downlink
 * owner, so A2DP and HFP can never simultaneously own the same downlink path. */
esp_err_t bt_duplex_policy_evaluate(const bt_duplex_policy_input_t *input,
                                    bt_duplex_policy_result_t *result_out);

const char *bt_duplex_policy_state_to_string(bt_duplex_policy_state_t value);
const char *bt_duplex_policy_reason_to_string(bt_duplex_policy_reason_t value);
const char *bt_duplex_downlink_owner_to_string(
    bt_duplex_downlink_owner_t value);

/* Existing public manager dependency. */
esp_err_t bt_manager_hfp_get_configured_mode(bt_duplex_mode_t *mode_out);

/* FD-16 manager adapter. These APIs serialize policy application through the
 * existing bt_ctx ownership lock and bind every event to the active peer and
 * generation. For the first A2DP connection event, expected_generation is
 * zero; every event for an existing session must carry its captured nonzero
 * generation and is rejected if the session changed before handling. */
void bt_manager_hfp_policy_runtime_reset(void);
esp_err_t bt_manager_hfp_policy_refresh(void);
esp_err_t bt_manager_hfp_policy_note_hfp_profile_transition(
    uint32_t generation,
    const char *peer_mac,
    bt_hfp_profile_state_t old_state,
    bt_hfp_profile_state_t new_state);
esp_err_t bt_manager_hfp_policy_note_hfp_audio_transition(
    uint32_t generation,
    const char *peer_mac,
    bt_hfp_audio_state_t old_state,
    bt_hfp_audio_state_t new_state);
/* A session belongs to one peer and nothing ended it when that peer left, so
 * after the first headset every other one was rejected as a wrong peer until
 * reboot (seen on hardware when moving the board between two headsets). Call
 * this when connecting_peer starts connecting: a session held by a different
 * peer is let go if it is idle (see bt_duplex_session_release_idle). A
 * session that still has anything up keeps its claim, and the new peer is
 * rejected as before. Returns true when a session was released. */
bool bt_manager_hfp_release_idle_session_for(const char *connecting_peer);
esp_err_t bt_manager_hfp_handle_a2dp_profile_event(
    uint32_t expected_generation,
    const char *peer_mac,
    bt_a2dp_profile_state_t state);
esp_err_t bt_manager_hfp_handle_a2dp_audio_event(
    uint32_t expected_generation,
    const char *peer_mac,
    bt_a2dp_audio_state_t state);
/* The A2DP media commands the playback handoff cares about. */
typedef enum {
    BT_A2DP_MEDIA_CMD_OTHER = 0,
    BT_A2DP_MEDIA_CMD_START,
    BT_A2DP_MEDIA_CMD_SUSPEND,
} bt_a2dp_media_cmd_t;

/* The stack's answer to an A2DP media command. It names the command and the
 * outcome, not the peer or the request, so it is matched against the one
 * request the handoff has outstanding; anything else is ignored. A failed
 * answer releases that request (see the handoff notes in
 * bt_hfp_manager_fd16.c). */
esp_err_t bt_manager_hfp_handle_a2dp_media_ack(bt_a2dp_media_cmd_t cmd,
                                               bool accepted);
/* The deadline wakeup of the handoff request op_id. Does nothing if that
 * request has been settled or replaced. Runs on the Bluetooth work task. */
void bt_manager_hfp_media_deadline(uint32_t op_id);
esp_err_t bt_manager_hfp_get_policy_snapshot(
    bt_duplex_policy_snapshot_t *out);

/* Time source and wakeup for the handoff deadline. One wakeup is armed at a
 * time; arming replaces it. When it is due, bt_manager_hfp_media_deadline()
 * is to be called with the id. Called with bt_ctx held: must not block. */
typedef struct {
    uint64_t (*now_ms)(void);
    bool (*arm)(uint32_t op_id, uint32_t delay_ms);
    void (*disarm)(void);
} bt_handoff_clock_t;

#ifdef UNIT_TEST
/* Replace the clock and wakeup; NULL restores the default. */
void bt_manager_hfp_policy_set_clock_for_test(const bt_handoff_clock_t *clock);
/* Replace the function that submits A2DP start (true) / suspend (false);
 * NULL restores the real one. */
void bt_manager_hfp_policy_set_media_request_for_test(
    esp_err_t (*request)(bool start));
/* Whether the HFP reader of the playback ring was last told to run. */
bool bt_manager_hfp_policy_reader_running_for_test(void);
#endif

/* Internal helpers. Caller must hold bt_ctx. */
/* The user asked for playback to stop, or to start. A pause is remembered
 * until the user starts playback again or the A2DP binding ends: no call
 * restarts the stream meanwhile. True when the playback handoff takes care of
 * the request itself (it has a command outstanding, or a call is using the
 * playback path); the caller then sends no media command. */
bool bt_manager_hfp_note_user_pause_locked(void);
bool bt_manager_hfp_note_user_play_locked(void);
/* True while a call is up or changing state, or while music that was paused
 * for a call is still owed its restart. Playback without a call is not
 * reported here; bt_ctx.audio_playing has that. */
bool bt_manager_hfp_audio_busy_locked(void);
/* True while a device other than mac has its hands-free link up or coming up
 * (not while it is closing). */
bool bt_manager_hfp_linked_to_other_locked(const char *mac);
bt_duplex_mode_t bt_manager_hfp_configured_mode_locked(void);
esp_err_t bt_manager_hfp_policy_refresh_locked(void);
void bt_manager_hfp_policy_copy_locked(bt_duplex_policy_snapshot_t *out);

#ifdef __cplusplus
}
#endif
