#include "bt_events_a2dp_internal.h"

#if defined(ESP_PLATFORM) || defined(UNIT_TEST)
#include "esp_log.h"
#include "audio_processor.h"
#include "bt_a2dp_tx_shrink.h"
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define TAG "BT_EVT_A2DP"
#define A2DP_DATA_ERROR_LOG_INTERVAL 64U

/* Heap the A2DP stream leaves for everything else.
 *
 * The stack lets up to 27 outgoing media packets queue, far more than this
 * heap holds. Whenever the link cannot send for a moment (profile setup, a
 * role switch, a radio disturbance, a peer going away) the queue grew until
 * allocations failed: 1 KB of heap left was measured on an ordinary connect.
 * So below this reserve finished packets are dropped instead of queued, as
 * the stack itself does once its own queue overflows. */
#define A2DP_FEED_HEAP_RESERVE_BYTES (12U * 1024U)

/* Once dropping, drop until the stack's queue has emptied: one short gap
 * instead of single packets missing for as long as the queue stays full. A
 * stream with both profiles up rests at about 24 KB on a WROOM-32, so below
 * the target something is still queued.
 *
 * The wait is bounded, because the heap may be short for another reason and
 * never reach the target. After a wait that ran out, the plain reserve rule
 * applies again until the heap has been seen above the target. */
#define A2DP_FEED_QUEUED_PACKET_BYTES 4352U
#define A2DP_FEED_DRAIN_TARGET_BYTES \
    (A2DP_FEED_HEAP_RESERVE_BYTES + 2U * A2DP_FEED_QUEUED_PACKET_BYTES)
#define A2DP_FEED_DRAIN_MAX_PACKETS 12U

typedef struct {
    uint64_t audio_read_failures;
    esp_err_t last_audio_read_error;
    uint32_t suppressed_audio_read_error_logs;
    uint64_t heap_dropped_packets;
    uint32_t heap_drop_episodes;
    bool heap_drop_active;
    uint32_t heap_drops_this_episode;
    bool heap_drain_pointless;   /* the last wait for an empty queue ran out */
} a2dp_data_diagnostics_t;

/* The ESP-IDF A2DP source invokes its data callback serially. Only that
 * callback writes this diagnostic state in production; UNIT_TEST snapshots are
 * taken after synchronous callback return. Avoiding the manager mutex keeps the
 * real-time callback nonblocking and allocation-free. */
static a2dp_data_diagnostics_t s_a2dp_data_diag;

static void a2dp_data_record_audio_read_failure(esp_err_t err,
                                                   size_t requested)
{
    if (s_a2dp_data_diag.audio_read_failures != UINT64_MAX) {
        s_a2dp_data_diag.audio_read_failures++;
    }
    s_a2dp_data_diag.last_audio_read_error = err;

    const uint64_t failures = s_a2dp_data_diag.audio_read_failures;
    const bool should_log =
        failures == 1U ||
        (failures % A2DP_DATA_ERROR_LOG_INTERVAL) == 0U;
    if (!should_log) {
        if (s_a2dp_data_diag.suppressed_audio_read_error_logs != UINT32_MAX) {
            s_a2dp_data_diag.suppressed_audio_read_error_logs++;
        }
        return;
    }

    ESP_LOGE(TAG,
             "A2DP data callback audio_processor_read failed: requested=%u error=%s failures=%llu suppressed_logs=%u",
             (unsigned)requested,
             esp_err_to_name(err),
             (unsigned long long)failures,
             (unsigned)s_a2dp_data_diag.suppressed_audio_read_error_logs);
}

#ifdef UNIT_TEST
static size_t s_test_free_heap = SIZE_MAX;
#endif

static size_t a2dp_feed_free_heap(void)
{
#ifdef UNIT_TEST
    return s_test_free_heap;
#else
    return heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
#endif
}

/* True when the packet just finished must be dropped. Logs once when dropping
 * begins and once when it ends, never per packet. */
bool bt_events_a2dp_drop_packet_for_heap(void)
{
    const size_t free_heap = a2dp_feed_free_heap();
    if (free_heap >= A2DP_FEED_DRAIN_TARGET_BYTES) {
        s_a2dp_data_diag.heap_drain_pointless = false;
    }
    if (free_heap >= A2DP_FEED_HEAP_RESERVE_BYTES) {
        if (!s_a2dp_data_diag.heap_drop_active) {
            return false;
        }
        const bool drained = free_heap >= A2DP_FEED_DRAIN_TARGET_BYTES;
        const bool waited_enough =
            s_a2dp_data_diag.heap_drops_this_episode >=
            A2DP_FEED_DRAIN_MAX_PACKETS;
        if (drained || waited_enough ||
            s_a2dp_data_diag.heap_drain_pointless) {
            if (!drained) {
                s_a2dp_data_diag.heap_drain_pointless = true;
            }
            s_a2dp_data_diag.heap_drop_active = false;
            ESP_LOGW(TAG, "A2DP sending again after %u dropped packets (free heap %u)",
                     (unsigned)s_a2dp_data_diag.heap_drops_this_episode,
                     (unsigned)free_heap);
            return false;
        }
        /* Above the reserve, but packets are still queued: keep dropping. */
    }
    if (!s_a2dp_data_diag.heap_drop_active) {
        s_a2dp_data_diag.heap_drop_active = true;
        s_a2dp_data_diag.heap_drops_this_episode = 0U;
        if (s_a2dp_data_diag.heap_drop_episodes != UINT32_MAX) {
            s_a2dp_data_diag.heap_drop_episodes++;
        }
        ESP_LOGW(TAG, "A2DP packets dropped: free heap %u below %u",
                 (unsigned)free_heap, (unsigned)A2DP_FEED_HEAP_RESERVE_BYTES);
    }
    if (s_a2dp_data_diag.heap_dropped_packets != UINT64_MAX) {
        s_a2dp_data_diag.heap_dropped_packets++;
    }
    if (s_a2dp_data_diag.heap_drops_this_episode != UINT32_MAX) {
        s_a2dp_data_diag.heap_drops_this_episode++;
    }
    return true;
}

// Updated to match esp_a2d_source_data_cb_t: fill buffer and return bytes written
int32_t bt_events_a2dp_data_callback(uint8_t *buf, int32_t len)
{
    if (buf == NULL) {
        ESP_LOGE(TAG, "bt_events_a2dp_data_callback: NULL buffer pointer");
        return 0;
    }

    if (len < 0) {
        ESP_LOGE(TAG, "bt_events_a2dp_data_callback: INVALID negative length=%d (BT stack bug!)", len);
        return 0;
    }

    if (len == 0) {
        ESP_LOGW(TAG, "bt_events_a2dp_data_callback: zero-length request (should never happen)");
        return 0;
    }

    size_t req = (size_t)len;

    size_t bytes_read = 0;
    esp_err_t ret = audio_processor_read(buf, req, &bytes_read);
    if (ret != ESP_OK) {
        a2dp_data_record_audio_read_failure(ret, req);
        return 0;
    }

    /* Never answer 0 to slow the stack down: it takes that for a late source,
     * books the missing frames as owed and makes them up in a burst on the
     * next tick. The burst filled the queue again and the stream crackled
     * until it was restarted. Low heap is handled where the finished packet
     * is queued (bt_a2dp_tx_shrink.c). */
    if (bytes_read > 0U) bt_a2dp_tx_note_audio();

    return (int32_t)bytes_read;
}

#ifdef UNIT_TEST
void bt_events_a2dp_test_reset_data_diagnostics(void)
{
    memset(&s_a2dp_data_diag, 0, sizeof(s_a2dp_data_diag));
    s_a2dp_data_diag.last_audio_read_error = ESP_OK;
    s_test_free_heap = SIZE_MAX;
}

void bt_events_a2dp_test_set_free_heap(size_t bytes)
{
    s_test_free_heap = bytes;
}

esp_err_t bt_events_a2dp_test_get_data_diagnostics(
    bt_events_a2dp_data_diag_snapshot_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    out->audio_read_failures = s_a2dp_data_diag.audio_read_failures;
    out->last_audio_read_error = s_a2dp_data_diag.last_audio_read_error;
    out->suppressed_audio_read_error_logs =
        s_a2dp_data_diag.suppressed_audio_read_error_logs;
    out->heap_dropped_packets = s_a2dp_data_diag.heap_dropped_packets;
    out->heap_drop_episodes = s_a2dp_data_diag.heap_drop_episodes;
    return ESP_OK;
}
#endif

#endif // ESP_PLATFORM || UNIT_TEST
