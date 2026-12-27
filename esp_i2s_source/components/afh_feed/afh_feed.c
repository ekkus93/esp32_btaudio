#include "afh_feed.h"

#ifdef ESP_PLATFORM

#include <stdio.h>
#include <string.h>

#include "bt_link.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "afh_feed";

#define AFH_FEED_STACK 4096
#define AFH_FEED_MAX_APS 24

static TaskHandle_t s_task;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static afh_feed_status_t s_status;
static afh_report_t s_report;

static void count(uint32_t *counter)
{
    portENTER_CRITICAL(&s_lock);
    if (*counter != UINT32_MAX) (*counter)++;
    portEXIT_CRITICAL(&s_lock);
}

static esp_err_t scan_once(void)
{
    /* Short active dwell: the access point and the radio stream share this
     * radio and wait while it is away. */
    wifi_scan_config_t cfg = {
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = { .active = { .min = 40, .max = 70 } },
    };
    esp_err_t err = esp_wifi_scan_start(&cfg, true);
    if (err != ESP_OK) return err;

    static wifi_ap_record_t aps[AFH_FEED_MAX_APS];
    uint16_t n = AFH_FEED_MAX_APS;
    err = esp_wifi_scan_get_ap_records(&n, aps);
    if (err != ESP_OK) {
        (void)esp_wifi_clear_ap_list();
        return err;
    }

    afh_report_scan_begin(&s_report);
    for (uint16_t i = 0; i < n; ++i) {
        afh_report_scan_add(&s_report, aps[i].primary, aps[i].rssi);
    }
    /* Our own access point is not in the scan and is the nearest of all. */
    wifi_mode_t mode = WIFI_MODE_NULL;
    uint8_t primary = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    if (esp_wifi_get_mode(&mode) == ESP_OK &&
        (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA) &&
        esp_wifi_get_channel(&primary, &second) == ESP_OK) {
        afh_report_scan_add(&s_report, primary, 0);
    }
    afh_report_scan_end(&s_report);
    return ESP_OK;
}

static void report_once(void)
{
    uint8_t strength[AFH_REPORT_CHANNELS];
    char cmd[AFH_REPORT_CMD_MAX];
    afh_report_get(&s_report, strength);
    if (!afh_report_command(strength, cmd, sizeof(cmd))) return;

    bt_link_cmd_state_t state = BT_LINK_CMD_TIMEOUT;
    char result[BT_LINK_FIELD_MAX] = {0};
    char data[BT_LINK_FIELD_MAX] = {0};
    const esp_err_t err = bt_link_send(cmd, &state, result, sizeof(result),
                                       data, sizeof(data));
    const bool ok = err == ESP_OK && state == BT_LINK_CMD_DONE_OK;
    count(ok ? &s_status.sent_ok : &s_status.sent_failed);

    char answer[sizeof(s_status.wroom)];
    if (ok) {
        snprintf(answer, sizeof(answer), "%.*s", (int)sizeof(answer) - 1, data);
    } else {
        snprintf(answer, sizeof(answer), "no answer (%s, state %d) %.80s",
                 esp_err_to_name(err), (int)state, result);
    }
    portENTER_CRITICAL(&s_lock);
    memcpy(s_status.strength, strength, sizeof(strength));
    memcpy(s_status.wroom, answer, sizeof(answer));
    portEXIT_CRITICAL(&s_lock);
    printf("DIAG|AFH|REPORT|cmd=%s,ok=%d,wroom=%s\n", cmd, ok ? 1 : 0, answer);
    fflush(stdout);
}

static void afh_feed_task(void *arg)
{
    (void)arg;
    uint32_t wait_ms = AFH_FEED_FIRST_SCAN_MS;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
        wait_ms = AFH_FEED_INTERVAL_MS;
        const esp_err_t err = scan_once();
        if (err != ESP_OK) {
            /* Usual cause: the station is in the middle of connecting. The
             * last report stands; try again at the next interval. */
            count(&s_status.scans_failed);
            ESP_LOGW(TAG, "scan failed: %s", esp_err_to_name(err));
            continue;
        }
        count(&s_status.scans_ok);
        report_once();
    }
}

esp_err_t afh_feed_start(void)
{
    if (s_task != NULL) return ESP_OK;
    afh_report_init(&s_report);
    if (xTaskCreate(afh_feed_task, "afh_feed", AFH_FEED_STACK, NULL, 3,
                    &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    portENTER_CRITICAL(&s_lock);
    s_status.running = true;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

void afh_feed_get_status(afh_feed_status_t *out)
{
    if (out == NULL) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

void afh_feed_kick(void)
{
    if (s_task != NULL) xTaskNotifyGive(s_task);
}

#endif /* ESP_PLATFORM */
