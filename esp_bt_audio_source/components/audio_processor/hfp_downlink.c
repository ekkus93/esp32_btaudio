#include "hfp_downlink.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "hfp_pcm_ring.h"
#include "hfp_voice_convert.h"
#include "platform_sync.h"

typedef struct {
    platform_mutex_t lock;
    bool initialized;
    bool active;
    uint32_t generation;
    hfp_pcm_ring_t ring;
    bool ring_ready;
    /* The ring's own generation. It changes on every start, so a session can
     * restart under the same caller generation (downlink paused and resumed
     * within one call) and still begin with an empty ring. */
    uint32_t ring_epoch;
    uint32_t consecutive_clean;
    bool alert_reported;
    hfp_voice_rate_converter_t converter;
    hfp_downlink_stats_t stats;
    uint8_t storage[HFP_DOWNLINK_RING_BYTES];
    /* Scratch owned by whoever holds the lock; kept off the task stack. */
    int16_t source[HFP_DOWNLINK_SOURCE_CHUNK_FRAMES * 2U];
    int16_t mono[HFP_DOWNLINK_SOURCE_CHUNK_FRAMES];
    int16_t voice[HFP_DOWNLINK_SOURCE_CHUNK_FRAMES];
} hfp_downlink_context_t;

static hfp_downlink_context_t s_dl;

static void add_saturating(uint64_t *counter, uint64_t amount)
{
    *counter = (UINT64_MAX - *counter < amount) ? UINT64_MAX
                                                : *counter + amount;
}

static bool lock(void)
{
    return s_dl.initialized &&
           platform_mutex_lock(s_dl.lock, PLATFORM_WAIT_FOREVER) == ESP_OK;
}

static void unlock(void)
{
    (void)platform_mutex_unlock(s_dl.lock);
}

/* Underrun alert state machine; see HFP_DOWNLINK_UNDERRUN_* in the header. */
static void note_frames_locked(uint32_t underruns, uint32_t clean)
{
    hfp_downlink_stats_t *st = &s_dl.stats;
    if (underruns > 0U) {
        add_saturating(&st->underrun_frames, underruns);
        s_dl.consecutive_clean = 0U;
        st->consecutive_underruns =
            (UINT32_MAX - st->consecutive_underruns < underruns)
                ? UINT32_MAX : st->consecutive_underruns + underruns;
        if (st->consecutive_underruns > st->max_consecutive_underruns) {
            st->max_consecutive_underruns = st->consecutive_underruns;
        }
        if (!st->underrun_alert_active &&
            st->consecutive_underruns >= HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES) {
            st->underrun_alert_active = true;
            add_saturating(&st->underrun_alerts, 1U);
        }
    }
    if (clean > 0U) {
        st->consecutive_underruns = 0U;
        if (st->underrun_alert_active) {
            s_dl.consecutive_clean =
                (UINT32_MAX - s_dl.consecutive_clean < clean)
                    ? UINT32_MAX : s_dl.consecutive_clean + clean;
            if (s_dl.consecutive_clean >= HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES) {
                st->underrun_alert_active = false;
                s_dl.consecutive_clean = 0U;
            }
        }
    }
}

static bool session_matches_locked(uint32_t generation)
{
    if (s_dl.active && generation != 0U && generation == s_dl.generation) {
        return true;
    }
    add_saturating(&s_dl.stats.stale_operations, 1U);
    return false;
}

esp_err_t hfp_downlink_init(void)
{
    if (s_dl.initialized) return ESP_OK;
    platform_mutex_t created = platform_mutex_create();
    if (created == NULL) return ESP_ERR_NO_MEM;
    memset(&s_dl, 0, sizeof(s_dl));
    s_dl.lock = created;
    s_dl.initialized = true;
    return ESP_OK;
}

esp_err_t hfp_downlink_start(uint32_t generation, uint32_t input_rate_hz,
                             uint32_t output_rate_hz)
{
    if (generation == 0U) return ESP_ERR_INVALID_ARG;
    if (!lock()) return ESP_ERR_INVALID_STATE;

    hfp_voice_rate_converter_t converter;
    esp_err_t err = hfp_voice_rate_converter_init(&converter, input_rate_hz,
                                                  output_rate_hz);
    uint32_t epoch = s_dl.ring_epoch + 1U;
    if (epoch == 0U) epoch = 1U;
    if (err == ESP_OK) {
        /* No endpoint can touch the ring while the lock is held. */
        err = s_dl.ring_ready
            ? hfp_pcm_ring_reset(&s_dl.ring, epoch, true)
            : hfp_pcm_ring_init(&s_dl.ring, s_dl.storage,
                                sizeof(s_dl.storage), epoch);
    }
    if (err != ESP_OK) {
        s_dl.active = false;
        unlock();
        return err;
    }
    s_dl.ring_ready = true;
    s_dl.ring_epoch = epoch;
    s_dl.converter = converter;

    const uint64_t sessions = s_dl.stats.sessions_started;
    memset(&s_dl.stats, 0, sizeof(s_dl.stats));
    s_dl.stats.sessions_started = sessions;
    add_saturating(&s_dl.stats.sessions_started, 1U);
    s_dl.consecutive_clean = 0U;
    s_dl.alert_reported = false;
    s_dl.generation = generation;
    s_dl.active = true;
    unlock();
    return ESP_OK;
}

