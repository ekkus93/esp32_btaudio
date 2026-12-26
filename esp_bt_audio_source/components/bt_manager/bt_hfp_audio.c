#include "bt_hfp_audio.h"

#include <ctype.h>
#include <limits.h>
#include <stdatomic.h>
#include <string.h>

#include "bt_hfp_msbc.h"
#include "bt_hfp_plc.h"
#include "bt_hfp_downlink.h"
#include "hfp_i2s_output.h"
#include "platform_sync.h"

#ifdef ESP_PLATFORM
#include "esp_hf_ag_api.h"
#include "esp_timer.h"
#endif

_Static_assert(ATOMIC_INT_LOCK_FREE == 2,
               "HFP audio callback requires lock-free 32-bit atomics");
_Static_assert(UINT_MAX == UINT32_MAX,
               "HFP audio callback expects 32-bit unsigned int atomics");

typedef struct {
    atomic_uint sequence;
    atomic_uint low;
    atomic_uint high;
} bt_hfp_audio_counter64_t;

typedef enum {
    BT_HFP_CALLBACK_UNREGISTERED = 0,
    BT_HFP_CALLBACK_REGISTERING,
    BT_HFP_CALLBACK_REGISTERED,
} bt_hfp_callback_registration_state_t;

typedef struct {
    platform_mutex_t lock;
    bool initialized;
    char peer_mac[BT_DUPLEX_MAC_STR_LEN];

    atomic_uint callback_registration_state;
    atomic_int last_error;
    atomic_bool accepting_incoming;
    atomic_uint generation;
    atomic_uint sync_conn_handle;
    atomic_uint preferred_frame_size;
    atomic_uint codec;
    atomic_uint active_callbacks;
    atomic_uint callback_last_us;

    bt_hfp_audio_counter64_t registration_failures;
    bt_hfp_audio_counter64_t activation_failures;
    bt_hfp_audio_counter64_t incoming_callbacks;
    bt_hfp_audio_counter64_t accepted_frames;
    bt_hfp_audio_counter64_t accepted_bytes;
    bt_hfp_audio_counter64_t dropped_frames;
    bt_hfp_audio_counter64_t dropped_bytes;
    bt_hfp_audio_counter64_t invalid_frames;
    bt_hfp_audio_counter64_t invalid_bytes;
    bt_hfp_audio_counter64_t inactive_frames;
    bt_hfp_audio_counter64_t inactive_bytes;
    bt_hfp_audio_counter64_t stale_handle_frames;
    bt_hfp_audio_counter64_t stale_handle_bytes;
    bt_hfp_audio_counter64_t bad_frames;
    bt_hfp_audio_counter64_t bad_bytes;
    bt_hfp_audio_counter64_t unsupported_codec_frames;
    bt_hfp_audio_counter64_t unsupported_codec_bytes;
    bt_hfp_audio_counter64_t ring_rejected_frames;
    bt_hfp_audio_counter64_t ring_rejected_bytes;
    bt_hfp_audio_counter64_t concealed_frames;
#ifdef UNIT_TEST
    bt_hfp_audio_platform_ops_t test_ops;
    bool test_ops_set;
#endif
} bt_hfp_audio_context_t;

static bt_hfp_audio_context_t s_audio;

/* These values describe the process lifetime, not one HFP profile lifecycle.
 * They intentionally live outside s_audio so verified profile teardown cannot
 * silently erase fields exposed as MAX_US_LIFETIME and
 * OVER_BUDGET_LIFETIME. */
static atomic_uint s_callback_max_us_lifetime = 0U;
static bt_hfp_audio_counter64_t s_callback_over_budget_lifetime = {
    .sequence = 0U,
    .low = 0U,
    .high = 0U,
};

/* ESP-IDF does not document a callback-serialization guarantee strong enough
 * for the custom 64-bit single-writer counters below. Reject overlap rather
 * than silently lose increments. The gate is nonblocking and callback-safe:
 * no allocation, wait, log, I2S call, or retry loop occurs on rejection. */
static atomic_flag s_callback_gate = ATOMIC_FLAG_INIT;
static atomic_uint s_callback_overlap_rejections = 0U;

/* Concealment state for the uplink, set up for the session's codec when it
 * is activated. Touched only inside the callback gate or with the callback
 * path stopped. */
static bt_hfp_plc_t s_plc;

