#include "bt_duplex_policy.h"

#include <string.h>
#include <strings.h>

#include "bt_duplex_state_internal.h"
#include "esp_log.h"
#include "bt_hfp_downlink.h"
#include "bt_hfp_event_contract.h"
#include "bt_manager_internal.h"
#include "platform_sync.h"

/* Playback handoff. Both paths read the one playback ring, so an HFP_FULL call
 * takes it over by suspending A2DP and gives it back by starting A2DP again.
 * A command being submitted, the stack's answer to it and the audio state
 * that finally shows up are three separate events, and SCO can come and go
 * between any two of them. The state below is what we owe the stream; it
 * lasts until that is settled or the A2DP binding ends. Only one command is
 * ever outstanding. */
typedef enum {
    /* Nothing asked and nothing owed. A stream that is paused in this state
     * was paused by the user or the peer, and is never started from here.
     * One exception leaves this state without a command: a peer that stops
     * the stream while an HFP_FULL call's audio is coming up did it for the
     * call (BlueZ does, before our suspend can go out), and that
     * stream is owed a start like one we suspended. */
    A2DP_HANDOFF_IDLE = 0,
    /* Suspend submitted; the stream still reports streaming. */
    A2DP_HANDOFF_SUSPEND_SENT,
    /* The stream stopped after our suspend: we owe it a start. */
    A2DP_HANDOFF_SUSPENDED,
    /* Start submitted for the stream we suspended; not streaming yet. */
    A2DP_HANDOFF_START_SENT,
} a2dp_handoff_t;

/* Requests per obligation before giving up on it. */
#define A2DP_HANDOFF_MAX_TRIES 3U
#define POLICY_TAG "BT_HFP_POLICY"

typedef struct {
    bool a2dp_interrupted_during_sco;
    bt_duplex_policy_reason_t interruption_reason;
    /* Playback handoff between A2DP and an HFP_FULL call (see
     * handoff_step_locked). */
    a2dp_handoff_t handoff;
    /* Suspend requests submitted in this streaming episode. */
    uint8_t suspend_tries;
    /* Start requests submitted for the stream we suspended. */
    uint8_t start_tries;
    /* The stream was streaming at the previous handoff step. */
    bool was_streaming;
    bool input_valid;
    bt_duplex_policy_input_t last_input;
    bt_duplex_policy_snapshot_t snapshot;
} bt_hfp_policy_runtime_t;

#define BT_HFP_DOWNLINK_CVSD_RATE_HZ 8000U
#define BT_HFP_DOWNLINK_MSBC_RATE_HZ 16000U

static bt_hfp_policy_runtime_t s_policy;
static esp_err_t (*s_media_request)(bool start) = bt_hfp_downlink_a2dp_media;
static bool s_reader_running;

static void set_reader_locked(bool run, uint32_t generation,
                              uint32_t codec_rate_hz)
{
    s_reader_running = run;
    bt_hfp_downlink_set_enabled(run, generation, codec_rate_hz);
}

#ifdef UNIT_TEST
void bt_manager_hfp_policy_set_media_request_for_test(
    esp_err_t (*request)(bool start))
{
    s_media_request = request != NULL ? request : bt_hfp_downlink_a2dp_media;
}

bool bt_manager_hfp_policy_reader_running_for_test(void)
{
    return s_reader_running;
}
#endif

static void handoff_note_failure(const char *what)
{
    if (s_policy.snapshot.a2dp_handoff_failures_lifetime != UINT64_MAX) {
        s_policy.snapshot.a2dp_handoff_failures_lifetime++;
    }
    ESP_LOGW(POLICY_TAG, "A2DP handoff: %s", what);
}

/* A start for the stream we suspended did not go through. Try again on a
 * later evaluation, up to the limit; after that the stream stays paused and
 * nothing more is owed. */
static void handoff_start_failed(const char *what)
{
    handoff_note_failure(what);
    if (s_policy.start_tries >= A2DP_HANDOFF_MAX_TRIES) {
        s_policy.handoff = A2DP_HANDOFF_IDLE;
        ESP_LOGW(POLICY_TAG, "A2DP handoff: giving up, playback stays paused");
    } else {
        s_policy.handoff = A2DP_HANDOFF_SUSPENDED;
    }
}

/* Advance the handoff from what is observed now, submitting at most one
 * command. Returns whether the HFP side may read the playback ring. Runs on
 * every evaluation, including ones whose input has not changed, so a failed
 * request is retried on the next event and never waits for a state change
 * that will not come. */
static bool handoff_step_locked(const bt_duplex_policy_input_t *input,
                                const bt_duplex_policy_result_t *result,
                                bool sco_connecting)
{
    if (!input->a2dp_connected) {
        /* The binding is gone; so is anything owed to its stream. */
        s_policy.handoff = A2DP_HANDOFF_IDLE;
        s_policy.suspend_tries = 0U;
        s_policy.start_tries = 0U;
        s_policy.was_streaming = false;
        return result->run_hfp_downlink;
    }

    /* The call has the playback path from the moment its audio starts to
     * connect: a start sent while SCO is still coming up would only be
     * suspended again a moment later. */
    const bool call_owns_playback =
        result->request_hfp_downlink &&
        (input->sco_connected || sco_connecting);
    const bool stopped_now = s_policy.was_streaming && !input->a2dp_streaming;
    s_policy.was_streaming = input->a2dp_streaming;
    if (!input->a2dp_streaming) s_policy.suspend_tries = 0U;

    /* Settle what the observed state completes. */
    if (s_policy.handoff == A2DP_HANDOFF_SUSPEND_SENT &&
        !input->a2dp_streaming) {
        s_policy.handoff = A2DP_HANDOFF_SUSPENDED;
        s_policy.start_tries = 0U;
    } else if ((s_policy.handoff == A2DP_HANDOFF_START_SENT ||
                s_policy.handoff == A2DP_HANDOFF_SUSPENDED) &&
               input->a2dp_streaming) {
        /* Started again, by us or by the peer: nothing is owed any more. */
        s_policy.handoff = A2DP_HANDOFF_IDLE;
    } else if (s_policy.handoff == A2DP_HANDOFF_IDLE && stopped_now &&
               input->requested == BT_DUPLEX_MODE_HFP_FULL_DUPLEX &&
               result->request_hfp_downlink && sco_connecting) {
        /* The peer stopped the stream for the call before we asked. Only
         * during call setup: once SCO is up our own suspend is on its way,
         * and a stop with none outstanding is somebody's pause. */
        s_policy.handoff = A2DP_HANDOFF_SUSPENDED;
        s_policy.start_tries = 0U;
        ESP_LOGI(POLICY_TAG,
                 "A2DP handoff: stream stopped by the peer for the call");
    }

    if (s_policy.handoff == A2DP_HANDOFF_SUSPENDED && !call_owns_playback) {
        s_policy.start_tries++;
        if (s_media_request(true) == ESP_OK) {
            s_policy.handoff = A2DP_HANDOFF_START_SENT;
        } else {
            handoff_start_failed("start request was not accepted");
        }
    } else if (s_policy.handoff == A2DP_HANDOFF_IDLE &&
               result->request_a2dp_suspend &&
               s_policy.suspend_tries < A2DP_HANDOFF_MAX_TRIES) {
        s_policy.suspend_tries++;
        if (s_media_request(false) == ESP_OK) {
            s_policy.handoff = A2DP_HANDOFF_SUSPEND_SENT;
        } else {
            handoff_note_failure("suspend request was not accepted");
        }
    }

    /* While a start is on its way A2DP is about to read the ring again. */
    return result->run_hfp_downlink &&
           s_policy.handoff != A2DP_HANDOFF_START_SENT;
}

static bool valid_peer(const bt_duplex_snapshot_t *duplex,
                       uint32_t generation,
                       const char *peer_mac)
{
    return duplex != NULL && duplex->peer_valid && peer_mac != NULL &&
           generation != 0U && generation == duplex->session_generation &&
           strcasecmp(peer_mac, duplex->peer_mac) == 0;
}

static bool sco_connected(bt_hfp_audio_state_t state)
{
    return state == BT_HFP_AUDIO_CONNECTED_CVSD ||
           state == BT_HFP_AUDIO_CONNECTED_MSBC;
}

static bool same_input(const bt_duplex_policy_input_t *lhs,
                       const bt_duplex_policy_input_t *rhs)
{
    return lhs->requested == rhs->requested &&
           lhs->current_effective == rhs->current_effective &&
           lhs->a2dp_connected == rhs->a2dp_connected &&
           lhs->a2dp_streaming == rhs->a2dp_streaming &&
           lhs->hfp_slc_connected == rhs->hfp_slc_connected &&
           lhs->sco_connected == rhs->sco_connected &&
           lhs->hfp_downlink_supported == rhs->hfp_downlink_supported &&
           lhs->a2dp_interrupted_during_sco ==
               rhs->a2dp_interrupted_during_sco &&
           lhs->interruption_reason == rhs->interruption_reason;
}

