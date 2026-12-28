#include "bt_hfp_plc.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Every length below is given for 16 kHz audio and halved for 8 kHz, so the
 * two rates cover the same stretch of time. `s` is 0 for 16 kHz and 1 for
 * 8 kHz; it is a compile-time constant in each of the two entry points, which
 * lets the compiler build a separate fixed-length copy of the loops for each
 * rate. */
#define ALWAYS_INLINE static inline __attribute__((always_inline))
#define FS ((int)BT_HFP_PLC_FRAME_SAMPLES >> s)
#define WINDOW ((int)BT_HFP_PLC_MATCH_WINDOW >> s)
#define TEMPLATE ((int)BT_HFP_PLC_TEMPLATE >> s)
#define LHIST (WINDOW + FS - 1)
#define RT ((int)BT_HFP_PLC_RECONVERGE >> s)
#define OLAL ((int)BT_HFP_PLC_OVERLAP >> s)
/* Cross-fade weight i of OLAL, falling, and its complement, rising. */
#define FALL(i) ((int32_t)s_rcos_q15[(i) << s])
#define RISE(i) (UNITY_Q15 - FALL(i))
#define MAX_RUN ((int)BT_HFP_PLC_MAX_CONCEALED_FRAMES)
#define UNITY_Q15 32768

/* Raised-cosine cross-fade, falling from ~1 to ~0, as Q15. Entry i and entry
 * 15-i sum to exactly 1.0. The 8 kHz fade uses every second entry. */
static const int16_t s_rcos_q15[BT_HFP_PLC_OVERLAP] = {
    32489, 31662, 30314, 28492, 26258, 23687, 20868, 17896,
    14872, 11900, 9081,  6510,  4276,  2454,  1106,  279,
};

static int16_t clamp16(int32_t value)
{
    if (value > INT16_MAX) return INT16_MAX;
    if (value < INT16_MIN) return INT16_MIN;
    return (int16_t)value;
}

static int32_t q15_mul(int32_t sample, int32_t gain_q15)
{
    return (sample * gain_q15) >> 15;
}

/* Fade level at the end of the n-th lost frame in a row (n >= 1): full for
 * the first, then a straight line reaching zero at the last one allowed. */
static int32_t gain_after(int run)
{
    if (run <= 1) return UNITY_Q15;
    if (run >= MAX_RUN) return 0;
    return (UNITY_Q15 * (MAX_RUN - run)) / (MAX_RUN - 1);
}

/* Sum of products of the newest TEMPLATE samples with the stretch starting at
 * `n`, and that stretch's energy, both over every `step`-th sample. */
ALWAYS_INLINE void correlate(const int16_t *hist, int n, int shift, int step,
                             int32_t *corr_out, int32_t *energy_out,
                             const int s)
{
    const int16_t *tmpl = &hist[LHIST - TEMPLATE];
    const int16_t *cand = &hist[n];
    int32_t corr = 0;
    int32_t energy = 0;
    for (int m = 0; m < TEMPLATE; m += step) {
        int32_t y = cand[m] >> shift;
        corr += (tmpl[m] >> shift) * y;
        energy += y * y;
    }
    *corr_out = corr;
    *energy_out = energy;
}

/* A candidate's score is corr / sqrt(energy). Comparing two of them as
 * corr1^2 * energy2 > corr2^2 * energy1 ranks them the same way with three
 * multiplications: the ESP32's FPU has no divide or square root, and software
 * ones here would cost more than the correlation itself. Candidates that do
 * not correlate positively never win. */
typedef struct {
    float corr_squared;
    float energy;
} match_t;

static bool match_beats(int32_t corr, int32_t energy, match_t *best)
{
    if (corr <= 0 || energy <= 0) return false;
    float corr_squared = (float)corr * (float)corr;
    float energy_f = (float)energy;
    if (corr_squared * best->energy <= best->corr_squared * energy_f) {
        return false;
    }
    best->corr_squared = corr_squared;
    best->energy = energy_f;
    return true;
}

/* Find the position in the history whose next TEMPLATE samples look most like
 * the newest TEMPLATE samples (largest normalised cross-correlation).
 *
 * The specification's search is exhaustive: 256 positions x 64 samples, too
 * slow to run inside the Bluetooth audio callback on the ESP32. This one
 * looks at every second position using every second sample, then settles the
 * exact position among the winner's neighbours with all samples: about a
 * fifth of the work, for the same answer on pitched signals. */
ALWAYS_INLINE int pattern_match(const int16_t *hist, const int s)
{
    /* Scale samples so a 64-term sum of products fits in 32 bits. Quiet
     * signals are not scaled at all, so they keep full precision. */
    int32_t peak = 0;
    for (int i = 0; i < LHIST; i++) {
        int32_t magnitude = hist[i] < 0 ? -(int32_t)hist[i] : hist[i];
        if (magnitude > peak) peak = magnitude;
    }
    int shift = 0;
    while ((peak >> shift) > 4096) shift++;

    int32_t corr;
    int32_t energy;
    int coarse = 0;
    match_t best = {0.0f, 1.0f};
    for (int n = 0; n < WINDOW; n += 2) {
        correlate(hist, n, shift, 2, &corr, &energy, s);
        if (match_beats(corr, energy, &best)) coarse = n;
    }

    int exact = coarse;
    best = (match_t){0.0f, 1.0f};
    for (int n = coarse - 1; n <= coarse + 1; n++) {
        if (n < 0 || n >= WINDOW) continue;
        correlate(hist, n, shift, 1, &corr, &energy, s);
        if (match_beats(corr, energy, &best)) exact = n;
    }
    return exact;
}

/* Scale factor (Q14) that brings the substitute to the level of the last
 * frame, limited to 0.75 .. 1.2 so a poor match cannot swell or vanish. */
ALWAYS_INLINE int32_t amplitude_match_q14(const int16_t *hist, int lag,
                                          const int s)
{
    int count = LHIST - lag < FS ? LHIST - lag : FS;
    int32_t recent = 0;
    int32_t source = 0;
    for (int i = 0; i < count; i++) {
        int32_t x = hist[LHIST - count + i];
        int32_t y = hist[lag + i];
        recent += x < 0 ? -x : x;
        source += y < 0 ? -y : y;
    }
    if (source == 0) return 16384;
    int64_t scale = ((int64_t)recent * 16384) / source;
    if (scale < 12288) return 12288;
    if (scale > 19661) return 19661;
    return (int32_t)scale;
}

void bt_hfp_plc_reset(bt_hfp_plc_t *plc)
{
    if (plc == NULL) return;
    memset(plc, 0, sizeof(*plc));
    plc->gain_q15 = UNITY_Q15;
}

void bt_hfp_plc_reset_narrowband(bt_hfp_plc_t *plc)
{
    if (plc == NULL) return;
    bt_hfp_plc_reset(plc);
    plc->narrowband = true;
}

ALWAYS_INLINE void good_frame(bt_hfp_plc_t *plc, const int16_t *in,
                              int16_t *out, const int s)
{
    int16_t *next = &plc->hist[LHIST];
    int i = 0;
    if (plc->bad_run > 0U) {
        /* The decoder's filters need a few milliseconds to settle after a
         * loss: keep playing the (faded) substitute, then blend across. */
        for (; i < RT; i++) {
            out[i] = clamp16(q15_mul(next[i], plc->gain_q15));
        }
        for (; i < RT + OLAL; i++) {
            int32_t old = q15_mul(next[i], plc->gain_q15);
            out[i] = clamp16(q15_mul(old, FALL(i - RT)) +
                             q15_mul(in[i], RISE(i - RT)));
        }
    }
    for (; i < FS; i++) out[i] = in[i];

    memcpy(next, out, (size_t)FS * sizeof(plc->hist[0]));
    memmove(plc->hist, &plc->hist[FS], (size_t)LHIST * sizeof(plc->hist[0]));
    plc->bad_run = 0U;
    plc->gain_q15 = UNITY_Q15;
    plc->primed = true;
}

