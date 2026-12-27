#pragma once

/* Scans Wi-Fi now and then and reports what it hears to the WROOM32 (command
 * AFH WIFI over bt_link). The S3's own access point counts at full strength:
 * it sits next to the WROOM32. */

#include "afh_report.h"

#ifdef ESP_PLATFORM
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* First scan this long after start, then one every interval. A scan takes
 * the radio off its own channel for about a second. */
#define AFH_FEED_FIRST_SCAN_MS 8000U
#define AFH_FEED_INTERVAL_MS 120000U

typedef struct {
    bool running;
    uint32_t scans_ok;
    uint32_t scans_failed;
    uint32_t sent_ok;
    uint32_t sent_failed;
    uint8_t strength[AFH_REPORT_CHANNELS];   /* the last report */
    char wroom[160];                         /* the WROOM32's last answer */
} afh_feed_status_t;

/* Needs wifi_mgr and bt_link up. */
esp_err_t afh_feed_start(void);
void afh_feed_get_status(afh_feed_status_t *out);
/* Scan and report now instead of at the next interval. */
void afh_feed_kick(void);

#ifdef __cplusplus
}
#endif
#endif /* ESP_PLATFORM */
