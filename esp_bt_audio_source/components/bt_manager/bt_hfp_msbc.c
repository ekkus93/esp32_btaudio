#include "bt_hfp_msbc.h"
#include "bt_real_stack.h"

#include <string.h>

const uint8_t *bt_hfp_msbc_find_frame(const uint8_t *payload,
                                      size_t payload_bytes)
{
    if (payload == NULL || payload_bytes > BT_HFP_MSBC_RX_MAX_BYTES) {
        return NULL;
    }
    for (size_t offset = 0U; offset < 3U; offset++) {
        if (payload_bytes < offset + BT_HFP_MSBC_FRAME_BYTES) break;
        if (payload[offset] == BT_HFP_MSBC_SYNC_BYTE) return &payload[offset];
    }
    return NULL;
}

/* The mSBC encoding of 120 zero samples, from the HFP specification. */
static const uint8_t s_zero_frame[BT_HFP_MSBC_FRAME_BYTES] = {
    0xad, 0x00, 0x00, 0xc5, 0x00, 0x00, 0x00, 0x00, 0x77, 0x6d, 0xb6, 0xdd,
    0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb, 0x77, 0x6d, 0xb6,
    0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb, 0x77, 0x6d,
    0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb, 0x77,
    0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6c,
};

bool bt_hfp_msbc_decode_zero_frame(int16_t *pcm_out)
{
    return bt_hfp_msbc_decode(s_zero_frame, sizeof(s_zero_frame), pcm_out);
}

#if BT_MANAGER_REAL_STACK

/* ESP-IDF 6.1 has no public mSBC codec. These are the SBC decoder and encoder
 * Bluedroid bundles and already links for the A2DP source; their headers are
 * private to the bt component and are reached through include directories
 * added in this component's CMakeLists.txt. Bluedroid's own HFP code drives
 * them exactly this way when the internal codec is enabled (bta_ag_co.c). */
#include "oi_codec_sbc.h"
#include "oi_status.h"
#include "sbc_encoder.h"

#define MSBC_DEC_CONTEXT_WORDS \
    (CODEC_DATA_WORDS(1, SBC_CODEC_FAST_FILTER_BUFFERS))

static struct {
    OI_CODEC_SBC_DECODER_CONTEXT context;
    OI_UINT32 context_data[MSBC_DEC_CONTEXT_WORDS];
    bool ready;
} s_decoder;

static struct {
    SBC_ENC_PARAMS params;
    bool ready;
} s_encoder;

esp_err_t bt_hfp_msbc_decoder_reset(void)
{
    /* One channel, PCM stride 1, not enhanced, mSBC framing. */
    OI_STATUS status = OI_CODEC_SBC_DecoderReset(
        &s_decoder.context, s_decoder.context_data,
        sizeof(s_decoder.context_data), 1, 1, FALSE, TRUE);
    s_decoder.ready = OI_SUCCESS(status);
    return s_decoder.ready ? ESP_OK : ESP_FAIL;
}

esp_err_t bt_hfp_msbc_encoder_reset(void)
{
    memset(&s_encoder.params, 0, sizeof(s_encoder.params));
    s_encoder.params.sbc_mode = SBC_MODE_MSBC;
    s_encoder.params.s16NumOfBlocks = 15;
    s_encoder.params.s16NumOfSubBands = 8;
    s_encoder.params.s16AllocationMethod = SBC_LOUDNESS;
    s_encoder.params.s16BitPool = 26;
    s_encoder.params.s16ChannelMode = SBC_MONO;
    s_encoder.params.s16NumOfChannels = 1;
    s_encoder.params.s16SamplingFreq = SBC_sf16000;
    SBC_Encoder_Init(&s_encoder.params);
    s_encoder.ready = true;
    return ESP_OK;
}

bool bt_hfp_msbc_decode(const uint8_t *frame, size_t frame_bytes,
                        int16_t *pcm_out)
{
    if (frame == NULL || pcm_out == NULL || !s_decoder.ready ||
        frame_bytes != BT_HFP_MSBC_FRAME_BYTES) {
        return false;
    }
    const OI_BYTE *cursor = frame;
    OI_UINT32 remaining = (OI_UINT32)frame_bytes;
    OI_UINT32 pcm_bytes = BT_HFP_MSBC_FRAME_SAMPLES * sizeof(int16_t);
    OI_STATUS status = OI_CODEC_SBC_DecodeFrame(
        &s_decoder.context, &cursor, &remaining, (OI_INT16 *)pcm_out,
        &pcm_bytes);
    if (status == OI_STATUS_INVALID_PARAMETERS) {
        /* A corrupt header can leave the decoder unusable until reset. */
        (void)bt_hfp_msbc_decoder_reset();
    }
    return OI_SUCCESS(status) &&
           pcm_bytes == BT_HFP_MSBC_FRAME_SAMPLES * sizeof(int16_t);
}

bool bt_hfp_msbc_encode(const int16_t *pcm, uint8_t *frame_out)
{
    if (pcm == NULL || frame_out == NULL || !s_encoder.ready) return false;
    memcpy(s_encoder.params.as16PcmBuffer, pcm,
           BT_HFP_MSBC_FRAME_SAMPLES * sizeof(int16_t));
    s_encoder.params.pu8Packet = frame_out;
    SBC_Encoder(&s_encoder.params);
    return s_encoder.params.u16PacketLength == BT_HFP_MSBC_FRAME_BYTES &&
           frame_out[0] == BT_HFP_MSBC_SYNC_BYTE;
}

#else /* host builds and the mock-stack device image */

/* The host has no SBC codec. This stand-in keeps the framing rules (57 bytes,
 * sync byte first, 120 samples) so routing can be tested: decoding gives 120
 * samples equal to the frame's second byte, and encoding stores the first
 * sample's low byte there. */
static bool s_decoder_ready;
static bool s_encoder_ready;

esp_err_t bt_hfp_msbc_decoder_reset(void)
{
    s_decoder_ready = true;
    return ESP_OK;
}

esp_err_t bt_hfp_msbc_encoder_reset(void)
{
    s_encoder_ready = true;
    return ESP_OK;
}

bool bt_hfp_msbc_decode(const uint8_t *frame, size_t frame_bytes,
                        int16_t *pcm_out)
{
    if (frame == NULL || pcm_out == NULL || !s_decoder_ready ||
        frame_bytes != BT_HFP_MSBC_FRAME_BYTES ||
        frame[0] != BT_HFP_MSBC_SYNC_BYTE) {
        return false;
    }
    for (size_t i = 0; i < BT_HFP_MSBC_FRAME_SAMPLES; i++) {
        pcm_out[i] = (int16_t)frame[1];
    }
    return true;
}

bool bt_hfp_msbc_encode(const int16_t *pcm, uint8_t *frame_out)
{
    if (pcm == NULL || frame_out == NULL || !s_encoder_ready) return false;
    memset(frame_out, 0, BT_HFP_MSBC_FRAME_BYTES);
    frame_out[0] = BT_HFP_MSBC_SYNC_BYTE;
    frame_out[1] = (uint8_t)pcm[0];
    return true;
}

#endif
