#include "bt_hfp_downlink.h"

/* The whole sender is real-stack only: the mock-stack device image and the
 * host builds use the inline stubs in bt_hfp_downlink.h. */
#if BT_MANAGER_REAL_STACK

#include "bt_hfp_sco_raw.h"

#include <stdatomic.h>
#include <string.h>

#include "audio_processor.h"
#include "bt_duplex_state.h"
#include "bt_hfp_msbc.h"
#include "esp_a2dp_api.h"
#include "esp_hf_ag_api.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hfp_downlink.h"

#define DL_TAG "BT_HFP_DL"
#define DL_TASK_STACK_BYTES 4096U
/* Above the audio engine so a 7.5 ms SCO frame is not held up by it; the work
 * per tick is short and bounded. */
#define DL_TASK_PRIORITY 12U
/* Sender wakes without a usable frame size before the call is reported as
 * having no downlink (about a quarter of a second). */
#define DL_NO_FRAME_SIZE_REPORT_TICKS 64U
/* Health text for a call whose link cannot carry our audio. */
#define DL_NO_FRAME_SIZE_TEXT "HFP downlink unavailable: no SCO transmit frame size"
/* Health text that marks a DEGRADED state as ours to clear. */
#define DL_UNDERRUN_TEXT "HFP downlink underrun"

typedef struct {
    atomic_uintptr_t task;
    atomic_bool enabled;
    atomic_uint generation;
    atomic_uint sync_conn_handle;
    atomic_uint preferred_frame_size;
    /* Length of the last incoming SCO frame that carried data. */
    atomic_uint incoming_frame_bytes;
    /* HFP PCM rate of the running session: 8000 (CVSD) or 16000 (mSBC). */
    atomic_uint codec_rate_hz;
    /* Set when a session ends so the sender task clears an alert it raised;
     * the task owns all health reporting. */
    atomic_bool alert_clear_pending;
    atomic_uint alert_generation;
    bool alert_raised; /* sender task only */
    /* Generation already reported as having no transmit frame size; sender
     * task only. */
    uint32_t no_frame_size_generation;
    /* Sender wakes of no_frame_size_pending_generation that had no size. */
    uint32_t no_frame_size_pending_generation;
    uint32_t no_frame_size_ticks;
    /* Generation already logged as using the raw send; sender task only. */
    uint32_t raw_generation;
    /* Written by the sender task (start_failures by the policy caller), read
     * by get_stats. */
    atomic_uint_least64_t ticks;
    atomic_uint_least64_t idle_ticks;
    atomic_uint_least64_t sent_frames;
    atomic_uint_least64_t sent_bytes;
    atomic_uint_least64_t alloc_failures;
    atomic_uint_least64_t send_failures;
    atomic_uint_least64_t frame_failures;
    atomic_uint_least64_t start_failures;
} bt_hfp_downlink_context_t;

static bt_hfp_downlink_context_t s_ctx;

static void bump(atomic_uint_least64_t *counter, uint64_t amount)
{
    (void)atomic_fetch_add_explicit(counter, amount, memory_order_relaxed);
}

/* CVSD frame size in bytes of 16-bit PCM, as the stack gave it in
 * ESP_HF_AUDIO_STATE_EVT, or 0 when nothing may be sent.
 *
 * The size must be the stack's own. On a plain SCO link (HV packets, which a
 * peer gets by accepting the call the pre-eSCO way; seen with PulseAudio's
 * HSP headset role) Bluedroid reports a transmit packet length of 0, and its
 * CVSD send path, bta_ag_sco_data_send_cvsd(), cuts our buffer into chunks
 * of that length in a loop that then never ends: it floods the controller
 * with empty SCO packets until the interrupt watchdog resets the chip
 * (ESP-IDF v6.1). So with no size there is no safe send through the
 * hands-free API at all, whatever length we pick; see raw_cvsd_frame_bytes_now()
 * for what is done instead. */
