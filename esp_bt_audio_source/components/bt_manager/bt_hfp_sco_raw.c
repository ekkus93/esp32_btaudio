#include "bt_hfp_sco_raw.h"

#if BT_MANAGER_REAL_STACK
#include <stdatomic.h>
#include <stddef.h>
#include "esp_idf_version.h"

/* Checked against the Bluedroid sources of exactly this release. The
 * declarations below are copies of private ones; if ESP-IDF changes them the
 * linker will not notice, so another version gets no raw send until someone
 * has compared them again (and checked whether bta_ag_sco_data_send_cvsd()
 * still loops on out_pkt_len == 0, in which case this file can go). */
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1
#define SCO_RAW_SUPPORTED 1
#else
#define SCO_RAW_SUPPORTED 0
#endif

static atomic_uint s_failures;

uint32_t bt_hfp_sco_raw_failures(void)
{
    return (uint32_t)atomic_load_explicit(&s_failures, memory_order_relaxed);
}

#if SCO_RAW_SUPPORTED

/* stack/bt_types.h */
typedef struct {
    uint16_t event;
    uint16_t len;
    uint16_t offset;
    uint16_t layer_specific;
    uint8_t data[];
} sco_raw_bt_hdr_t;
_Static_assert(sizeof(sco_raw_bt_hdr_t) == 8, "BT_HDR layout");
_Static_assert(sizeof(esp_hf_audio_buff_t) <= sizeof(sco_raw_bt_hdr_t),
               "audio buffer header must fit in BT_HDR");

/* stack/btm_api.h: tBTM_STATUS BTM_WriteScoData(UINT16, BT_HDR *) queues one
 * HCI SCO packet and frees it itself unless it was queued; UINT16
 * BTM_ReadScoHandle(UINT16) gives the HCI handle of a connected SCO slot or
 * 0xFFFF. Both must run on the BTU task. */
extern uint8_t BTM_WriteScoData(uint16_t sco_inx, sco_raw_bt_hdr_t *p_buf);
extern uint16_t BTM_ReadScoHandle(uint16_t sco_inx);
/* stack/btu.h, osi/thread.h */
struct osi_thread;
extern struct osi_thread *btu_get_current_thread(void);
extern bool osi_thread_post(struct osi_thread *thread, void (*func)(void *),
                            void *context, int queue_idx, uint32_t timeout);

#define SCO_RAW_SLOTS 2U          /* >= BTM_MAX_SCO_LINKS (AG + client) */
#define SCO_RAW_BTM_SUCCESS 0U
#define SCO_RAW_BTM_NO_RESOURCES 3U   /* queued, queue above high-water mark */
#define SCO_RAW_HCI_SCO_PREAMBLE 3U

/* BTU task. */
static void write_on_btu(void *context)
{
    sco_raw_bt_hdr_t *hdr = context;
    const uint16_t handle = hdr->layer_specific;
    for (uint16_t slot = 0U; slot < SCO_RAW_SLOTS; slot++) {
        if (BTM_ReadScoHandle(slot) != handle) continue;
        const uint8_t status = BTM_WriteScoData(slot, hdr);
        if (status != SCO_RAW_BTM_SUCCESS &&
            status != SCO_RAW_BTM_NO_RESOURCES) {
            (void)atomic_fetch_add_explicit(&s_failures, 1U,
                                            memory_order_relaxed);
        }
        return; /* BTM owns or has freed the buffer */
    }
    /* The link went away between the post and here. */
    esp_hf_ag_audio_buff_free((esp_hf_audio_buff_t *)hdr);
    (void)atomic_fetch_add_explicit(&s_failures, 1U, memory_order_relaxed);
}

bool bt_hfp_sco_raw_available(void)
{
    return true;
}

bool bt_hfp_sco_raw_send(uint16_t sync_conn_handle,
                         esp_hf_audio_buff_t *buffer)
{
    if (buffer == NULL) return false;
    /* The audio buffer header lies over the BT_HDR that starts the same
     * allocation (see BTA_AgAudioBuffAlloc); read it before rewriting it, as
     * BTA_AgAudioDataSend() does. */
    sco_raw_bt_hdr_t *hdr = (sco_raw_bt_hdr_t *)buffer;
    const uint8_t *data = buffer->data;
    const uint16_t len = buffer->data_len;
    const ptrdiff_t offset = data - (const uint8_t *)(hdr + 1);
    struct osi_thread *btu = btu_get_current_thread();
    if (len == 0U || len > buffer->buff_size ||
        offset < (ptrdiff_t)SCO_RAW_HCI_SCO_PREAMBLE || offset > UINT16_MAX ||
        sync_conn_handle == 0xFFFFU || btu == NULL) {
        esp_hf_ag_audio_buff_free(buffer);
        return false;
    }
    hdr->event = 0U;
    hdr->len = len;
    hdr->offset = (uint16_t)offset;
    hdr->layer_specific = sync_conn_handle;
    if (!osi_thread_post(btu, write_on_btu, hdr, 0, 0U)) {
        /* Nothing else has seen the buffer; free needs no header fields. */
        esp_hf_ag_audio_buff_free(buffer);
        return false;
    }
    return true;
}

#else /* !SCO_RAW_SUPPORTED */

bool bt_hfp_sco_raw_available(void)
{
    return false;
}

bool bt_hfp_sco_raw_send(uint16_t sync_conn_handle,
                         esp_hf_audio_buff_t *buffer)
{
    (void)sync_conn_handle;
    if (buffer != NULL) esp_hf_ag_audio_buff_free(buffer);
    return false;
}

#endif
#endif /* BT_MANAGER_REAL_STACK */