static bool same_decision(const bt_duplex_policy_snapshot_t *lhs,
                          const bt_duplex_policy_snapshot_t *rhs)
{
    return lhs->initialized == rhs->initialized &&
           lhs->generation == rhs->generation &&
           lhs->requested == rhs->requested &&
           lhs->effective == rhs->effective &&
           lhs->state == rhs->state && lhs->reason == rhs->reason &&
           lhs->downlink_owner == rhs->downlink_owner &&
           lhs->request_hfp_downlink == rhs->request_hfp_downlink;
}

static bt_hfp_mode_event_reason_t event_reason(
    bt_duplex_policy_reason_t reason)
{
    switch (reason) {
    case BT_DUPLEX_POLICY_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO:
        return BT_HFP_MODE_EVENT_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO;
    case BT_DUPLEX_POLICY_REASON_A2DP_STOPPED_DURING_SCO:
        return BT_HFP_MODE_EVENT_REASON_A2DP_STOPPED_DURING_SCO;
    case BT_DUPLEX_POLICY_REASON_A2DP_RESUMED:
        return BT_HFP_MODE_EVENT_REASON_A2DP_RESUMED;
    case BT_DUPLEX_POLICY_REASON_SCO_STOPPED:
        return BT_HFP_MODE_EVENT_REASON_SCO_STOPPED;
    default:
        return BT_HFP_MODE_EVENT_REASON_POLICY;
    }
}

static void record_delivery_failure(const bt_duplex_snapshot_t *duplex,
                                    esp_err_t error)
{
    if (error == ESP_OK) return;
    bt_duplex_record_event_delivery_failure(
        duplex->session_generation, duplex->peer_mac, error);
}

void bt_manager_hfp_policy_runtime_reset(void)
{
    set_reader_locked(false, 0U, 0U);
    memset(&s_policy, 0, sizeof(s_policy));
    s_policy.interruption_reason = BT_DUPLEX_POLICY_REASON_REQUESTED_MODE;
    s_policy.snapshot.reason = BT_DUPLEX_POLICY_REASON_REQUESTED_MODE;
    s_policy.snapshot.downlink_owner = BT_DUPLEX_DOWNLINK_OWNER_A2DP;
}

void bt_manager_hfp_policy_copy_locked(bt_duplex_policy_snapshot_t *out)
{
    if (out != NULL) *out = s_policy.snapshot;
}

static void begin_generation_locked(uint32_t generation)
{
    if (!s_policy.snapshot.initialized ||
        s_policy.snapshot.generation == generation) {
        return;
    }

    const uint64_t evaluations = s_policy.snapshot.evaluations_lifetime;
    const uint64_t mode_changes =
        s_policy.snapshot.effective_mode_changes_lifetime;
    const uint64_t incompatibilities =
        s_policy.snapshot.incompatibilities_lifetime;
    const uint64_t interruptions =
        s_policy.snapshot.a2dp_interruptions_lifetime;
    const uint64_t handoff_failures =
        s_policy.snapshot.a2dp_handoff_failures_lifetime;

    /* Also drops any handoff owed to the previous session's stream. */
    memset(&s_policy, 0, sizeof(s_policy));
    s_policy.snapshot.a2dp_handoff_failures_lifetime = handoff_failures;
    s_policy.interruption_reason = BT_DUPLEX_POLICY_REASON_REQUESTED_MODE;
    s_policy.snapshot.reason = BT_DUPLEX_POLICY_REASON_REQUESTED_MODE;
    s_policy.snapshot.downlink_owner = BT_DUPLEX_DOWNLINK_OWNER_A2DP;
    s_policy.snapshot.evaluations_lifetime = evaluations;
    s_policy.snapshot.effective_mode_changes_lifetime = mode_changes;
    s_policy.snapshot.incompatibilities_lifetime = incompatibilities;
    s_policy.snapshot.a2dp_interruptions_lifetime = interruptions;
}