static size_t cvsd_frame_bytes_now(void)
{
    const size_t bytes = atomic_load_explicit(&s_ctx.preferred_frame_size,
                                              memory_order_relaxed);
    if (bytes == 0U || bytes > HFP_DOWNLINK_MAX_FRAME_BYTES ||
        (bytes % sizeof(int16_t)) != 0U) {
        return 0U;
    }
    return bytes;
}

/* Frame size for a link the stack gave no size for, sent with
 * bt_hfp_sco_raw_send(), or 0 when that is not possible either.
 *
 * SCO is symmetric, so what the peer's frames look like when they reach us
 * is what ours must look like: on an HV3 link frames arrive as 60 bytes (30
 * samples, 3.75 ms), one per sender wake. */
static size_t raw_cvsd_frame_bytes_now(void)
{
    if (!bt_hfp_sco_raw_available()) return 0U;
    const size_t bytes = atomic_load_explicit(&s_ctx.incoming_frame_bytes,
                                              memory_order_relaxed);
    if (bytes == 0U || bytes > HFP_DOWNLINK_MAX_FRAME_BYTES ||
        (bytes % sizeof(int16_t)) != 0U) {
        return 0U;
    }
    return bytes;
}

/* Say once per call that it has no downlink. Sender task only. The health
 * state is left for the next session to reset: this call stays one-way. */
static void report_no_frame_size(uint32_t generation)
{
    if (s_ctx.no_frame_size_generation == generation) return;
    /* The first frames of a call can arrive empty, before any length is
     * known; that is not yet a link we cannot send on. */
    if (s_ctx.no_frame_size_pending_generation != generation) {
        s_ctx.no_frame_size_pending_generation = generation;
        s_ctx.no_frame_size_ticks = 0U;
    }
    if (++s_ctx.no_frame_size_ticks < DL_NO_FRAME_SIZE_REPORT_TICKS) return;
    s_ctx.no_frame_size_generation = generation;
    ESP_LOGW(DL_TAG, "no downlink for this call (gen %u): the SCO link "
             "reports no usable transmit frame size (%u); mic audio only",
             (unsigned)generation,
             (unsigned)atomic_load_explicit(&s_ctx.preferred_frame_size,
                                            memory_order_relaxed));
    static bt_duplex_snapshot_t snapshot; /* off the task stack */
    if (bt_duplex_get_snapshot(&snapshot) == ESP_OK && snapshot.peer_valid &&
        snapshot.session_generation == generation &&
        snapshot.health == BT_AUDIO_HEALTH_OK) {
        (void)bt_duplex_set_health(generation, snapshot.peer_mac,
                                   BT_AUDIO_HEALTH_DEGRADED,
                                   ESP_ERR_NOT_SUPPORTED,
                                   DL_NO_FRAME_SIZE_TEXT);
    }
}

/* Raise or clear the duplex health state for a downlink underrun. Runs on the
 * sender task only. An alert never overrides another health state, and only
 * a DEGRADED state that still carries our text is cleared. */
