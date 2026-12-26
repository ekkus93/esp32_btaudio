#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HFP compatibility downlink (FD-18 voice tap + FD-19 frame supply).
 *
 * Canonical playback PCM (16-bit interleaved stereo at the playback rate) is
 * pulled from one source, downmixed to mono, rate-converted to the HFP codec
 * PCM rate and held in a bounded generation-bound ring. The sender then takes
 * whole SCO frames out of the ring, padded with counted silence when short.
 *
 * All functions take one internal mutex, so they must not be called from a
 * Bluetooth audio callback. They are meant for the downlink sender task and
 * for the policy code that starts and stops a session. */

#define HFP_DOWNLINK_RING_BYTES 4096U
/* Stereo frames pulled from the playback source per conversion step. */
#define HFP_DOWNLINK_SOURCE_CHUNK_FRAMES 256U
/* Largest SCO PCM frame the sender may ask for (30 ms at 8 kHz mono). */
#define HFP_DOWNLINK_MAX_FRAME_BYTES 480U
/* The pump keeps this many SCO frames queued before it stops pulling. */
#define HFP_DOWNLINK_TARGET_FILL_FRAMES 2U
/* Upper bound on source pulls in one pump call. */
#define HFP_DOWNLINK_MAX_PULLS_PER_PUMP 12U
/* Underrun alert. A frame underruns when it needed silence padding or was
 * skipped outright. One isolated underrun is only counted. This many in a
 * row (150 ms of CVSD frames) raise the alert; this many clean frames in a
 * row (about 1 s) clear it, so a marginal source does not make it chatter. */
#define HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES 20U
#define HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES 133U

/* Contract of audio_processor_read_available(): 16-bit interleaved stereo,
 * and *bytes_read is the number of leading bytes that are source audio. A
 * short count means the source ran dry; whatever follows in the buffer is
 * padding and is not queued. The missing audio is made up, and counted, when
 * the SCO frame is assembled, so every missing byte is counted once. */
typedef esp_err_t (*hfp_downlink_source_read_fn)(uint8_t *buffer, size_t size,
                                                 size_t *bytes_read);

typedef struct {
    bool initialized;
    bool active;
    uint32_t generation;
    uint32_t input_rate_hz;
    uint32_t output_rate_hz;
    /* Session counters: cleared by hfp_downlink_start(). */
    uint64_t source_pulls;
    uint64_t source_frames;
    uint64_t source_errors;
    uint64_t voice_samples;
    uint64_t overflow_samples;
    uint64_t frames_read;
    uint64_t full_frames;
    uint64_t partial_frames;
    uint64_t silent_frames;
    uint64_t silence_bytes;
    uint64_t stale_operations;
    /* Frames the sender could not send in time (reported by the sender). */
    uint64_t skipped_frames;
    uint64_t underrun_frames;
    uint32_t consecutive_underruns;
    uint32_t max_consecutive_underruns;
    uint64_t underrun_alerts;
    bool underrun_alert_active;
    size_t ring_used;
    size_t ring_peak_used;
    /* Lifetime counters. */
    uint64_t sessions_started;
} hfp_downlink_stats_t;

typedef enum {
    HFP_DOWNLINK_ALERT_NONE = 0,
    HFP_DOWNLINK_ALERT_UNDERRUN,
    HFP_DOWNLINK_ALERT_RECOVERED,
} hfp_downlink_alert_t;

esp_err_t hfp_downlink_init(void);

/* Begin a session: clears the ring and the converter phase and binds both to
 * generation. output_rate_hz must be 8000 or 16000 and not above
 * input_rate_hz. Restarting an active session is allowed and starts clean. */
esp_err_t hfp_downlink_start(uint32_t generation, uint32_t input_rate_hz,
                             uint32_t output_rate_hz);

/* End the session. Queued audio is discarded. Safe when not active. */
void hfp_downlink_stop(void);

bool hfp_downlink_is_active(uint32_t *generation_out);

/* Convert stereo playback frames and queue the result. Converted samples
 * that do not fit in the ring are dropped and counted, never queued out of
 * order. Returns ESP_ERR_INVALID_STATE when inactive or the generation does
 * not match the session. */
esp_err_t hfp_downlink_feed_stereo16(const int16_t *interleaved, size_t frames,
                                     uint32_t generation);

/* Pull from the playback source until HFP_DOWNLINK_TARGET_FILL_FRAMES frames
 * of frame_bytes are queued, the source runs dry, or the pull bound is
 * reached. */
esp_err_t hfp_downlink_pump(hfp_downlink_source_read_fn read_source,
                            size_t frame_bytes, uint32_t generation);

/* Take one SCO frame. On success dst holds exactly frame_bytes: queued audio
 * first, then silence for whatever was missing (counted as a partial or a
 * silent frame). *audio_bytes_out, if given, receives the audio byte count. */
esp_err_t hfp_downlink_read_frame(uint8_t *dst, size_t frame_bytes,
                                  uint32_t generation,
                                  size_t *audio_bytes_out);

/* Tell the session that the sender missed this many frame slots (it was not
 * scheduled in time). They count as underruns: the peer heard a gap. */
esp_err_t hfp_downlink_note_skipped_frames(uint32_t frames,
                                           uint32_t generation);

/* Report a change of the underrun alert since the last call, once per
 * change: UNDERRUN when it was raised, RECOVERED when it cleared. A raise
 * and clear between two calls cancel out. A new session starts clear. */
hfp_downlink_alert_t hfp_downlink_take_alert(uint32_t generation);

esp_err_t hfp_downlink_get_stats(hfp_downlink_stats_t *out);

/* The underrun fields of HFP STATS (the STATS_DL5 line), without the line's
 * name. Returns the length written, 0 if it does not fit. */
size_t hfp_downlink_format_underrun_stats(const hfp_downlink_stats_t *stats,
                                          char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