static esp_err_t refresh_from_duplex_locked(bt_duplex_snapshot_t *duplex)
{
    if (duplex == NULL || !duplex->peer_valid ||
        duplex->session_generation == 0U) {
        /* No session: nothing may keep sending on its behalf, and nothing is
         * owed to a stream that no longer has one. */
        set_reader_locked(false, 0U, 0U);
        s_policy.handoff = A2DP_HANDOFF_IDLE;
        s_policy.was_streaming = false;
        s_policy.suspend_tries = 0U;
        s_policy.start_tries = 0U;
        return ESP_ERR_NOT_FOUND;
    }

    begin_generation_locked(duplex->session_generation);

    bt_duplex_mode_t prior_effective = duplex->effective_mode;
    if (s_policy.snapshot.initialized &&
        s_policy.snapshot.generation == duplex->session_generation) {
        prior_effective = s_policy.snapshot.effective;
    }

    const bt_duplex_policy_input_t input = {
        .requested = duplex->requested_mode,
        .current_effective = prior_effective,
        .a2dp_connected = duplex->a2dp_profile_state ==
                          BT_A2DP_PROFILE_CONNECTED,
        .a2dp_streaming = duplex->a2dp_audio_state == BT_A2DP_AUDIO_STARTED,
        .hfp_slc_connected = duplex->hfp_profile_state ==
                             BT_HFP_PROFILE_SLC_CONNECTED,
        .sco_connected = sco_connected(duplex->hfp_audio_state),
        .hfp_downlink_supported = sco_connected(duplex->hfp_audio_state),
        .a2dp_interrupted_during_sco =
            s_policy.a2dp_interrupted_during_sco,
        .interruption_reason = s_policy.interruption_reason,
    };

    bt_duplex_policy_result_t result;
    esp_err_t err = bt_duplex_policy_evaluate(&input, &result);
    if (err != ESP_OK) return err;

    /* Hand the playback path to the call and back (handoff_step_locked), then
     * start or stop the HFP downlink sender to match. The PCM rate follows
     * the call's codec: 8 kHz for CVSD, 16 kHz for mSBC. Both run before the
     * unchanged-input shortcut below: the handoff also moves on the stack's
     * answers, which change no input. */
    const bool run_reader = handoff_step_locked(
        &input, &result,
        duplex->hfp_audio_state == BT_HFP_AUDIO_CONNECTING);
    set_reader_locked(
        run_reader, duplex->session_generation,
        duplex->hfp_audio_state == BT_HFP_AUDIO_CONNECTED_MSBC
            ? BT_HFP_DOWNLINK_MSBC_RATE_HZ : BT_HFP_DOWNLINK_CVSD_RATE_HZ);

    if (s_policy.input_valid && same_input(&s_policy.last_input, &input)) {
        return ESP_OK;
    }

    const bt_duplex_policy_snapshot_t previous = s_policy.snapshot;
    bt_duplex_policy_snapshot_t next = previous;
    const bool was_incompatible = previous.initialized &&
        previous.state == BT_DUPLEX_POLICY_INCOMPATIBLE;
    next.initialized = true;
    next.generation = duplex->session_generation;
    next.requested = duplex->requested_mode;
    next.effective = result.effective;
    next.state = result.state;
    next.reason = result.reason;
    next.downlink_owner = result.downlink_owner;
    next.request_hfp_downlink = result.request_hfp_downlink;
    if (next.evaluations_lifetime != UINT64_MAX) {
        next.evaluations_lifetime++;
    }
    if (!was_incompatible && result.state == BT_DUPLEX_POLICY_INCOMPATIBLE &&
        next.incompatibilities_lifetime != UINT64_MAX) {
        next.incompatibilities_lifetime++;
    }

    const bt_duplex_mode_t old_effective = duplex->effective_mode;
    if (old_effective != result.effective) {
        err = bt_duplex_set_effective_mode(
            duplex->session_generation, duplex->peer_mac, result.effective);
        if (err != ESP_OK) return err;
        duplex->effective_mode = result.effective;
        if (next.effective_mode_changes_lifetime != UINT64_MAX) {
            next.effective_mode_changes_lifetime++;
        }
        record_delivery_failure(
            duplex,
            bt_hfp_event_emit_mode(
                old_effective, result.effective, event_reason(result.reason),
                duplex->session_generation));
    }

    if (!same_decision(&previous, &next)) {
        record_delivery_failure(
            duplex,
            bt_hfp_event_emit_policy(
                next.state, next.reason, next.requested, next.effective,
                next.downlink_owner, next.generation));
    }

    s_policy.last_input = input;
    s_policy.input_valid = true;
    s_policy.snapshot = next;
    return ESP_OK;
}