static void report_underrun_alert(bool raised, uint32_t generation)
{
    static bt_duplex_snapshot_t snapshot; /* off the task stack */
    if (bt_duplex_get_snapshot(&snapshot) != ESP_OK || !snapshot.peer_valid ||
        snapshot.session_generation != generation) {
        s_ctx.alert_raised = false;
        return;
    }
    if (raised) {
        ESP_LOGW(DL_TAG, "downlink underrun: %u frames in a row without "
                 "enough playback audio", HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
        if (snapshot.health == BT_AUDIO_HEALTH_OK &&
            bt_duplex_set_health(generation, snapshot.peer_mac,
                                 BT_AUDIO_HEALTH_DEGRADED, ESP_ERR_TIMEOUT,
                                 DL_UNDERRUN_TEXT) == ESP_OK) {
            s_ctx.alert_raised = true;
        }
        return;
    }
    if (s_ctx.alert_raised) {
        s_ctx.alert_raised = false;
        ESP_LOGI(DL_TAG, "downlink underrun cleared");
        if (snapshot.health == BT_AUDIO_HEALTH_DEGRADED &&
            strcmp(snapshot.last_error_text, DL_UNDERRUN_TEXT) == 0) {
            (void)bt_duplex_set_health(generation, snapshot.peer_mac,
                                       BT_AUDIO_HEALTH_OK, ESP_OK, NULL);
        }
    }
}

static void poll_underrun_alert(uint32_t generation)
{
    switch (hfp_downlink_take_alert(generation)) {
    case HFP_DOWNLINK_ALERT_UNDERRUN:
        atomic_store_explicit(&s_ctx.alert_generation, generation,
                              memory_order_relaxed);
        report_underrun_alert(true, generation);
        break;
    case HFP_DOWNLINK_ALERT_RECOVERED:
        report_underrun_alert(false, generation);
        break;
    case HFP_DOWNLINK_ALERT_NONE:
    default:
        break;
    }
}

static void send_one_frame_inner(uint32_t missed_slots, uint32_t *generation_out);

static void send_one_frame(uint32_t missed_slots)
{
    uint32_t generation = 0U;
    send_one_frame_inner(missed_slots, &generation);
    if (generation != 0U) poll_underrun_alert(generation);
}

/* generation_out is set only when the tick ran against a live session. */
static void send_one_frame_inner(uint32_t missed_slots,
                                 uint32_t *generation_out)
{
    uint32_t generation = 0U;
    if (!atomic_load_explicit(&s_ctx.enabled, memory_order_acquire) ||
        !hfp_downlink_is_active(&generation)) {
        bump(&s_ctx.idle_ticks, 1U);
        if (atomic_exchange_explicit(&s_ctx.alert_clear_pending, false,
                                     memory_order_acq_rel)) {
            report_underrun_alert(false, (uint32_t)atomic_load_explicit(
                &s_ctx.alert_generation, memory_order_relaxed));
        }
        return;
    }
    *generation_out = generation;
    if (missed_slots > 0U) {
        (void)hfp_downlink_note_skipped_frames(missed_slots, generation);
    }

    /* CVSD goes out as PCM in the frame size the stack prefers. mSBC goes
     * out as one encoded 57-byte frame made from 120 samples (240 bytes) of
     * 16 kHz PCM; the stack adds the H2 header. */
    const bool msbc = atomic_load_explicit(&s_ctx.codec_rate_hz,
                                           memory_order_relaxed) ==
                      BT_HFP_MSBC_SAMPLE_RATE_HZ;
    size_t pcm_bytes = msbc
        ? BT_HFP_MSBC_FRAME_SAMPLES * sizeof(int16_t) : cvsd_frame_bytes_now();
    bool raw = false;
    if (pcm_bytes == 0U && !msbc) {
        pcm_bytes = raw_cvsd_frame_bytes_now();
        raw = pcm_bytes != 0U;
        if (raw && s_ctx.raw_generation != generation) {
            s_ctx.raw_generation = generation;
            ESP_LOGI(DL_TAG, "plain SCO link (gen %u): sending %u-byte frames "
                     "directly, past the stack's packetiser",
                     (unsigned)generation, (unsigned)pcm_bytes);
        }
    }
    if (pcm_bytes == 0U) {
        report_no_frame_size(generation);
        bump(&s_ctx.frame_failures, 1U);
        return;
    }
    const size_t frame_bytes = msbc ? BT_HFP_MSBC_FRAME_BYTES : pcm_bytes;
    /* A source error still leaves whatever is queued; the frame below is
     * padded with counted silence if that is not enough. */
    (void)hfp_downlink_pump(audio_processor_read, pcm_bytes, generation);

    esp_hf_audio_buff_t *buffer =
        esp_hf_ag_audio_buff_alloc((uint16_t)frame_bytes);
    if (buffer == NULL) {
        bump(&s_ctx.alloc_failures, 1U);
        return;
    }
    static int16_t msbc_pcm[BT_HFP_MSBC_FRAME_SAMPLES]; /* sender task only */
    uint8_t *pcm_dst = msbc ? (uint8_t *)msbc_pcm : buffer->data;
    if (hfp_downlink_read_frame(pcm_dst, pcm_bytes, generation, NULL) !=
            ESP_OK ||
        (msbc && !bt_hfp_msbc_encode(msbc_pcm, buffer->data))) {
        /* The session ended between the checks above and here, or the
         * encoder refused the frame. */
        esp_hf_ag_audio_buff_free(buffer);
        bump(&s_ctx.frame_failures, 1U);
        return;
    }
    buffer->data_len = (uint16_t)frame_bytes;
    const uint16_t handle = (uint16_t)atomic_load_explicit(
        &s_ctx.sync_conn_handle, memory_order_relaxed);
    if (raw) {
        /* Consumes the buffer either way. */
        if (!bt_hfp_sco_raw_send(handle, buffer)) {
            bump(&s_ctx.send_failures, 1U);
            return;
        }
    } else if (esp_hf_ag_audio_data_send(handle, buffer) != ESP_OK) {
        /* On failure the buffer is still ours. */
        esp_hf_ag_audio_buff_free(buffer);
        bump(&s_ctx.send_failures, 1U);
        return;
    }
    bump(&s_ctx.sent_frames, 1U);
    bump(&s_ctx.sent_bytes, frame_bytes);
}

static void sender_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* One frame per wake. Notifications that pile up while this task is
         * busy collapse into one: a late frame is skipped, not sent in a
         * burst the controller would have to queue. */
        const uint32_t slots = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bump(&s_ctx.ticks, 1U);
        send_one_frame(slots > 1U ? slots - 1U : 0U);
    }
}

