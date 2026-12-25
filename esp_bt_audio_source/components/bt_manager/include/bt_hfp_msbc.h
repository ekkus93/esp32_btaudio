#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* mSBC codec for HFP wide band speech.
 *
 * With CONFIG_BT_HFP_USE_EXTERNAL_CODEC the stack hands the application
 * encoded mSBC frames and expects encoded frames back; it only adds and
 * strips the H2 header. One frame is 57 bytes and carries 120 samples
 * (7.5 ms) of 16 kHz mono 16-bit PCM.
 *
 * The decoder and the encoder are separate objects: the decoder runs in the
 * HFP incoming audio callback, the encoder on the downlink sender task. Each
 * must be used from one context at a time. */

#define BT_HFP_MSBC_FRAME_BYTES 57U
#define BT_HFP_MSBC_FRAME_SAMPLES 120U
#define BT_HFP_MSBC_SAMPLE_RATE_HZ 16000U
#define BT_HFP_MSBC_SYNC_BYTE 0xADU
/* The stack delivers a received frame with its H2 header removed but with the
 * air packet's padding still attached: 58 bytes when it found the H2 sync
 * word, 59 when it did not and skipped one byte instead (the mSBC sync byte
 * is then at offset 1). */
#define BT_HFP_MSBC_RX_MAX_BYTES 60U

/* Locate the 57-byte mSBC frame inside a received payload: the first sync
 * byte within the first three bytes that still has a whole frame after it.
 * Returns NULL if there is none. Pure. */
const uint8_t *bt_hfp_msbc_find_frame(const uint8_t *payload,
                                      size_t payload_bytes);

/* Start from a clean filter state. Call when a call's audio opens. */
esp_err_t bt_hfp_msbc_decoder_reset(void);
esp_err_t bt_hfp_msbc_encoder_reset(void);

/* Decode one frame into exactly BT_HFP_MSBC_FRAME_SAMPLES samples. Returns
 * false, leaving pcm_out unspecified, if the frame is not a valid mSBC
 * frame. Never blocks or allocates. */
bool bt_hfp_msbc_decode(const uint8_t *frame, size_t frame_bytes,
                        int16_t *pcm_out);

/* Encode exactly BT_HFP_MSBC_FRAME_SAMPLES samples into
 * BT_HFP_MSBC_FRAME_BYTES bytes. Never blocks or allocates. */
/* Run the all-zero mSBC frame through the decoder. Used in place of a lost
 * frame: it keeps the decoder's filter state moving and gives the tail the
 * concealment (bt_hfp_plc) blends from. */
bool bt_hfp_msbc_decode_zero_frame(int16_t *pcm_out);

bool bt_hfp_msbc_encode(const int16_t *pcm, uint8_t *frame_out);

#ifdef __cplusplus
}
#endif
