#include "afh_report.h"

#include <string.h>

void afh_report_init(afh_report_t *r)
{
    if (r == NULL) return;
    memset(r, 0, sizeof(*r));
}

uint8_t afh_report_strength(int rssi_dbm)
{
    int s = rssi_dbm + 100;
    if (s < 1) s = 1;
    if (s > (int)AFH_REPORT_STRENGTH_MAX) s = (int)AFH_REPORT_STRENGTH_MAX;
    return (uint8_t)s;
}

void afh_report_scan_begin(afh_report_t *r)
{
    if (r == NULL) return;
    memset(r->current, 0, sizeof(r->current));
}

void afh_report_scan_add(afh_report_t *r, unsigned channel, int rssi_dbm)
{
    if (r == NULL || channel < 1U || channel > AFH_REPORT_CHANNELS) return;
    const uint8_t s = afh_report_strength(rssi_dbm);
    if (s > r->current[channel - 1U]) r->current[channel - 1U] = s;
}

void afh_report_scan_end(afh_report_t *r)
{
    if (r == NULL) return;
    if (r->next >= AFH_REPORT_SCANS) r->next = 0U;
    memcpy(r->scans[r->next], r->current, sizeof(r->current));
    r->next = (r->next + 1U) % AFH_REPORT_SCANS;
}

void afh_report_get(const afh_report_t *r, uint8_t out[AFH_REPORT_CHANNELS])
{
    if (out == NULL) return;
    memset(out, 0, AFH_REPORT_CHANNELS);
    if (r == NULL) return;
    for (unsigned s = 0U; s < AFH_REPORT_SCANS; ++s) {
        for (unsigned c = 0U; c < AFH_REPORT_CHANNELS; ++c) {
            if (r->scans[s][c] > out[c]) out[c] = r->scans[s][c];
        }
    }
}

bool afh_report_command(const uint8_t strength[AFH_REPORT_CHANNELS],
                        char *out, size_t out_sz)
{
    static const char prefix[] = "AFH WIFI ";
    static const char digits[] = "0123456789ABCDEF";
    const size_t prefix_len = sizeof(prefix) - 1U;
    if (strength == NULL || out == NULL ||
        out_sz < prefix_len + AFH_REPORT_CHANNELS * 2U + 1U) {
        return false;
    }
    memcpy(out, prefix, prefix_len);
    char *p = out + prefix_len;
    for (unsigned c = 0U; c < AFH_REPORT_CHANNELS; ++c) {
        uint8_t s = strength[c];
        if (s > AFH_REPORT_STRENGTH_MAX) s = (uint8_t)AFH_REPORT_STRENGTH_MAX;
        *p++ = digits[s >> 4];
        *p++ = digits[s & 0x0fU];
    }
    *p = '\0';
    return true;
}
