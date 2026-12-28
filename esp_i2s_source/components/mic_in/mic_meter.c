/* mic_meter — see mic_meter.h. Pure sample math. */
#include "mic_meter.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void mic_meter_reset(mic_meter_t *m, uint32_t sample_rate_hz, uint32_t expect_hz)
{
    memset(m, 0, sizeof(*m));
    m->sample_rate_hz = sample_rate_hz;
    /* A tone at or above Nyquist cannot be measured. */
    if (sample_rate_hz > 0U && expect_hz > 0U && expect_hz < sample_rate_hz / 2U) {
        m->expect_hz = expect_hz;
        m->coeff = 2.0 * cos(2.0 * M_PI * (double)expect_hz / (double)sample_rate_hz);
    }
}

static void finish_block(mic_meter_t *m)
{
    /* Goertzel magnitude squared, scaled so a pure tone at the bin gives the
     * same value as the block's sum of squares. */
    double mag_sq = m->q1 * m->q1 + m->q2 * m->q2 - m->coeff * m->q1 * m->q2;
    double tone = 2.0 * mag_sq / (double)MIC_METER_BLOCK;
    if (tone > m->block_sum_sq) tone = m->block_sum_sq;
    m->tone_power += tone;
    m->total_power += m->block_sum_sq;
    m->q1 = 0.0;
    m->q2 = 0.0;
    m->block_fill = 0U;
    m->block_sum_sq = 0.0;
}

void mic_meter_feed(mic_meter_t *m, const int16_t *samples, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        int32_t s = samples[i];
        int32_t mag = s < 0 ? -s : s;
        double d = (double)s;

        m->sum_sq += d * d;
        if (mag > m->peak) m->peak = mag;
        if (s == INT16_MAX || s == INT16_MIN) m->clipped++;

        if (s < -MIC_METER_HYST) {
            m->armed = true;
        } else if (s > MIC_METER_HYST && m->armed) {
            m->armed = false;
            if (m->rising == 0U) m->first_cross = m->samples;
            m->last_cross = m->samples;
            m->rising++;
        }

        if (m->expect_hz != 0U) {
            double q0 = m->coeff * m->q1 - m->q2 + d;
            m->q2 = m->q1;
            m->q1 = q0;
            m->block_sum_sq += d * d;
            if (++m->block_fill == MIC_METER_BLOCK) finish_block(m);
        }
        m->samples++;
    }
}

void mic_meter_report(const mic_meter_t *m, mic_meter_report_t *out)
{
    memset(out, 0, sizeof(*out));
    out->samples = m->samples;
    out->peak = m->peak;
    out->clipped = m->clipped;
    out->expect_hz = m->expect_hz;
    out->dbfs_x10 = -999;
    out->tone_pct = -1;

    if (m->samples > 0U) {
        double rms = sqrt(m->sum_sq / (double)m->samples);
        out->rms = (uint32_t)(rms + 0.5);
        if (rms >= 1.0) {
            out->dbfs_x10 = (int32_t)lround(200.0 * log10(rms / 32768.0));
        }
    }
    if (m->rising >= 2U && m->sample_rate_hz > 0U) {
        double span = (double)(m->last_cross - m->first_cross);
        double hz = (double)(m->rising - 1U) * (double)m->sample_rate_hz / span;
        out->est_hz = (uint32_t)(hz + 0.5);
    }
    if (m->expect_hz != 0U && m->total_power > 0.0) {
        out->tone_pct = (int32_t)lround(100.0 * m->tone_power / m->total_power);
    }
}
