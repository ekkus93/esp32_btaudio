#pragma once

/*
 * What Wi-Fi the S3 hears, in the form the WROOM32's AFH WIFI command takes:
 * one strength byte for each of channels 1..13 (0 = nothing heard, otherwise
 * RSSI + 100 limited to 1..100).
 *
 * A network is not heard in every scan, and a map that opens and closes with
 * each miss would be worse than a steady one. So the report is the strongest
 * reading of the last AFH_REPORT_SCANS scans.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFH_REPORT_CHANNELS 13U
#define AFH_REPORT_SCANS 3U
#define AFH_REPORT_STRENGTH_MAX 100U
/* "AFH WIFI " + 26 hex digits + NUL */
#define AFH_REPORT_CMD_MAX 36U

typedef struct {
    uint8_t scans[AFH_REPORT_SCANS][AFH_REPORT_CHANNELS];
    uint8_t current[AFH_REPORT_CHANNELS];   /* the scan being collected */
    unsigned next;                          /* slot the next scan goes in */
} afh_report_t;

void afh_report_init(afh_report_t *r);
/* RSSI in dBm to a strength byte, never 0: a network heard counts. */
uint8_t afh_report_strength(int rssi_dbm);
/* Start collecting a scan, add what it found, then close it. A network on a
 * channel outside 1..13 is ignored. */
void afh_report_scan_begin(afh_report_t *r);
void afh_report_scan_add(afh_report_t *r, unsigned channel, int rssi_dbm);
void afh_report_scan_end(afh_report_t *r);
/* The strongest reading per channel over the kept scans. */
void afh_report_get(const afh_report_t *r, uint8_t out[AFH_REPORT_CHANNELS]);
/* "AFH WIFI <26 hex>"; false if the buffer is too small. */
bool afh_report_command(const uint8_t strength[AFH_REPORT_CHANNELS],
                        char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif
