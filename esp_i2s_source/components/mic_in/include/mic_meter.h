/*
 * mic_meter — pure measurement of a mono s16 PCM stream: level, dominant
 * frequency and how much of the energy sits at an expected test-tone
 * frequency. Host-tested; no hardware or RTOS dependencies.
 *
 * Feed samples with mic_meter_feed(), then read a report. The frequency
 * estimate counts rising zero crossings with hysteresis. It is accurate for a
 * clean single tone and reads high when strong noise is added; use the tone
 * share to judge a noisy signal. The tone share is a Goertzel
 * filter at the expected frequency; it is measured over a whole number of
 * blocks, so leakage is small when the tone lasts for the window.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Goertzel block length in samples. At 16 kHz this is 50 ms (20 Hz bins). */
#define MIC_METER_BLOCK 800U
/* Zero-crossing hysteresis: the signal must swing past +/- this to count. */
#define MIC_METER_HYST 256

typedef struct {
    uint32_t sample_rate_hz;
    uint32_t expect_hz;        /* 0 = no expected tone */
    double   coeff;            /* 2*cos(2*pi*expect/fs) */
    uint64_t samples;
    double   sum_sq;
    int32_t  peak;             /* largest |sample| seen */
    uint64_t clipped;          /* samples at full scale */
    uint64_t rising;           /* rising zero crossings */
    uint64_t first_cross;      /* sample index of first / last rising crossing */
    uint64_t last_cross;
    bool     armed;            /* signal has been below -HYST since last crossing */
    /* Goertzel state for the block in progress, and totals of finished blocks */
    double   q1, q2;
    uint32_t block_fill;
    double   block_sum_sq;
    double   tone_power;       /* sum over finished blocks of tone energy */
    double   total_power;      /* sum over finished blocks of total energy */
} mic_meter_t;

typedef struct {
    uint64_t samples;
    uint32_t rms;              /* 0..32768 */
    int32_t  dbfs_x10;         /* RMS in dBFS * 10; -999 when silent */
    int32_t  peak;
    uint64_t clipped;
    uint32_t est_hz;           /* dominant frequency, 0 if none found */
    uint32_t expect_hz;
    int32_t  tone_pct;         /* share of energy at expect_hz, 0..100; -1 if unknown */
} mic_meter_report_t;

/* Start a fresh measurement window. expect_hz 0 disables the tone share. */
void mic_meter_reset(mic_meter_t *m, uint32_t sample_rate_hz, uint32_t expect_hz);
void mic_meter_feed(mic_meter_t *m, const int16_t *samples, size_t count);
void mic_meter_report(const mic_meter_t *m, mic_meter_report_t *out);

#ifdef __cplusplus
}
#endif