static void counter64_init(bt_hfp_audio_counter64_t *counter)
{
    atomic_init(&counter->sequence, 0U);
    atomic_init(&counter->low, 0U);
    atomic_init(&counter->high, 0U);
}

/* This counter implementation is deliberately single-writer. The incoming
 * callback gate below enforces that contract for callback-owned counters. */
static void counter64_add(bt_hfp_audio_counter64_t *counter, uint64_t amount)
{
    (void)atomic_fetch_add_explicit(&counter->sequence, 1U,
                                    memory_order_acq_rel);
    uint64_t value =
        ((uint64_t)atomic_load_explicit(&counter->high,
                                        memory_order_relaxed) << 32U) |
        atomic_load_explicit(&counter->low, memory_order_relaxed);
    value += amount;
    atomic_store_explicit(&counter->low, (uint32_t)value,
                          memory_order_relaxed);
    atomic_store_explicit(&counter->high, (uint32_t)(value >> 32U),
                          memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&counter->sequence, 1U,
                                    memory_order_release);
}

static bool counter64_read(const bt_hfp_audio_counter64_t *counter,
                           uint64_t *value_out)
{
    enum { SNAPSHOT_RETRIES = 32 };
    for (unsigned attempt = 0; attempt < SNAPSHOT_RETRIES; ++attempt) {
        uint32_t before = atomic_load_explicit(&counter->sequence,
                                               memory_order_acquire);
        if ((before & 1U) != 0U) continue;
        uint32_t low = atomic_load_explicit(&counter->low,
                                            memory_order_relaxed);
        uint32_t high = atomic_load_explicit(&counter->high,
                                             memory_order_relaxed);
        uint32_t after = atomic_load_explicit(&counter->sequence,
                                              memory_order_acquire);
        if (before == after) {
            *value_out = ((uint64_t)high << 32U) | low;
            return true;
        }
    }
    return false;
}

static void counters_init(void)
{
#define INIT_COUNTER(name) counter64_init(&s_audio.name)
    INIT_COUNTER(registration_failures);
    INIT_COUNTER(activation_failures);
    INIT_COUNTER(incoming_callbacks);
    INIT_COUNTER(accepted_frames);
    INIT_COUNTER(accepted_bytes);
    INIT_COUNTER(dropped_frames);
    INIT_COUNTER(dropped_bytes);
    INIT_COUNTER(invalid_frames);
    INIT_COUNTER(invalid_bytes);
    INIT_COUNTER(inactive_frames);
    INIT_COUNTER(inactive_bytes);
    INIT_COUNTER(stale_handle_frames);
    INIT_COUNTER(stale_handle_bytes);
    INIT_COUNTER(bad_frames);
    INIT_COUNTER(bad_bytes);
    INIT_COUNTER(unsupported_codec_frames);
    INIT_COUNTER(unsupported_codec_bytes);
    INIT_COUNTER(ring_rejected_frames);
    INIT_COUNTER(ring_rejected_bytes);
    INIT_COUNTER(concealed_frames);
#undef INIT_COUNTER
}

static esp_err_t context_ensure(void)
{
    if (s_audio.initialized) return ESP_OK;
    platform_mutex_t lock = platform_mutex_create();
    if (lock == NULL) return ESP_ERR_NO_MEM;

#ifdef UNIT_TEST
    bt_hfp_audio_platform_ops_t saved_ops = s_audio.test_ops;
    bool saved_ops_set = s_audio.test_ops_set;
#endif
    memset(&s_audio, 0, sizeof(s_audio));
#ifdef UNIT_TEST
    s_audio.test_ops = saved_ops;
    s_audio.test_ops_set = saved_ops_set;
#endif
    s_audio.lock = lock;
    s_audio.initialized = true;
    atomic_init(&s_audio.callback_registration_state,
                (unsigned)BT_HFP_CALLBACK_UNREGISTERED);
    atomic_init(&s_audio.last_error, ESP_OK);
    atomic_init(&s_audio.accepting_incoming, false);
    atomic_init(&s_audio.generation, 0U);
    atomic_init(&s_audio.sync_conn_handle,
                (unsigned)BT_HFP_AUDIO_INVALID_SYNC_HANDLE);
    atomic_init(&s_audio.preferred_frame_size, 0U);
    atomic_init(&s_audio.codec, (unsigned)BT_HFP_CODEC_NONE);
    atomic_init(&s_audio.active_callbacks, 0U);
    atomic_init(&s_audio.callback_last_us, 0U);
    counters_init();
    return ESP_OK;
}