void hfp_downlink_stop(void)
{
    if (!lock()) return;
    s_dl.active = false;
    unlock();
}

bool hfp_downlink_is_active(uint32_t *generation_out)
{
    if (!lock()) return false;
    const bool active = s_dl.active;
    if (generation_out != NULL) *generation_out = s_dl.generation;
    unlock();
    return active;
}

/* Caller holds the lock. frames <= HFP_DOWNLINK_SOURCE_CHUNK_FRAMES. */
static void feed_chunk_locked(const int16_t *interleaved, size_t frames)
{
    size_t mono_frames = hfp_stereo16_to_mono(
        interleaved, frames, s_dl.mono, HFP_DOWNLINK_SOURCE_CHUNK_FRAMES);
    add_saturating(&s_dl.stats.source_frames, frames);
    if (mono_frames == 0U) return;

    size_t consumed = 0U;
    size_t produced = 0U;
    /* The converter never emits more samples than it consumes, so the voice
     * scratch (same length as the mono scratch) cannot fill early. */
    if (hfp_voice_rate_converter_process(
            &s_dl.converter, s_dl.mono, mono_frames, s_dl.voice,
            HFP_DOWNLINK_SOURCE_CHUNK_FRAMES, &consumed,
            &produced) != ESP_OK || produced == 0U) {
        return;
    }
    add_saturating(&s_dl.stats.voice_samples, produced);
    if (!hfp_pcm_ring_write_frame(&s_dl.ring, s_dl.voice,
                                  produced * sizeof(s_dl.voice[0]),
                                  s_dl.ring_epoch)) {
        add_saturating(&s_dl.stats.overflow_samples, produced);
    }
}

esp_err_t hfp_downlink_feed_stereo16(const int16_t *interleaved, size_t frames,
                                     uint32_t generation)
{
    if (interleaved == NULL && frames > 0U) return ESP_ERR_INVALID_ARG;
    if (!lock()) return ESP_ERR_INVALID_STATE;
    if (!session_matches_locked(generation)) {
        unlock();
        return ESP_ERR_INVALID_STATE;
    }
    size_t done = 0U;
    while (done < frames) {
        size_t step = frames - done;
        if (step > HFP_DOWNLINK_SOURCE_CHUNK_FRAMES) {
            step = HFP_DOWNLINK_SOURCE_CHUNK_FRAMES;
        }
        feed_chunk_locked(&interleaved[done * 2U], step);
        done += step;
    }
    unlock();
    return ESP_OK;
}

static size_t ring_used_locked(void)
{
    hfp_pcm_ring_snapshot_t snapshot;
    if (hfp_pcm_ring_get_snapshot(&s_dl.ring, &snapshot) != ESP_OK) return 0U;
    return snapshot.current_used;
}

static bool valid_frame_bytes(size_t frame_bytes)
{
    return frame_bytes != 0U && frame_bytes <= HFP_DOWNLINK_MAX_FRAME_BYTES &&
           (frame_bytes % sizeof(int16_t)) == 0U;
}

esp_err_t hfp_downlink_pump(hfp_downlink_source_read_fn read_source,
                            size_t frame_bytes, uint32_t generation)
{
    if (read_source == NULL || !valid_frame_bytes(frame_bytes)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lock()) return ESP_ERR_INVALID_STATE;
    if (!session_matches_locked(generation)) {
        unlock();
        return ESP_ERR_INVALID_STATE;
    }

    const size_t target = frame_bytes * HFP_DOWNLINK_TARGET_FILL_FRAMES;
    esp_err_t result = ESP_OK;
    for (unsigned pull = 0U; pull < HFP_DOWNLINK_MAX_PULLS_PER_PUMP; pull++) {
        if (ring_used_locked() >= target) break;
        size_t got = 0U;
        esp_err_t err = read_source((uint8_t *)s_dl.source,
                                    sizeof(s_dl.source), &got);
        if (err != ESP_OK || got > sizeof(s_dl.source)) {
            add_saturating(&s_dl.stats.source_errors, 1U);
            result = (err != ESP_OK) ? err : ESP_ERR_INVALID_SIZE;
            break;
        }
        add_saturating(&s_dl.stats.source_pulls, 1U);
        const size_t frames = got / (2U * sizeof(int16_t));
        if (frames > 0U) feed_chunk_locked(s_dl.source, frames);
        /* A short read means the source is dry: asking again in this tick
         * only spends the pull budget on padding. */
        if (got < sizeof(s_dl.source)) break;
    }
    unlock();
    return result;
}

