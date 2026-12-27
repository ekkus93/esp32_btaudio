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
 * The stack takes each finished packet from the encoder's queue through
 * btc_a2dp_source_audio_readbuf(). The linker's --wrap (see CMakeLists.txt)
 * routes that call here, and the buffer is shrunk to what it holds before it
 * goes on to AVDTP and L2CAP. Those layers put their headers in front of the
 * data (the buffer's offset leaves room for them) and add nothing behind it.
 * A waiting packet then costs about a quarter of what it did.
 */
#include "bt_real_stack.h"

#if BT_MANAGER_REAL_STACK && !defined(UNIT_TEST)
#include <stdint.h>
#include <stdlib.h>
#include "esp_idf_version.h"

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

/* btc_a2dp_source.h: BT_HDR *btc_a2dp_source_audio_readbuf(void) */
void *__real_btc_a2dp_source_audio_readbuf(void);

void *__wrap_btc_a2dp_source_audio_readbuf(void)
{
    void *buf = __real_btc_a2dp_source_audio_readbuf();
/* Checked against the sources of this release only (buffer layout, who
 * writes where); another one keeps Bluedroid's full-size buffers. */
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
    if (buf != NULL) {
        const tx_shrink_bt_hdr_t *hdr = buf;
        const size_t used = sizeof(*hdr) + (size_t)hdr->offset +
                            (size_t)hdr->len + TX_SHRINK_SLACK_BYTES;
        if (used < TX_SHRINK_FULL_BYTES) {
            /* The allocator behind osi_malloc() is the C library's here
             * (no Bluedroid memory debug), so realloc() and osi_free()
             * agree. A shrink that fails leaves the buffer as it was. */
            void *smaller = realloc(buf, used);
            if (smaller != NULL) buf = smaller;
        }
    }
#endif
    return buf;
}

#endif
