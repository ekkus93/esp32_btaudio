#include "bt_hfp_downlink_alert.h"

#include <string.h>

#include "bt_duplex_state.h"
#include "esp_err.h"
#include "esp_log.h"
#include "hfp_downlink.h"

static const char *TAG = "bt_hfp_dl";

void bt_hfp_downlink_alert_report(bool raised, uint32_t generation,
                                  bool *owned)
{
    if (owned == NULL) return;
    static bt_duplex_snapshot_t snapshot; /* off the task stack; one sender */
    if (bt_duplex_get_snapshot(&snapshot) != ESP_OK || !snapshot.peer_valid ||
        snapshot.session_generation != generation) {
        *owned = false;
        return;
    }
    if (raised) {
        ESP_LOGW(TAG, "downlink underrun: %u frames in a row without "
                 "enough playback audio", HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
        if (snapshot.health == BT_AUDIO_HEALTH_OK &&
            bt_duplex_set_health(generation, snapshot.peer_mac,
                                 BT_AUDIO_HEALTH_DEGRADED, ESP_ERR_TIMEOUT,
                                 BT_HFP_DOWNLINK_UNDERRUN_TEXT) == ESP_OK) {
            *owned = true;
        }
        return;
    }
    if (*owned) {
        *owned = false;
        ESP_LOGI(TAG, "downlink underrun cleared");
        if (snapshot.health == BT_AUDIO_HEALTH_DEGRADED &&
            strcmp(snapshot.last_error_text,
                   BT_HFP_DOWNLINK_UNDERRUN_TEXT) == 0) {
            (void)bt_duplex_set_health(generation, snapshot.peer_mac,
                                       BT_AUDIO_HEALTH_OK, ESP_OK, NULL);
        }
    }
}