esp_err_t hfp_downlink_read_frame(uint8_t *dst, size_t frame_bytes,
                                  uint32_t generation,
                                  size_t *audio_bytes_out)
{
    if (audio_bytes_out != NULL) *audio_bytes_out = 0U;
    if (dst == NULL || !valid_frame_bytes(frame_bytes)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lock()) return ESP_ERR_INVALID_STATE;
    if (!session_matches_locked(generation)) {
        unlock();
        return ESP_ERR_INVALID_STATE;
    }

    /* Take only what is queued so the ring does not count an underflow for a
     * shortfall this function accounts for itself. Whole samples only. */
    size_t want = ring_used_locked();
    if (want > frame_bytes) want = frame_bytes;
    want -= want % sizeof(int16_t);
    size_t got = 0U;
    if (want > 0U) {
        got = hfp_pcm_ring_read(&s_dl.ring, dst, want, s_dl.ring_epoch);
    }
    if (got < frame_bytes) {
        memset(&dst[got], 0, frame_bytes - got);
        add_saturating(&s_dl.stats.silence_bytes, frame_bytes - got);
        add_saturating(got == 0U ? &s_dl.stats.silent_frames
                                 : &s_dl.stats.partial_frames, 1U);
        note_frames_locked(1U, 0U);
    } else {
        add_saturating(&s_dl.stats.full_frames, 1U);
        note_frames_locked(0U, 1U);
    }
    add_saturating(&s_dl.stats.frames_read, 1U);
    if (audio_bytes_out != NULL) *audio_bytes_out = got;
    unlock();
    return ESP_OK;
}

esp_err_t hfp_downlink_note_skipped_frames(uint32_t frames,
                                           uint32_t generation)
{
    if (!lock()) return ESP_ERR_INVALID_STATE;
    if (!session_matches_locked(generation)) {
        unlock();
        return ESP_ERR_INVALID_STATE;
    }
    add_saturating(&s_dl.stats.skipped_frames, frames);
    note_frames_locked(frames, 0U);
    unlock();
    return ESP_OK;
}

hfp_downlink_alert_t hfp_downlink_take_alert(uint32_t generation)
{
    hfp_downlink_alert_t alert = HFP_DOWNLINK_ALERT_NONE;
    if (!lock()) return alert;
    if (s_dl.active && generation != 0U && generation == s_dl.generation &&
        s_dl.stats.underrun_alert_active != s_dl.alert_reported) {
        s_dl.alert_reported = s_dl.stats.underrun_alert_active;
        alert = s_dl.alert_reported ? HFP_DOWNLINK_ALERT_UNDERRUN
                                    : HFP_DOWNLINK_ALERT_RECOVERED;
    }
    unlock();
    return alert;
}

esp_err_t hfp_downlink_get_stats(hfp_downlink_stats_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!lock()) return ESP_ERR_INVALID_STATE;
    *out = s_dl.stats;
    out->initialized = true;
    out->active = s_dl.active;
    out->generation = s_dl.generation;
    out->input_rate_hz = s_dl.converter.input_rate_hz;
    out->output_rate_hz = s_dl.converter.output_rate_hz;
    if (s_dl.ring_ready) {
        hfp_pcm_ring_snapshot_t snapshot;
        if (hfp_pcm_ring_get_snapshot(&s_dl.ring, &snapshot) == ESP_OK) {
            out->ring_used = snapshot.current_used;
            out->ring_peak_used = snapshot.peak_used;
        }
    }
    unlock();
    return ESP_OK;
}

size_t hfp_downlink_format_underrun_stats(const hfp_downlink_stats_t *stats,
                                          char *out, size_t out_size)
{
    if (stats == NULL || out == NULL || out_size == 0U) return 0U;
    const int n = snprintf(
        out, out_size,
        "UNDERRUN_ALERT=%s,ALERTS=%" PRIu64 ",UNDERRUN_FRAMES=%" PRIu64
        ",SKIPPED_FRAMES=%" PRIu64 ",CONSECUTIVE=%" PRIu32
        ",MAX_CONSECUTIVE=%" PRIu32 ",ALERT_AT=%u,CLEAR_AT=%u",
        stats->underrun_alert_active ? "ACTIVE" : "CLEAR",
        stats->underrun_alerts, stats->underrun_frames, stats->skipped_frames,
        stats->consecutive_underruns, stats->max_consecutive_underruns,
        HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES,
        HFP_DOWNLINK_UNDERRUN_CLEAR_FRAMES);
    if (n <= 0 || (size_t)n >= out_size) {
        out[0] = '\0';
        return 0U;
    }
    return (size_t)n;
}
