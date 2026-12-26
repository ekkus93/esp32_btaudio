#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Packet-loss concealment for decoded mSBC audio (16 kHz mono, 120 samples
 * per frame). It follows the waveform-substitution method of the HFP 1.6
 * specification, appendix B: a lost frame is replaced by the stretch of
 * recent output that best continues the signal, cross-faded in and out.
 *
 * ESP-IDF's own copy of this algorithm is compiled out when the application
 * owns the codec (CONFIG_BT_HFP_USE_EXTERNAL_CODEC), so this module stands in
 * for it. It is plain C with no platform calls and no allocation, and it uses
 * integer arithmetic except for one comparison per candidate position.
 *
 * Unlike the specification's version, the substitute fades out: the first
 * lost frame plays at full level, later ones ramp down, and after
 * BT_HFP_PLC_MAX_CONCEALED_FRAMES in a row concealment stops and the output
 * is left to go silent. */

#define BT_HFP_PLC_FRAME_SAMPLES 120U
#define BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES (BT_HFP_PLC_FRAME_SAMPLES / 2U)
#define BT_HFP_PLC_MAX_CONCEALED_FRAMES 8U

#define BT_HFP_PLC_MATCH_WINDOW 256U  /* candidate start positions (16 ms) */
#define BT_HFP_PLC_TEMPLATE 64U       /* samples compared per position (4 ms) */
#define BT_HFP_PLC_HISTORY \
    (BT_HFP_PLC_MATCH_WINDOW + BT_HFP_PLC_FRAME_SAMPLES - 1U)
#define BT_HFP_PLC_RECONVERGE 36U     /* decoder settling time after a loss */
#define BT_HFP_PLC_OVERLAP 16U        /* cross-fade length */
#define BT_HFP_PLC_BUFFER_SAMPLES \
    (BT_HFP_PLC_HISTORY + BT_HFP_PLC_FRAME_SAMPLES + \
     BT_HFP_PLC_RECONVERGE + BT_HFP_PLC_OVERLAP)

typedef struct {
    int16_t hist[BT_HFP_PLC_BUFFER_SAMPLES];
    uint16_t lag;        /* where in hist the substitute is copied from */
    uint16_t bad_run;    /* lost frames in a row, saturating at the maximum */
    int32_t gain_q15;    /* fade level at the end of the last lost frame */
    bool primed;         /* at least one good frame seen since reset */
    bool narrowband;     /* 8 kHz audio in 60-sample frames */
} bt_hfp_plc_t;

void bt_hfp_plc_reset(bt_hfp_plc_t *plc);

/* Reset for 8 kHz audio (CVSD as the controller delivers it): frames are
 * BT_HFP_PLC_NARROWBAND_FRAME_SAMPLES long and every other length is halved
 * too. There is no decoder tail at this rate, so bad_frame ignores `zir`. */
void bt_hfp_plc_reset_narrowband(bt_hfp_plc_t *plc);

/* Pass every correctly decoded frame through here. Normally `out` is a copy
 * of `in`; in the first good frame after a loss the start is blended with the
 * substitute signal while the decoder settles. `in` and `out` may be the same
 * buffer. */
void bt_hfp_plc_good_frame(bt_hfp_plc_t *plc, const int16_t *in,
                           int16_t *out);

/* Produce a substitute for one lost frame. `zir` is what the decoder gives
 * for the all-zero frame (bt_hfp_msbc_decode_zero_frame), or NULL to treat it
 * as silence; it may be the same buffer as `out`. Returns false, leaving
 * `out` untouched, when there is nothing to conceal with: no good frame yet,
 * or too many lost frames in a row. */
bool bt_hfp_plc_bad_frame(bt_hfp_plc_t *plc, const int16_t *zir,
                          int16_t *out);

#ifdef __cplusplus
}
#endif
