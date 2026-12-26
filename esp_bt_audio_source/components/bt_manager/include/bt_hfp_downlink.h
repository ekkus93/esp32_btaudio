#pragma once

#include "bt_real_stack.h"
#include <stdbool.h>
#include <stdint.h>

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HFP downlink sender (FD-19): sends playback audio to the hands-free peer
 * over the SCO link while HFP owns the downlink.
 *
 * ESP-IDF 6.1 with CONFIG_BT_HFP_USE_EXTERNAL_CODEC has no outgoing-data
 * callback. The application allocates a stack buffer and pushes it with
 * esp_hf_ag_audio_data_send(). This module paces one push per received SCO
 * frame: the incoming audio callback only posts a task notification, and a
 * dedicated task does the pull, conversion, allocation and send. */

typedef struct {
    bool task_created;
    bool enabled;
    uint32_t generation;
    uint64_t ticks;
    uint64_t idle_ticks;
    uint64_t sent_frames;
    uint64_t sent_bytes;
    uint64_t alloc_failures;
    uint64_t send_failures;
    uint64_t frame_failures;
    uint64_t start_failures;
    /* Smallest free stack the sender task has had, in bytes; 0 if no task. */
    uint32_t task_min_free_stack_bytes;
} bt_hfp_downlink_stats_t;

/* The sender needs the real stack; everything else gets no-op stubs. */
#if BT_MANAGER_REAL_STACK

/* Create the sender task and its lock ahead of the first call. They live
 * until reboot either way; made at the first call they land in the middle of
 * the heap's one big free block (the 4 KiB stack cut 25.7 KiB down to 12 to
 * 15 KiB, measured on a WROOM-32), made at boot they sit below everything
 * the Bluetooth stack allocates later. The task sleeps until a call's audio
 * wakes it. Safe to call again. On failure the first call tries once more. */
esp_err_t bt_hfp_downlink_prepare(void);

/* Start or stop the downlink for the session identified by generation.
 * codec_rate_hz is the HFP PCM rate (8000 for CVSD). Idempotent. */
void bt_hfp_downlink_set_enabled(bool enabled, uint32_t generation,
                                 uint32_t codec_rate_hz);

/* Called from the HFP incoming audio callback for every SCO frame, good or
 * bad. Nonblocking: stores a few integers and notifies the sender task.
 * incoming_frame_bytes is the length of the frame that arrived, 0 if it had
 * no data; on a link without a preferred size it sets the size we send. */
void bt_hfp_downlink_note_incoming(uint16_t sync_conn_handle,
                                   uint16_t preferred_frame_size,
                                   uint16_t incoming_frame_bytes);

esp_err_t bt_hfp_downlink_get_stats(bt_hfp_downlink_stats_t *out);

/* True while playback audio is being sent to the hands-free peer. */
bool bt_hfp_downlink_is_running(void);

/* Ask the stack to suspend (false) or start (true) the A2DP media stream so
 * the playback path can change hands. Nonblocking: the result arrives as an
 * A2DP audio state event. */
esp_err_t bt_hfp_downlink_a2dp_media(bool start);

#else

static inline esp_err_t bt_hfp_downlink_prepare(void)
{
    return ESP_OK;
}

static inline void bt_hfp_downlink_set_enabled(bool enabled,
                                               uint32_t generation,
                                               uint32_t codec_rate_hz)
{
    (void)enabled;
    (void)generation;
    (void)codec_rate_hz;
}

static inline void bt_hfp_downlink_note_incoming(uint16_t sync_conn_handle,
                                                 uint16_t preferred_frame_size,
                                                 uint16_t incoming_frame_bytes)
{
    (void)sync_conn_handle;
    (void)preferred_frame_size;
    (void)incoming_frame_bytes;
}

static inline esp_err_t bt_hfp_downlink_get_stats(bt_hfp_downlink_stats_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    *out = (bt_hfp_downlink_stats_t){0};
    return ESP_OK;
}

static inline bool bt_hfp_downlink_is_running(void)
{
    return false;
}

static inline esp_err_t bt_hfp_downlink_a2dp_media(bool start)
{
    (void)start;
    return ESP_OK;
}

#endif

#ifdef __cplusplus
}
#endif
