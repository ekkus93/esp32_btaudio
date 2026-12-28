/*
 * Give back the unused part of each A2DP media packet buffer.
 *
 * Bluedroid's A2DP source (btc_a2dp_source.c, ESP-IDF 6.1) allocates 4,112
 * bytes for every media packet it builds (BTC_MEDIA_AA_BUF_SIZE, not
 * configurable), fills in at most one AVDTP MTU of SBC frames (the MTU is
 * capped at BTA_AV_MAX_A2DP_MTU, 1,008 bytes) and queues the whole buffer
 * until the controller has sent it. On a WROOM-32 with A2DP and HFP both up
 * about 24 KB of heap is free while streaming, so three packets waiting for
 * a headset that is slow to take them used 13 KB, the feed's heap reserve
 * was reached and audio was dropped: crackling music after a minute or two
 * with an LG HBS750.
 *
 * The encoder queues each finished packet with fixed_queue_enqueue(). The
 * linker's --wrap (see CMakeLists.txt) routes that call here, and the packet
 * is moved to a buffer of its own size first. The later layers put their
 * headers in front of the data (the buffer's offset leaves room for them) and
 * add nothing behind it. A waiting packet then costs about a quarter of what
 * it did.
 *
 * This is also where packets are dropped when the heap runs low. By now the
 * stack has counted the frames as sent, so a dropped packet is a short gap and
 * nothing more. Refusing audio in the data callback instead made the stack
 * catch up in bursts (see bt_events_a2dp_data_callback()).
 *
 * Moved, not shrunk in place: a packet that stays at the front of the 4 KB
 * block splits it for as long as it waits. With a few packets waiting after a
 * number of calls, 17 KB was free and the largest block 4,096 bytes, 16 too
 * few for the next packet: 30 packets lost in one 10 s tone, plainly heard.
 * The copy goes into a small gap and the 4 KB block is whole again.
 */
#include "bt_a2dp_tx_shrink.h"
#include "bt_real_stack.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* stack/bt_types.h: BT_HDR. The data follows the header. */
typedef struct {
    uint16_t event;
    uint16_t len;
    uint16_t offset;
    uint16_t layer_specific;
} tx_shrink_bt_hdr_t;

/* Never shrink below this: nothing is gained on a small buffer. */
#define TX_SHRINK_SLACK_BYTES 16U
#define TX_SHRINK_FULL_BYTES (4096U + 16U)

void *bt_a2dp_tx_shrink(void *buf)
{
    if (buf == NULL) return NULL;
    const tx_shrink_bt_hdr_t *hdr = buf;
    const size_t used = sizeof(*hdr) + (size_t)hdr->offset + (size_t)hdr->len;
    const size_t wanted = used + TX_SHRINK_SLACK_BYTES;
    if (wanted >= TX_SHRINK_FULL_BYTES) return buf;

    /* The allocator behind osi_malloc() is the C library's here (no Bluedroid
     * memory debug), so malloc(), realloc() and osi_free() agree. */
    void *smaller = malloc(wanted);
    if (smaller != NULL) {
        /* The stack keeps the timestamp in the offset area: copy that too. */
        memcpy(smaller, buf, used);
        free(buf);
        return smaller;
    }
    /* No gap for it: shrink in place. If that fails the buffer is as it was. */
    smaller = realloc(buf, wanted);
    return smaller != NULL ? smaller : buf;
}

#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* The task that runs the encoder, from the audio it took until the packet is
 * queued. All other users of the queue functions pass straight through. Set
 * and cleared by that task only; others merely compare it with themselves. */
static volatile TaskHandle_t s_encoding_task;

void bt_a2dp_tx_note_audio(void)
{
    s_encoding_task = xTaskGetCurrentTaskHandle();
}

/* osi/fixed_queue.h */
bool __real_fixed_queue_enqueue(void *queue, void *data, uint32_t timeout);

bool __wrap_fixed_queue_enqueue(void *queue, void *data, uint32_t timeout)
{
/* Checked against the sources of this release only (buffer layout, who
 * writes where, one enqueue per packet in the encoder's task); another one
 * keeps Bluedroid's full-size buffers and its own overflow rule. */
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    if (data != NULL && s_encoding_task != NULL &&
        s_encoding_task == xTaskGetCurrentTaskHandle()) {
        s_encoding_task = NULL;
        data = bt_a2dp_tx_shrink(data);
        if (bt_events_a2dp_drop_packet_for_heap()) {
            free(data);
            return true;
        }
    }
#endif
    return __real_fixed_queue_enqueue(queue, data, timeout);
}

#else

void bt_a2dp_tx_note_audio(void) {}

#endif
