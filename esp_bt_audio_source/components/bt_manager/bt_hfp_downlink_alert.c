#include "bt_hfp_downlink_alert.h"

#include "bt_duplex_state.h"
#include "esp_err.h"
#include "esp_log.h"
#include "hfp_downlink.h"

static const char *TAG = "bt_hfp_dl";

#ifdef UNIT_TEST
static void (*s_before_change_hook)(void);

void bt_hfp_downlink_alert_set_before_change_hook_for_test(void (*hook)(void))
{
    s_before_change_hook = hook;
}
#endif

/* The moment between this module deciding to report and the health being
 * changed: where a report from another task can get in. */
static void before_change(void)
{
#ifdef UNIT_TEST
    if (s_before_change_hook != NULL) {
        void (*const hook)(void) = s_before_change_hook;
        s_before_change_hook = NULL;
        hook();
    }
#endif
}

void bt_hfp_downlink_alert_report(bool raised, uint32_t generation,
                                  bool *owned)
{
    if (owned == NULL) return;
    if (raised) {
        ESP_LOGW(TAG, "downlink underrun: %u frames in a row without "
                 "enough playback audio", HFP_DOWNLINK_UNDERRUN_ALERT_FRAMES);
        before_change();
        /* Only from OK: a degraded or faulted session keeps its reason.
         * Whether it was OK is decided together with the change. */
        bool changed = false;
        (void)bt_duplex_change_health_if(generation, BT_AUDIO_HEALTH_OK, NULL,
                                         BT_AUDIO_HEALTH_DEGRADED,
                                         ESP_ERR_TIMEOUT,
                                         BT_HFP_DOWNLINK_UNDERRUN_TEXT,
                                         &changed);
        *owned = changed;
        return;
    }
    if (*owned) {
        *owned = false;
        ESP_LOGI(TAG, "downlink underrun cleared");
        before_change();
        /* Only what this alert set: degraded, and still for this reason. */
        (void)bt_duplex_change_health_if(generation, BT_AUDIO_HEALTH_DEGRADED,
                                         BT_HFP_DOWNLINK_UNDERRUN_TEXT,
                                         BT_AUDIO_HEALTH_OK, ESP_OK, NULL,
                                         NULL);
    }
}