static esp_err_t audio_lock(void)
{
    if (!s_audio.initialized || s_audio.lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return platform_mutex_lock(s_audio.lock, PLATFORM_WAIT_FOREVER);
}

static esp_err_t audio_unlock(esp_err_t prior)
{
    esp_err_t err = platform_mutex_unlock(s_audio.lock);
    return prior != ESP_OK ? prior : err;
}

static int64_t platform_now_us(void)
{
#ifdef UNIT_TEST
    if (s_audio.test_ops_set && s_audio.test_ops.now_us != NULL) {
        return s_audio.test_ops.now_us();
    }
#endif
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    return 0;
#endif
}

#ifdef ESP_PLATFORM
static void production_incoming_callback(esp_hf_sync_conn_hdl_t sync_conn_hdl,
                                         esp_hf_audio_buff_t *audio_buf,
                                         bool bad_frame);
#endif

static esp_err_t platform_register_callback(void)
{
#ifdef UNIT_TEST
    if (s_audio.test_ops_set && s_audio.test_ops.register_callback != NULL) {
        return s_audio.test_ops.register_callback();
    }
#endif
#ifdef ESP_PLATFORM
    return esp_hf_ag_register_audio_data_callback(
        production_incoming_callback);
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static void copy_peer(char out[BT_DUPLEX_MAC_STR_LEN], const char *peer)
{
    size_t length = strlen(peer);
    if (length >= BT_DUPLEX_MAC_STR_LEN) length = BT_DUPLEX_MAC_STR_LEN - 1U;
    memcpy(out, peer, length);
    out[length] = '\0';
}

static bool same_peer(const char *lhs, const char *rhs)
{
    if (lhs == NULL || rhs == NULL) return false;
    for (size_t i = 0; i < BT_DUPLEX_MAC_STR_LEN - 1U; ++i) {
        if (tolower((unsigned char)lhs[i]) !=
            tolower((unsigned char)rhs[i])) {
            return false;
        }
    }
    return lhs[BT_DUPLEX_MAC_STR_LEN - 1U] == '\0' &&
           rhs[BT_DUPLEX_MAC_STR_LEN - 1U] == '\0';
}

/* The codec the snapshot's connected audio state carries, or NONE if the
 * state and codec fields disagree or audio is not connected. */
static bt_hfp_codec_t snapshot_connected_codec(
    const bt_duplex_snapshot_t *snapshot)
{
    if (snapshot->hfp_audio_state == BT_HFP_AUDIO_CONNECTED_CVSD &&
        snapshot->codec == BT_HFP_CODEC_CVSD) {
        return BT_HFP_CODEC_CVSD;
    }
    if (snapshot->hfp_audio_state == BT_HFP_AUDIO_CONNECTED_MSBC &&
        snapshot->codec == BT_HFP_CODEC_MSBC) {
        return BT_HFP_CODEC_MSBC;
    }
    return BT_HFP_CODEC_NONE;
}

static bool snapshot_is_audio_ready(const bt_duplex_snapshot_t *snapshot)
{
    return snapshot->peer_valid && snapshot->session_generation != 0U &&
           snapshot->hfp_profile_state == BT_HFP_PROFILE_SLC_CONNECTED &&
           snapshot_connected_codec(snapshot) != BT_HFP_CODEC_NONE &&
           snapshot->i2s_state == BT_HFP_I2S_RUNNING;
}

esp_err_t bt_hfp_audio_register_callback(void)
{
    esp_err_t err = context_ensure();
    if (err != ESP_OK) return err;

    unsigned state = atomic_load_explicit(
        &s_audio.callback_registration_state, memory_order_acquire);
    if (state == (unsigned)BT_HFP_CALLBACK_REGISTERED) return ESP_OK;

    unsigned expected = (unsigned)BT_HFP_CALLBACK_UNREGISTERED;
    if (!atomic_compare_exchange_strong_explicit(
            &s_audio.callback_registration_state, &expected,
            (unsigned)BT_HFP_CALLBACK_REGISTERING,
            memory_order_acq_rel, memory_order_acquire)) {
        return expected == (unsigned)BT_HFP_CALLBACK_REGISTERED
            ? ESP_OK : ESP_ERR_INVALID_STATE;
    }

    err = platform_register_callback();
    if (err == ESP_OK) {
        atomic_store_explicit(&s_audio.last_error, ESP_OK,
                              memory_order_relaxed);
        atomic_store_explicit(
            &s_audio.callback_registration_state,
            (unsigned)BT_HFP_CALLBACK_REGISTERED, memory_order_release);
        return ESP_OK;
    }

    counter64_add(&s_audio.registration_failures, 1U);
    atomic_store_explicit(&s_audio.last_error, err, memory_order_relaxed);
    atomic_store_explicit(
        &s_audio.callback_registration_state,
        (unsigned)BT_HFP_CALLBACK_UNREGISTERED, memory_order_release);
    return err;
}

void bt_hfp_audio_profile_stopping(void)
{
    atomic_store_explicit(&s_audio.accepting_incoming, false,
                          memory_order_release);
    atomic_store_explicit(&s_audio.generation, 0U, memory_order_release);
    atomic_store_explicit(&s_audio.sync_conn_handle,
                          (unsigned)BT_HFP_AUDIO_INVALID_SYNC_HANDLE,
                          memory_order_release);
    atomic_store_explicit(&s_audio.preferred_frame_size, 0U,
                          memory_order_release);
    atomic_store_explicit(&s_audio.codec, (unsigned)BT_HFP_CODEC_NONE,
                          memory_order_release);
}

esp_err_t bt_hfp_audio_apply_duplex_state(
    const bt_duplex_snapshot_t *snapshot,
    const char *event_peer_mac,
    uint16_t sync_conn_handle,
    uint16_t preferred_frame_size)
{
    if (snapshot == NULL || event_peer_mac == NULL) return ESP_ERR_INVALID_ARG;
    esp_err_t err = context_ensure();
    if (err != ESP_OK) return err;

    if (!snapshot->peer_valid ||
        strlen(event_peer_mac) != BT_DUPLEX_MAC_STR_LEN - 1U ||
        !same_peer(snapshot->peer_mac, event_peer_mac)) {
        counter64_add(&s_audio.activation_failures, 1U);
        atomic_store_explicit(&s_audio.last_error, ESP_ERR_INVALID_STATE,
                              memory_order_relaxed);
        return ESP_ERR_INVALID_STATE;
    }

    /* Only an event for the bound peer may alter the fast callback gate. A
     * wrong-peer event is rejected above without disrupting valid audio. */
    bt_hfp_audio_profile_stopping();

    if (snapshot->hfp_audio_state != BT_HFP_AUDIO_CONNECTED_CVSD &&
        snapshot->hfp_audio_state != BT_HFP_AUDIO_CONNECTED_MSBC) {
        return ESP_OK;
    }
    if (sync_conn_handle == BT_HFP_AUDIO_INVALID_SYNC_HANDLE) {
        counter64_add(&s_audio.activation_failures, 1U);
        atomic_store_explicit(&s_audio.last_error, ESP_ERR_INVALID_ARG,
                              memory_order_relaxed);
        return ESP_ERR_INVALID_ARG;
    }
    if (!snapshot_is_audio_ready(snapshot) ||
        atomic_load_explicit(&s_audio.callback_registration_state,
                             memory_order_acquire) !=
            (unsigned)BT_HFP_CALLBACK_REGISTERED) {
        counter64_add(&s_audio.activation_failures, 1U);
        atomic_store_explicit(&s_audio.last_error, ESP_ERR_INVALID_STATE,
                              memory_order_relaxed);
        return ESP_ERR_INVALID_STATE;
    }

    const bt_hfp_codec_t codec = snapshot_connected_codec(snapshot);
    if (codec == BT_HFP_CODEC_MSBC) {
        /* The gate is closed (profile_stopping above), so no callback is
         * decoding while the filter state is cleared. */
        bt_hfp_plc_reset(&s_plc);
        err = bt_hfp_msbc_decoder_reset();
        if (err != ESP_OK) {
            counter64_add(&s_audio.activation_failures, 1U);
            atomic_store_explicit(&s_audio.last_error, err,
                                  memory_order_relaxed);
            return err;
        }
    } else {
        bt_hfp_plc_reset_narrowband(&s_plc);
    }

    err = audio_lock();
    if (err != ESP_OK) return err;
    copy_peer(s_audio.peer_mac, snapshot->peer_mac);
    atomic_store_explicit(&s_audio.last_error, ESP_OK, memory_order_relaxed);
    atomic_store_explicit(&s_audio.generation, snapshot->session_generation,
                          memory_order_release);
    atomic_store_explicit(&s_audio.sync_conn_handle, sync_conn_handle,
                          memory_order_release);
    atomic_store_explicit(&s_audio.preferred_frame_size, preferred_frame_size,
                          memory_order_release);
    atomic_store_explicit(&s_audio.codec, (unsigned)codec,
                          memory_order_release);
    atomic_store_explicit(&s_audio.accepting_incoming, true,
                          memory_order_release);
    return audio_unlock(ESP_OK);
}

static void atomic_uint_increment_saturating(atomic_uint *counter)
{
    unsigned current = atomic_load_explicit(counter, memory_order_relaxed);
    while (current != UINT_MAX &&
           !atomic_compare_exchange_weak_explicit(
               counter, &current, current + 1U, memory_order_relaxed,
               memory_order_relaxed)) {
    }
}

static bool callback_try_enter(void)
{
    /* Increment before acquiring the gate so teardown cannot observe zero
     * callbacks during the small gate-acquisition window. */
    atomic_fetch_add_explicit(&s_audio.active_callbacks, 1U,
                              memory_order_acq_rel);
    if (atomic_flag_test_and_set_explicit(&s_callback_gate,
                                          memory_order_acquire)) {
        atomic_uint_increment_saturating(&s_callback_overlap_rejections);
        atomic_fetch_sub_explicit(&s_audio.active_callbacks, 1U,
                                  memory_order_acq_rel);
        return false;
    }
    return true;
}

static void callback_exit(void)
{
    atomic_flag_clear_explicit(&s_callback_gate, memory_order_release);
    atomic_fetch_sub_explicit(&s_audio.active_callbacks, 1U,
                              memory_order_acq_rel);
}

static void update_max_duration(uint32_t duration_us)
{
    atomic_store_explicit(&s_audio.callback_last_us, duration_us,
                          memory_order_relaxed);
    uint32_t current = atomic_load_explicit(&s_callback_max_us_lifetime,
                                            memory_order_relaxed);
    while (duration_us > current &&
           !atomic_compare_exchange_weak_explicit(
               &s_callback_max_us_lifetime, &current, duration_us,
               memory_order_relaxed, memory_order_relaxed)) {
    }
    if (duration_us > BT_HFP_AUDIO_CALLBACK_BUDGET_US) {
        counter64_add(&s_callback_over_budget_lifetime, 1U);
    }
}

static void record_drop(bt_hfp_audio_counter64_t *frame_counter,
                        bt_hfp_audio_counter64_t *byte_counter,
                        size_t bytes)
{
    counter64_add(frame_counter, 1U);
    counter64_add(byte_counter, bytes);
    counter64_add(&s_audio.dropped_frames, 1U);
    counter64_add(&s_audio.dropped_bytes, bytes);
}

/* A callback that brought no usable frame is still 7.5 ms of the call. Fill
 * it with concealment audio so the mic output does not gap. The session is
 * re-checked here because this is reached from the early reject paths too;
 * for any other handle or state it does nothing. */
static void conceal_gap(uint16_t sync_conn_handle)
{
    if (!atomic_load_explicit(&s_audio.accepting_incoming,
                              memory_order_acquire)) {
        return;
    }
    uint32_t generation = atomic_load_explicit(&s_audio.generation,
                                               memory_order_acquire);
    if (generation == 0U ||
        sync_conn_handle != atomic_load_explicit(&s_audio.sync_conn_handle,
                                                 memory_order_acquire)) {
        return;
    }
    unsigned codec = atomic_load_explicit(&s_audio.codec,
                                          memory_order_acquire);
    int16_t pcm[BT_HFP_MSBC_FRAME_SAMPLES];
    bool queued;
    if (codec == (unsigned)BT_HFP_CODEC_MSBC) {
        /* The decoder's answer to the zero frame doubles as the output
         * buffer. */
        if (!bt_hfp_msbc_decode_zero_frame(pcm)) memset(pcm, 0, sizeof(pcm));
        if (!bt_hfp_plc_bad_frame(&s_plc, pcm, pcm)) return;
        queued = hfp_i2s_output_push_pcm16k(pcm, BT_HFP_MSBC_FRAME_SAMPLES,
                                            generation);
    } else if (codec == (unsigned)BT_HFP_CODEC_CVSD) {
        /* The controller decodes CVSD, so there is no decoder tail to blend
         * from. Nothing is concealed until a full-length frame has been
         * seen (see the good-frame path). */
        if (!bt_hfp_plc_bad_frame(&s_plc, NULL, pcm)) return;
        queued = hfp_i2s_output_push_cvsd(
            pcm, BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES, generation);
    } else {
        return;
    }
    if (queued) counter64_add(&s_audio.concealed_frames, 1U);
}

static void process_incoming(uint16_t sync_conn_handle,
                             const uint8_t *data,
                             size_t data_len,
                             size_t buffer_capacity,
                             bool bad_frame)
{
    counter64_add(&s_audio.incoming_callbacks, 1U);

    /* Codec-independent bounds first; the exact size rule depends on the
     * codec and is applied once the session's codec is known. */
    if (data == NULL || data_len == 0U || data_len > buffer_capacity ||
        data_len > HFP_I2S_CVSD_MAX_INPUT_SAMPLES * sizeof(int16_t)) {
        record_drop(&s_audio.invalid_frames, &s_audio.invalid_bytes, data_len);
        conceal_gap(sync_conn_handle);
        goto out;
    }

    if (!atomic_load_explicit(&s_audio.accepting_incoming,
                              memory_order_acquire)) {
        record_drop(&s_audio.inactive_frames, &s_audio.inactive_bytes,
                    data_len);
        goto out;
    }

    uint32_t generation = atomic_load_explicit(&s_audio.generation,
                                               memory_order_acquire);
    uint32_t expected_handle = atomic_load_explicit(&s_audio.sync_conn_handle,
                                                    memory_order_acquire);
    bt_hfp_codec_t codec = (bt_hfp_codec_t)atomic_load_explicit(
        &s_audio.codec, memory_order_acquire);
    if (!atomic_load_explicit(&s_audio.accepting_incoming,
                              memory_order_acquire) ||
        generation == 0U) {
        record_drop(&s_audio.inactive_frames, &s_audio.inactive_bytes,
                    data_len);
        goto out;
    }
    if (sync_conn_handle != expected_handle) {
        record_drop(&s_audio.stale_handle_frames,
                    &s_audio.stale_handle_bytes, data_len);
        goto out;
    }
    if (codec != BT_HFP_CODEC_CVSD && codec != BT_HFP_CODEC_MSBC) {
        record_drop(&s_audio.unsupported_codec_frames,
                    &s_audio.unsupported_codec_bytes, data_len);
        goto out;
    }
    /* CVSD arrives as whole 16-bit PCM samples; mSBC as one encoded frame. */
    if (codec == BT_HFP_CODEC_CVSD
            ? (data_len % sizeof(int16_t)) != 0U
            : (!bad_frame && (data_len < BT_HFP_MSBC_FRAME_BYTES ||
                              data_len > BT_HFP_MSBC_RX_MAX_BYTES))) {
        record_drop(&s_audio.invalid_frames, &s_audio.invalid_bytes, data_len);
        conceal_gap(sync_conn_handle);
        goto out;
    }
    if (bad_frame) {
        record_drop(&s_audio.bad_frames, &s_audio.bad_bytes, data_len);
        conceal_gap(sync_conn_handle);
        goto out;
    }

    /* One 240-byte array serves both codecs: the CVSD samples copied to an
     * aligned buffer, or the 120 samples one mSBC frame decodes to. */
    int16_t pcm[HFP_I2S_CVSD_MAX_INPUT_SAMPLES];
    bool queued;
    if (codec == BT_HFP_CODEC_CVSD) {
        memcpy(pcm, data, data_len);
        if (data_len == BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES * sizeof(pcm[0])) {
            bt_hfp_plc_good_frame(&s_plc, pcm, pcm);
        } else {
            /* Concealment works in whole 7.5 ms frames, which is what the
             * ESP32 controller delivers. Any other length passes through
             * and concealment starts over. */
            bt_hfp_plc_reset_narrowband(&s_plc);
        }
        queued = hfp_i2s_output_push_cvsd(pcm, data_len / sizeof(pcm[0]),
                                          generation);
    } else {
        const uint8_t *frame = bt_hfp_msbc_find_frame(data, data_len);
        if (frame == NULL ||
            !bt_hfp_msbc_decode(frame, BT_HFP_MSBC_FRAME_BYTES, pcm)) {
            /* The baseband passed it, the decoder did not: corrupt payload. */
            record_drop(&s_audio.bad_frames, &s_audio.bad_bytes, data_len);
            conceal_gap(sync_conn_handle);
            goto out;
        }
        bt_hfp_plc_good_frame(&s_plc, pcm, pcm);
        queued = hfp_i2s_output_push_pcm16k(pcm, BT_HFP_MSBC_FRAME_SAMPLES,
                                            generation);
    }
    if (!queued) {
        record_drop(&s_audio.ring_rejected_frames,
                    &s_audio.ring_rejected_bytes, data_len);
        goto out;
    }
    counter64_add(&s_audio.accepted_frames, 1U);
    counter64_add(&s_audio.accepted_bytes, data_len);

out:
    return;
}

#ifdef UNIT_TEST
static void handle_incoming_timed(uint16_t sync_conn_handle,
                                  const uint8_t *data,
                                  size_t data_len,
                                  size_t buffer_capacity,
                                  bool bad_frame)
{
    if (!callback_try_enter()) return;
    int64_t started = platform_now_us();
    process_incoming(sync_conn_handle, data, data_len, buffer_capacity,
                     bad_frame);
    int64_t finished = platform_now_us();
    uint32_t duration = 0U;
    if (finished > started) {
        uint64_t delta = (uint64_t)(finished - started);
        duration = delta > UINT32_MAX ? UINT32_MAX : (uint32_t)delta;
    }
    update_max_duration(duration);
    callback_exit();
}
#endif

#ifdef ESP_PLATFORM
static void production_incoming_callback(esp_hf_sync_conn_hdl_t sync_conn_hdl,
                                         esp_hf_audio_buff_t *audio_buf,
                                         bool bad_frame)
{
    /* Every SCO frame, good or bad, is one tick of the link's clock: it paces
     * the downlink sender. Two atomic stores and a task notification. */
    bt_hfp_downlink_note_incoming(
        sync_conn_hdl,
        (uint16_t)atomic_load_explicit(&s_audio.preferred_frame_size,
                                       memory_order_relaxed),
        audio_buf != NULL ? audio_buf->data_len : 0U);
    if (!callback_try_enter()) {
        if (audio_buf != NULL) {
            /* Required by the ESP-IDF HCI callback ownership contract even
             * when this application rejects an overlapping callback. */
            esp_hf_ag_audio_buff_free(audio_buf);
        }
        return;
    }
    int64_t started = platform_now_us();
    if (audio_buf == NULL) {
        process_incoming(sync_conn_hdl, NULL, 0U, 0U, bad_frame);
    } else {
        process_incoming(sync_conn_hdl, audio_buf->data, audio_buf->data_len,
                         audio_buf->buff_size, bad_frame);
        /* Required by ESP-IDF v5.5.1's modern HCI callback contract. This is
         * release of a stack-owned buffer, not application heap allocation. */
        esp_hf_ag_audio_buff_free(audio_buf);
    }
    int64_t finished = platform_now_us();
    uint32_t duration = 0U;
    if (finished > started) {
        uint64_t delta = (uint64_t)(finished - started);
        duration = delta > UINT32_MAX ? UINT32_MAX : (uint32_t)delta;
    }
    update_max_duration(duration);
    callback_exit();
}
#endif

esp_err_t bt_hfp_audio_get_snapshot(bt_hfp_audio_snapshot_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    esp_err_t err = audio_lock();
    if (err != ESP_OK) return err;
    memset(out, 0, sizeof(*out));
    out->initialized = s_audio.initialized;
    out->callback_registered = atomic_load_explicit(
        &s_audio.callback_registration_state, memory_order_acquire) ==
        (unsigned)BT_HFP_CALLBACK_REGISTERED;
    out->accepting_incoming = atomic_load_explicit(
        &s_audio.accepting_incoming, memory_order_acquire);
    out->generation = atomic_load_explicit(&s_audio.generation,
                                           memory_order_acquire);
    out->sync_conn_handle = (uint16_t)atomic_load_explicit(
        &s_audio.sync_conn_handle, memory_order_acquire);
    out->preferred_frame_size = (uint16_t)atomic_load_explicit(
        &s_audio.preferred_frame_size, memory_order_acquire);
    out->codec = (bt_hfp_codec_t)atomic_load_explicit(
        &s_audio.codec, memory_order_acquire);
    memcpy(out->peer_mac, s_audio.peer_mac, sizeof(out->peer_mac));
    out->callback_last_us = atomic_load_explicit(&s_audio.callback_last_us,
                                                 memory_order_relaxed);
    out->callback_max_us = atomic_load_explicit(&s_callback_max_us_lifetime,
                                                memory_order_relaxed);
    out->active_callbacks = atomic_load_explicit(&s_audio.active_callbacks,
                                                 memory_order_acquire);
    out->callback_overlap_rejections = atomic_load_explicit(
        &s_callback_overlap_rejections, memory_order_relaxed);
    out->last_error = atomic_load_explicit(&s_audio.last_error,
                                           memory_order_relaxed);
#define READ_COUNTER(name) \
    if (!counter64_read(&s_audio.name, &out->name)) err = ESP_ERR_TIMEOUT
    READ_COUNTER(registration_failures);
    READ_COUNTER(activation_failures);
    READ_COUNTER(incoming_callbacks);
    READ_COUNTER(accepted_frames);
    READ_COUNTER(accepted_bytes);
    READ_COUNTER(dropped_frames);
    READ_COUNTER(dropped_bytes);
    READ_COUNTER(invalid_frames);
    READ_COUNTER(invalid_bytes);
    READ_COUNTER(inactive_frames);
    READ_COUNTER(inactive_bytes);
    READ_COUNTER(stale_handle_frames);
    READ_COUNTER(stale_handle_bytes);
    READ_COUNTER(bad_frames);
    READ_COUNTER(bad_bytes);
    READ_COUNTER(unsupported_codec_frames);
    READ_COUNTER(unsupported_codec_bytes);
    READ_COUNTER(ring_rejected_frames);
    READ_COUNTER(ring_rejected_bytes);
    READ_COUNTER(concealed_frames);
#undef READ_COUNTER
    if (!counter64_read(&s_callback_over_budget_lifetime,
                        &out->callback_over_budget)) {
        err = ESP_ERR_TIMEOUT;
    }
    return audio_unlock(err);
}

esp_err_t bt_hfp_audio_cleanup_after_stack_shutdown(void)
{
    if (!s_audio.initialized) return ESP_OK;
    bt_hfp_audio_profile_stopping();
    if (atomic_load_explicit(&s_audio.active_callbacks,
                             memory_order_acquire) != 0U) {
        return ESP_ERR_INVALID_STATE;
    }
    platform_mutex_t lock = s_audio.lock;
#ifdef UNIT_TEST
    bt_hfp_audio_platform_ops_t saved_ops = s_audio.test_ops;
    bool saved_ops_set = s_audio.test_ops_set;
#endif
    memset(&s_audio, 0, sizeof(s_audio));
#ifdef UNIT_TEST
    s_audio.test_ops = saved_ops;
    s_audio.test_ops_set = saved_ops_set;
#endif
    platform_mutex_delete(lock);
    return ESP_OK;
}

#ifdef UNIT_TEST
esp_err_t bt_hfp_audio_test_set_platform_ops(
    const bt_hfp_audio_platform_ops_t *ops)
{
    if (ops == NULL || ops->register_callback == NULL || ops->now_us == NULL ||
        s_audio.initialized) {
        return ESP_ERR_INVALID_ARG;
    }
    s_audio.test_ops = *ops;
    s_audio.test_ops_set = true;
    return ESP_OK;
}

void bt_hfp_audio_test_reset(void)
{
    (void)bt_hfp_audio_cleanup_after_stack_shutdown();
    memset(&s_audio, 0, sizeof(s_audio));
    atomic_store_explicit(&s_callback_max_us_lifetime, 0U,
                          memory_order_relaxed);
    atomic_store_explicit(&s_callback_overlap_rejections, 0U,
                          memory_order_relaxed);
    atomic_flag_clear_explicit(&s_callback_gate, memory_order_release);
    counter64_init(&s_callback_over_budget_lifetime);
}

void bt_hfp_audio_test_handle_incoming(uint16_t sync_conn_handle,
                                       const uint8_t *data,
                                       size_t data_len,
                                       size_t buffer_capacity,
                                       bool bad_frame)
{
    handle_incoming_timed(sync_conn_handle, data, data_len, buffer_capacity,
                          bad_frame);
}

void bt_hfp_audio_test_record_callback_duration(uint32_t duration_us)
{
    update_max_duration(duration_us);
}
#endif