esp_err_t bt_manager_hfp_policy_refresh_locked(void)
{
    bt_duplex_snapshot_t duplex;
    esp_err_t err = bt_duplex_get_snapshot(&duplex);
    if (err != ESP_OK) return err;
    return refresh_from_duplex_locked(&duplex);
}

esp_err_t bt_manager_hfp_policy_refresh(void)
{
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    err = bt_manager_hfp_policy_refresh_locked();
    bt_ctx_unlock();
    return err;
}

esp_err_t bt_manager_hfp_handle_a2dp_media_ack(bt_a2dp_media_cmd_t cmd,
                                               bool accepted)
{
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    /* Only a refusal of the one outstanding request changes anything. An
     * accepted command is finished by the audio state it produces, and an
     * answer to a command somebody else sent is not ours to act on. */
    if (!accepted) {
        if (cmd == BT_A2DP_MEDIA_CMD_SUSPEND &&
            s_policy.handoff == A2DP_HANDOFF_SUSPEND_SENT) {
            s_policy.handoff = A2DP_HANDOFF_IDLE;
            handoff_note_failure("suspend was refused by the stack");
        } else if (cmd == BT_A2DP_MEDIA_CMD_START &&
                   s_policy.handoff == A2DP_HANDOFF_START_SENT) {
            handoff_start_failed("start was refused by the stack");
        }
    }
    err = bt_manager_hfp_policy_refresh_locked();
    bt_ctx_unlock();
    return err;
}

esp_err_t bt_manager_hfp_get_policy_snapshot(
    bt_duplex_policy_snapshot_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    *out = s_policy.snapshot;
    bt_ctx_unlock();
    return ESP_OK;
}

static esp_err_t get_bound_duplex_locked(uint32_t expected_generation,
                                         const char *peer_mac,
                                         bt_duplex_snapshot_t *duplex)
{
    esp_err_t err = bt_duplex_get_snapshot(duplex);
    if (err != ESP_OK) return err;
    if (!valid_peer(duplex, expected_generation, peer_mac)) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

bool bt_manager_hfp_release_idle_session_for(const char *connecting_peer)
{
    if (connecting_peer == NULL) return false;
    if (bt_ctx_lock(PLATFORM_WAIT_FOREVER) != ESP_OK) return false;
    bool released = false;
    bt_duplex_snapshot_t duplex;
    if (bt_ctx.initialized && bt_duplex_get_snapshot(&duplex) == ESP_OK &&
        duplex.peer_valid &&
        strcasecmp(connecting_peer, duplex.peer_mac) != 0) {
        released = bt_duplex_session_release_idle(
            duplex.session_generation, duplex.peer_mac) == ESP_OK;
    }
    bt_ctx_unlock();
    return released;
}

esp_err_t bt_manager_hfp_handle_a2dp_profile_event(
    uint32_t expected_generation,
    const char *peer_mac,
    bt_a2dp_profile_state_t state)
{
    if (peer_mac == NULL || (int)state < 0 ||
        state >= BT_A2DP_PROFILE_STATE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    const bt_duplex_mode_t configured_mode =
        bt_manager_hfp_configured_mode_locked();

    bt_duplex_snapshot_t duplex;
    err = bt_duplex_get_snapshot(&duplex);
    if (err == ESP_OK && !duplex.peer_valid) {
        if (expected_generation != 0U) {
            err = ESP_ERR_INVALID_STATE;
        } else if (state == BT_A2DP_PROFILE_DISCONNECTED ||
                   state == BT_A2DP_PROFILE_DISCONNECTING) {
            bt_ctx_unlock();
            return ESP_ERR_NOT_FOUND;
        } else {
            uint32_t generation = 0U;
            err = bt_duplex_session_begin(
                peer_mac, configured_mode, &generation);
            if (err == ESP_OK) err = bt_duplex_get_snapshot(&duplex);
        }
    } else if (err == ESP_OK &&
               !valid_peer(&duplex, expected_generation, peer_mac)) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err == ESP_OK && state == BT_A2DP_PROFILE_CONNECTED &&
        duplex.a2dp_profile_state == BT_A2DP_PROFILE_DISCONNECTED) {
        err = bt_duplex_set_a2dp_profile_state(
            duplex.session_generation, peer_mac, BT_A2DP_PROFILE_CONNECTING);
    }
    if (err == ESP_OK) {
        err = bt_duplex_set_a2dp_profile_state(
            duplex.session_generation, peer_mac, state);
    }
    if (err == ESP_OK) err = bt_duplex_get_snapshot(&duplex);
    if (err == ESP_OK) err = refresh_from_duplex_locked(&duplex);
    bt_ctx_unlock();
    return err;
}

esp_err_t bt_manager_hfp_handle_a2dp_audio_event(
    uint32_t expected_generation,
    const char *peer_mac,
    bt_a2dp_audio_state_t state)
{
    if (peer_mac == NULL || expected_generation == 0U || (int)state < 0 ||
        state >= BT_A2DP_AUDIO_STATE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    bt_duplex_snapshot_t duplex;
    memset(&duplex, 0, sizeof(duplex));
    err = get_bound_duplex_locked(expected_generation, peer_mac, &duplex);
    if (err != ESP_OK) {
        bt_ctx_unlock();
        return err;
    }

    const bt_a2dp_audio_state_t old_state = duplex.a2dp_audio_state;
    err = bt_duplex_set_a2dp_audio_state(
        duplex.session_generation, peer_mac, state);
    if (err == ESP_OK && state == BT_A2DP_AUDIO_STARTED) {
        s_policy.a2dp_interrupted_during_sco = false;
        s_policy.interruption_reason = BT_DUPLEX_POLICY_REASON_A2DP_RESUMED;
    } else if (err == ESP_OK && sco_connected(duplex.hfp_audio_state) &&
               old_state == BT_A2DP_AUDIO_STARTED &&
               (state == BT_A2DP_AUDIO_REMOTE_SUSPENDED ||
                state == BT_A2DP_AUDIO_STOPPED)) {
        if (!s_policy.a2dp_interrupted_during_sco &&
            s_policy.snapshot.a2dp_interruptions_lifetime != UINT64_MAX) {
            s_policy.snapshot.a2dp_interruptions_lifetime++;
        }
        s_policy.a2dp_interrupted_during_sco = true;
        s_policy.interruption_reason =
            state == BT_A2DP_AUDIO_REMOTE_SUSPENDED
                ? BT_DUPLEX_POLICY_REASON_REMOTE_SUSPENDED_A2DP_DURING_SCO
                : BT_DUPLEX_POLICY_REASON_A2DP_STOPPED_DURING_SCO;
    }
    if (err == ESP_OK) err = bt_duplex_get_snapshot(&duplex);
    if (err == ESP_OK) err = refresh_from_duplex_locked(&duplex);
    bt_ctx_unlock();
    return err;
}

esp_err_t bt_manager_hfp_policy_note_hfp_profile_transition(
    uint32_t generation,
    const char *peer_mac,
    bt_hfp_profile_state_t old_state,
    bt_hfp_profile_state_t new_state)
{
    (void)old_state;
    (void)new_state;
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    bt_duplex_snapshot_t duplex;
    err = bt_duplex_get_snapshot(&duplex);
    if (err == ESP_OK && !valid_peer(&duplex, generation, peer_mac)) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err == ESP_OK) err = refresh_from_duplex_locked(&duplex);
    bt_ctx_unlock();
    return err;
}

esp_err_t bt_manager_hfp_policy_note_hfp_audio_transition(
    uint32_t generation,
    const char *peer_mac,
    bt_hfp_audio_state_t old_state,
    bt_hfp_audio_state_t new_state)
{
    (void)old_state;
    esp_err_t err = bt_ctx_lock(PLATFORM_WAIT_FOREVER);
    if (err != ESP_OK) return err;
    if (!bt_ctx.initialized) {
        bt_ctx_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    bt_duplex_snapshot_t duplex;
    err = bt_duplex_get_snapshot(&duplex);
    if (err == ESP_OK && !valid_peer(&duplex, generation, peer_mac)) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err == ESP_OK && new_state == BT_HFP_AUDIO_DISCONNECTED) {
        s_policy.a2dp_interrupted_during_sco = false;
        s_policy.interruption_reason = BT_DUPLEX_POLICY_REASON_SCO_STOPPED;
    }
    if (err == ESP_OK) err = refresh_from_duplex_locked(&duplex);
    bt_ctx_unlock();
    return err;
}