static bool ensure_task(void)
{
    if (atomic_load_explicit(&s_ctx.task, memory_order_acquire) != 0U) {
        return true;
    }
    if (hfp_downlink_init() != ESP_OK) return false;
    TaskHandle_t task = NULL;
    if (xTaskCreate(sender_task, "hfp_dl_tx", DL_TASK_STACK_BYTES, NULL,
                    DL_TASK_PRIORITY, &task) != pdPASS) {
        return false;
    }
    atomic_store_explicit(&s_ctx.task, (uintptr_t)task, memory_order_release);
    return true;
}

void bt_hfp_downlink_set_enabled(bool enabled, uint32_t generation,
                                 uint32_t codec_rate_hz)
{
    const bool was_enabled =
        atomic_load_explicit(&s_ctx.enabled, memory_order_acquire);
    const uint32_t old_generation =
        atomic_load_explicit(&s_ctx.generation, memory_order_acquire);

    if (!enabled) {
        if (was_enabled) {
            atomic_store_explicit(&s_ctx.enabled, false, memory_order_release);
            hfp_downlink_stop();
            ESP_LOGI(DL_TAG, "downlink stopped (gen %u)",
                     (unsigned)old_generation);
            /* Let the sender task clear an underrun alert it raised. */
            atomic_store_explicit(&s_ctx.alert_clear_pending, true,
                                  memory_order_release);
            TaskHandle_t task = (TaskHandle_t)atomic_load_explicit(
                &s_ctx.task, memory_order_acquire);
            if (task != NULL) (void)xTaskNotifyGive(task);
        }
        return;
    }
    if (was_enabled && old_generation == generation &&
        atomic_load_explicit(&s_ctx.codec_rate_hz, memory_order_relaxed) ==
            codec_rate_hz) {
        return;
    }
    /* Nothing may encode while the session (and the encoder) is replaced. */
    atomic_store_explicit(&s_ctx.enabled, false, memory_order_release);

    audio_config_t config;
    memset(&config, 0, sizeof(config));
    esp_err_t err = ensure_task() ? audio_processor_get_config(&config)
                                  : ESP_ERR_NO_MEM;
    if (err == ESP_OK && codec_rate_hz == BT_HFP_MSBC_SAMPLE_RATE_HZ) {
        err = bt_hfp_msbc_encoder_reset();
    }
    if (err == ESP_OK) {
        err = hfp_downlink_start(generation, (uint32_t)config.sample_rate,
                                 codec_rate_hz);
    }
    if (err != ESP_OK) {
        atomic_store_explicit(&s_ctx.enabled, false, memory_order_release);
        bump(&s_ctx.start_failures, 1U);
        ESP_LOGW(DL_TAG, "downlink start failed: %s", esp_err_to_name(err));
        return;
    }
    /* The previous call's link says nothing about this one. */
    atomic_store_explicit(&s_ctx.incoming_frame_bytes, 0U,
                          memory_order_relaxed);
    atomic_store_explicit(&s_ctx.generation, generation, memory_order_release);
    atomic_store_explicit(&s_ctx.codec_rate_hz, codec_rate_hz,
                          memory_order_release);
    atomic_store_explicit(&s_ctx.enabled, true, memory_order_release);
    ESP_LOGI(DL_TAG, "downlink started (gen %u, %u Hz -> %u Hz)",
             (unsigned)generation, (unsigned)config.sample_rate,
             (unsigned)codec_rate_hz);
}