void bt_hfp_plc_good_frame(bt_hfp_plc_t *plc, const int16_t *in, int16_t *out)
{
    if (plc == NULL || in == NULL || out == NULL) return;
    if (plc->narrowband) {
        good_frame(plc, in, out, 1);
    } else {
        good_frame(plc, in, out, 0);
    }
}

ALWAYS_INLINE void bad_frame(bt_hfp_plc_t *plc, const int16_t *zir,
                             int16_t *out, const int s)
{
    int16_t *hist = plc->hist;
    int16_t *next = &hist[LHIST];
    plc->bad_run++;
    const int total = FS + RT + OLAL;
    int i = 0;

    if (plc->bad_run == 1U) {
        /* Replication starts just after the stretch that matched. */
        int lag = pattern_match(hist, s) + TEMPLATE;
        int32_t scale_q14 = amplitude_match_q14(hist, lag, s);
        plc->lag = (uint16_t)lag;

        /* Blend from the decoder's own tail into the scaled substitute...
         * At 8 kHz there is no decoder here and so no tail: the substitute
         * starts at once, which already continues the waveform. */
        for (; s == 0 && i < OLAL; i++) {
            int32_t tail = zir != NULL ? zir[i] : 0;
            int32_t sub = (scale_q14 * hist[lag + i]) >> 14;
            next[i] = clamp16(q15_mul(tail, FALL(i)) + q15_mul(sub, RISE(i)));
        }
        for (; i < FS; i++) {
            next[i] = clamp16((scale_q14 * hist[lag + i]) >> 14);
        }
        /* ...and from scaled back to unscaled for what follows this frame. */
        for (; i < FS + OLAL; i++) {
            int32_t plain = hist[lag + i];
            int32_t sub = (scale_q14 * plain) >> 14;
            next[i] = clamp16(q15_mul(sub, FALL(i - FS)) +
                              q15_mul(plain, RISE(i - FS)));
        }
    }
    /* Reads may run into samples written a moment ago: that repeats the
     * matched stretch, which is the intent. */
    for (; i < total; i++) next[i] = hist[plc->lag + i];

    int32_t gain_start = plc->gain_q15;
    int32_t gain_end = gain_after((int)plc->bad_run);
    if (gain_start == gain_end && gain_end == UNITY_Q15) {
        memcpy(out, next, (size_t)FS * sizeof(out[0]));
    } else {
        /* Straight-line fade across the frame, in Q30 steps so no
         * per-sample division is needed. */
        int32_t gain_fp = gain_start * 32768; /* Q30 */
        const int32_t step_fp = ((gain_end - gain_start) * 32768) / FS;
        for (i = 0; i < FS; i++) {
            gain_fp += step_fp;
            out[i] = clamp16(q15_mul(next[i], gain_fp >> 15));
        }
    }
    plc->gain_q15 = gain_end;

    if (plc->bad_run >= (uint16_t)MAX_RUN) {
        /* Faded to silence. Forget the old audio so the next good frame
         * fades in from silence and a later loss cannot replay it. */
        memset(hist, 0, sizeof(plc->hist));
    } else {
        memmove(hist, &hist[FS],
                (size_t)(LHIST + RT + OLAL) * sizeof(hist[0]));
    }
}

bool bt_hfp_plc_bad_frame(bt_hfp_plc_t *plc, const int16_t *zir, int16_t *out)
{
    if (plc == NULL || out == NULL || !plc->primed ||
        plc->bad_run >= (uint16_t)MAX_RUN) {
        return false;
    }
    if (plc->narrowband) {
        bad_frame(plc, zir, out, 1);
    } else {
        bad_frame(plc, zir, out, 0);
    }
    return true;
}