void bt_hfp_downlink_note_incoming(uint16_t sync_conn_handle,
                                   uint16_t preferred_frame_size,
                                   uint16_t incoming_frame_bytes)
{
    if (!atomic_load_explicit(&s_ctx.enabled, memory_order_relaxed)) return;
    atomic_store_explicit(&s_ctx.sync_conn_handle, sync_conn_handle,
                          memory_order_relaxed);
    atomic_store_explicit(&s_ctx.preferred_frame_size, preferred_frame_size,
                          memory_order_relaxed);
    if (incoming_frame_bytes != 0U) {
        atomic_store_explicit(&s_ctx.incoming_frame_bytes,
                              incoming_frame_bytes, memory_order_relaxed);
    }
    TaskHandle_t task = (TaskHandle_t)atomic_load_explicit(
        &s_ctx.task, memory_order_acquire);
    if (task != NULL) (void)xTaskNotifyGive(task);
}

esp_err_t bt_hfp_downlink_get_stats(bt_hfp_downlink_stats_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->task_created =
        atomic_load_explicit(&s_ctx.task, memory_order_acquire) != 0U;
    out->enabled = atomic_load_explicit(&s_ctx.enabled, memory_order_acquire);
    out->generation =
        atomic_load_explicit(&s_ctx.generation, memory_order_acquire);
    out->ticks = atomic_load_explicit(&s_ctx.ticks, memory_order_relaxed);
    out->idle_ticks =
        atomic_load_explicit(&s_ctx.idle_ticks, memory_order_relaxed);
    out->sent_frames =
        atomic_load_explicit(&s_ctx.sent_frames, memory_order_relaxed);
    out->sent_bytes =
        atomic_load_explicit(&s_ctx.sent_bytes, memory_order_relaxed);
    out->alloc_failures =
        atomic_load_explicit(&s_ctx.alloc_failures, memory_order_relaxed);
    /* Raw sends are refused later, on the Bluetooth host task. */
    out->send_failures =
        atomic_load_explicit(&s_ctx.send_failures, memory_order_relaxed) +
        bt_hfp_sco_raw_failures();
    out->frame_failures =
        atomic_load_explicit(&s_ctx.frame_failures, memory_order_relaxed);
    out->start_failures =
        atomic_load_explicit(&s_ctx.start_failures, memory_order_relaxed);
    TaskHandle_t task = (TaskHandle_t)atomic_load_explicit(
        &s_ctx.task, memory_order_acquire);
    if (task != NULL) {
        out->task_min_free_stack_bytes =
            (uint32_t)uxTaskGetStackHighWaterMark(task);
    }
    return ESP_OK;
}

bool bt_hfp_downlink_is_running(void)
{
    return atomic_load_explicit(&s_ctx.enabled, memory_order_acquire);
}

esp_err_t bt_hfp_downlink_a2dp_media(bool start)
{
    esp_err_t err = esp_a2d_media_ctrl(start ? ESP_A2D_MEDIA_CTRL_START
                                             : ESP_A2D_MEDIA_CTRL_SUSPEND);
    ESP_LOGI(DL_TAG, "A2DP %s requested for the call (%s)",
             start ? "resume" : "suspend", esp_err_to_name(err));
    return err;
}

#endif /* BT_MANAGER_REAL_STACK */
