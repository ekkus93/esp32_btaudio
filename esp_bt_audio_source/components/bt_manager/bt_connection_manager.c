#include <string.h>
#include <time.h>
#include <inttypes.h> // Add for PRIu32 macros
#include <stdarg.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "bt_idf_compat.h"
#include "esp_avrc_api.h"
#include "bt_app_core.h"
#include "bt_source.h"
#include "esp_rom_sys.h"
#include "util_safe.h"
#include "platform_timing.h"
#include "nvs_storage.h"
#if defined(ESP_PLATFORM) && !defined(UNIT_TEST)
#include "esp_timer.h"
#define BT_RECONNECT_DEFERRED 1
#else
#define BT_RECONNECT_DEFERRED 0
#endif

static const char *TAG = "BT_CONNECTION_MGR";

#define safe_memset util_safe_memset
#define safe_memcpy util_safe_memcpy

/* Static variables for connection management */
static bt_connection_state_t s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
static bt_streaming_state_t s_streaming_state = BT_STREAMING_STATE_STOPPED;
static bt_connection_info_t s_connection_info = {0};
static bt_streaming_info_t s_streaming_info = {0};
static esp_a2d_connection_state_t s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
static esp_a2d_audio_state_t s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;

/* Reconnection parameters */
#define BT_RECONNECT_MAX_ATTEMPTS 5
/* Pause between attempts. While an attempt is paging (about 5 s) the board
 * hardly hears anyone else, so the pause is also the window in which a
 * different headset can get its link in; that takes up to two page-scan
 * intervals (2.56 s), so 2 s was too short. */
#define BT_RECONNECT_DELAY_MS 4000
static uint8_t s_reconnect_attempts = 0;
/* A device that connected at the link level while an attempt to the old
 * headset was in flight: its own A2DP connection was turned away by the
 * stack, so we connect to it once that attempt has ended. */
static bool s_takeover_pending = false;
static esp_bd_addr_t s_takeover_addr;
static uint8_t s_attempts_before_takeover = 0;
/* A turned-away device normally drops its link within seconds, so the board
 * pages it. That is only worth doing while it is likely still there: while
 * its link is up, or for this long after the link went. */
#define BT_TAKEOVER_WINDOW_MS 30000U
static uint64_t s_takeover_noted_ms = 0;
static bool s_takeover_linked = false;

static bool takeover_is_fresh(void)
{
    return s_takeover_linked ||
           platform_get_time_ms() - s_takeover_noted_ms <= BT_TAKEOVER_WINDOW_MS;
}
/* Our connection to that device is being set up. */
static bool s_takeover_in_flight = false;
/* The first try can run into the device still clearing away the connection
 * we refused (seen: failure within 160 ms), so it gets a second one. */
#define BT_TAKEOVER_TRIES 2U
#define BT_TAKEOVER_RETRY_DELAY_MS 1500U
static uint8_t s_takeover_tries = 0;
static bool s_takeover_retry_due = false;
/* An outgoing reconnection is paging. The stack reports no CONNECTING state
 * for it, so this is the only record that one is in flight. */
static bool s_outgoing_attempt = false;
static bool s_auto_reconnect = true;
static uint32_t s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
static char s_last_connected_addr[(ESP_BD_ADDR_LEN*2)+6] = {0}; // XX:XX:XX:XX:XX:XX format

#if CONFIG_BT_MOCK_TESTING
static esp_err_t s_test_reconnect_results[8];
static size_t s_test_reconnect_results_len;
static size_t s_test_reconnect_results_idx;
#endif

/* Callback functions */
static bt_connection_callback_t s_connection_callback = NULL;
static void *s_connection_callback_data = NULL;
static bt_stream_callback_t s_stream_callback = NULL;
static void *s_stream_callback_data = NULL;

/* Function declarations */
static void bt_connection_state_handler(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr);
static void bt_audio_state_handler(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr);
static void attempt_reconnection(void);
static esp_err_t initiate_connection(esp_bd_addr_t addr);
static void update_connection_state(bt_connection_state_t new_state);
static void update_streaming_state(bt_streaming_state_t new_state);
#ifdef UNIT_TEST
void bt_connection_manager_reset_state_for_test(void);
#endif

/*
 * A2DP connection state callback
 */
#if BT_RECONNECT_DEFERRED
static esp_timer_handle_t s_reconnect_timer;

/* While the board pages the old headset it cannot be reached by anyone
 * else. Retries therefore page for 2.56 s, not the stack's 5.12 s: with the
 * 4 s pause that leaves a listening gap in any 5 s stretch, which is how
 * long a headset trying to connect to us keeps paging. Units of 0.625 ms. */
#define BT_RECONNECT_PAGE_TIMEOUT 0x1000
#define BT_DEFAULT_PAGE_TIMEOUT   0x2000
static bool s_short_page_timeout;

static void set_short_page_timeout(bool enable)
{
    if (enable == s_short_page_timeout) return;
    if (esp_bt_gap_set_page_timeout(enable ? BT_RECONNECT_PAGE_TIMEOUT
                                           : BT_DEFAULT_PAGE_TIMEOUT) == ESP_OK) {
        s_short_page_timeout = enable;
    }
}

/* esp_timer task. Only starts the connection; the stack's own CONNECTING and
 * DISCONNECTED events then drive the state in the A2DP callback as usual. */
static void reconnect_timer_fired(void *arg)
{
    (void)arg;
    esp_bd_addr_t addr;
    if (s_takeover_retry_due) {
        s_takeover_retry_due = false;
        if (s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_DISCONNECTED &&
            initiate_connection(s_takeover_addr) == ESP_OK) {
            s_takeover_in_flight = true;
        }
        return;
    }
    /* Anything that happened during the wait wins: another connection, an
     * explicit disconnect, or the reconnect target being cleared. */
    if (!s_auto_reconnect || s_last_connected_addr[0] == '\0' ||
        s_a2d_conn_state != ESP_A2D_CONNECTION_STATE_DISCONNECTED ||
        !util_parse_mac(s_last_connected_addr, addr)) {
        return;
    }
    set_short_page_timeout(true);
    if (initiate_connection(addr) == ESP_OK) {
        s_outgoing_attempt = true;
    } else {
        ESP_LOGE(TAG, "Failed to initiate reconnection");
    }
}

static void cancel_pending_reconnection(void)
{
    s_takeover_retry_due = false;
    if (s_reconnect_timer != NULL) (void)esp_timer_stop(s_reconnect_timer);
}

/* Returns false if the wait could not be scheduled. */
static bool schedule_reconnection(uint32_t delay_ms)
{
    if (s_reconnect_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = reconnect_timer_fired,
            .name = "bt_reconnect",
        };
        if (esp_timer_create(&args, &s_reconnect_timer) != ESP_OK) {
            s_reconnect_timer = NULL;
            return false;
        }
    }
    (void)esp_timer_stop(s_reconnect_timer);
    return esp_timer_start_once(s_reconnect_timer,
                                (uint64_t)delay_ms * 1000ULL) == ESP_OK;
}
#else
static void cancel_pending_reconnection(void) { s_takeover_retry_due = false; }
static void set_short_page_timeout(bool enable) { (void)enable; }
#endif

static void resume_round_after_takeover(void)
{
    if (s_attempts_before_takeover != 0U) {
        s_reconnect_attempts = s_attempts_before_takeover;
        s_attempts_before_takeover = 0;
    }
}

static void bt_connection_state_handler(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr)
{
    ESP_LOGI(TAG, "Connection state changed: %d", state);  // NOLINT(bugprone-branch-clone)
    const esp_a2d_connection_state_t previous_state = s_a2d_conn_state;
    s_a2d_conn_state = state;
    char addr_str[sizeof(s_last_connected_addr)] = {0};
    
    switch (state) {
        case ESP_A2D_CONNECTION_STATE_DISCONNECTED:
            ESP_LOGI(TAG, "Device disconnected");  // NOLINT(bugprone-branch-clone)
            s_outgoing_attempt = false;
            update_connection_state(BT_CONNECTION_STATE_DISCONNECTED);
            
            /* Save last connected address for reconnection */
            if (s_auto_reconnect && s_last_connected_addr[0] != '\0') {
                /* Only the loss of a connection that was up starts a fresh
                 * round. A DISCONNECTED that ends one of our own attempts
                 * must keep the count, or the round never ends: the board
                 * then pages the old headset for ever and a different one
                 * cannot get in. */
                if (previous_state == ESP_A2D_CONNECTION_STATE_CONNECTED ||
                    previous_state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
                    s_reconnect_attempts = 0;
                }
                if (s_takeover_in_flight) {
                    /* Our connection to the other device failed: the round
                     * for the headset carries on where it stopped. */
                    s_takeover_in_flight = false;
                    if (s_takeover_tries < BT_TAKEOVER_TRIES && takeover_is_fresh()) {
                        s_takeover_tries++;
#if BT_RECONNECT_DEFERRED
                        s_takeover_retry_due = true;
                        if (schedule_reconnection(BT_TAKEOVER_RETRY_DELAY_MS)) {
                            break;
                        }
                        s_takeover_retry_due = false;
#else
                        if (initiate_connection(s_takeover_addr) == ESP_OK) {
                            s_takeover_in_flight = true;
                            break;
                        }
#endif
                    }
                    resume_round_after_takeover();
                } else if (s_takeover_pending) {
                    s_takeover_pending = false;
                    if (takeover_is_fresh()) {
                        set_short_page_timeout(false);
                        ESP_LOGI(TAG, "Connecting to the device that was turned away earlier");
                        if (initiate_connection(s_takeover_addr) == ESP_OK) {
                            s_takeover_in_flight = true;
                            s_takeover_tries = 1;
                            break;
                        }
                        ESP_LOGW(TAG, "Could not start that connection");
                    }
                    resume_round_after_takeover();
                }
                attempt_reconnection();
            }
            break;
            
        case ESP_A2D_CONNECTION_STATE_CONNECTING:
            ESP_LOGI(TAG, "Connecting to device");  // NOLINT(bugprone-branch-clone)
            /* A connection is on its way, ours or a peer's: a retry that is
             * still waiting must not start another one on top of it. */
            cancel_pending_reconnection();
            if (s_takeover_pending &&
                memcmp(bd_addr, s_takeover_addr, sizeof(s_takeover_addr)) == 0) {
                s_takeover_pending = false; /* it got through by itself */
            }
            update_connection_state(BT_CONNECTION_STATE_CONNECTING);
            break;
            
        case ESP_A2D_CONNECTION_STATE_CONNECTED:
            ESP_LOGI(TAG, "Connected to device");  // NOLINT(bugprone-branch-clone)
            cancel_pending_reconnection();
            set_short_page_timeout(false);
            s_takeover_pending = false;
            s_takeover_in_flight = false;
            s_attempts_before_takeover = 0;
            s_outgoing_attempt = false;
            util_format_mac(bd_addr, addr_str, sizeof(addr_str));
            safe_memset(s_last_connected_addr, sizeof(s_last_connected_addr), 0, sizeof(s_last_connected_addr));
            safe_memcpy(s_last_connected_addr, sizeof(s_last_connected_addr), addr_str, strlen(addr_str));
            safe_memset(s_connection_info.addr, sizeof(s_connection_info.addr), 0, sizeof(s_connection_info.addr));
            safe_memcpy(s_connection_info.addr, sizeof(s_connection_info.addr), addr_str, strlen(addr_str));
            s_connection_info.connect_time = (uint32_t)time(NULL);
            s_reconnect_attempts = 0;
            update_connection_state(BT_CONNECTION_STATE_CONNECTED);
            /* Persist last-connected MAC to NVS for auto-reconnect on next boot */
            {
                esp_err_t nvs_err = nvs_storage_set_last_connected_mac(s_last_connected_addr);
                if (nvs_err != ESP_OK) {
                    ESP_LOGW(TAG, "Failed to persist last-connected MAC to NVS: %d", nvs_err);  // NOLINT(bugprone-branch-clone)
                }
            }
            break;
            
        case ESP_A2D_CONNECTION_STATE_DISCONNECTING:
            ESP_LOGI(TAG, "Disconnecting from device");  // NOLINT(bugprone-branch-clone)
            update_connection_state(BT_CONNECTION_STATE_DISCONNECTING);
            break;
            
        default:
            ESP_LOGW(TAG, "Unhandled A2DP connection state: %d", state);  // NOLINT(bugprone-branch-clone)
            break;
    }
    
    /* Notify application via callback */
    if (s_connection_callback) {
        bt_connection_info_t info;
        safe_memcpy(&info, sizeof(info), &s_connection_info, sizeof(bt_connection_info_t));
        s_connection_callback(&info, s_connection_callback_data);
    }
}

/* 
 * A2DP audio state callback
 */
static void bt_audio_state_handler(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr)
{
    ESP_LOGI(TAG, "Audio state changed: %d", state);  // NOLINT(bugprone-branch-clone)
    s_a2d_audio_state = state;
    
    switch (state) {
#if ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND != ESP_A2D_AUDIO_STATE_STOPPED
        case ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND:
            // Remote pause without full stop; keep connection but mark paused
            s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
            update_streaming_state(BT_STREAMING_STATE_PAUSED);
            ESP_LOGI(TAG, "Audio streaming suspended by remote");
            break;
#endif

        case ESP_A2D_AUDIO_STATE_STOPPED: {
            /* When the enum values are identical we still want the
             * REMOTE_SUSPEND behavior. Treat STOPPED as a suspend if we
             * were streaming or if the enum equals REMOTE_SUSPEND. */
            bool remote_suspend = (state == ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND) ||
                                  (s_streaming_state == BT_STREAMING_STATE_STREAMING) ||
                                  (s_streaming_state == BT_STREAMING_STATE_STARTING);
            if (remote_suspend) {
                s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
                update_streaming_state(BT_STREAMING_STATE_PAUSED);
                ESP_LOGI(TAG, "Audio streaming suspended by remote");  // NOLINT(bugprone-branch-clone)
            } else {
                update_streaming_state(BT_STREAMING_STATE_STOPPED);
                ESP_LOGI(TAG, "Audio streaming stopped");  // NOLINT(bugprone-branch-clone)
            }
            break;
        }
            
        case ESP_A2D_AUDIO_STATE_STARTED:
            // When we first get started state, consider it as "starting"
            if (s_streaming_state != BT_STREAMING_STATE_STREAMING) {
                update_streaming_state(BT_STREAMING_STATE_STARTING);
                ESP_LOGI(TAG, "Audio streaming starting");  // NOLINT(bugprone-branch-clone)
                
                // After a short delay, transition to streaming state
                // In a real implementation, this would typically be handled by data flow
                platform_delay_ms(100);
                update_streaming_state(BT_STREAMING_STATE_STREAMING);
                ESP_LOGI(TAG, "Audio streaming started");  // NOLINT(bugprone-branch-clone)
            } else {
                ESP_LOGI(TAG, "Audio streaming continues");  // NOLINT(bugprone-branch-clone)
            }
            break;
            
        default:
            ESP_LOGW(TAG, "Unhandled A2DP audio state: %d", state);  // NOLINT(bugprone-branch-clone)
            break;
    }
    
    /* Notify application via callback */
    if (s_stream_callback) {
        s_stream_callback(s_streaming_state == BT_STREAMING_STATE_STREAMING, 
                         &s_streaming_info, s_stream_callback_data);
    }
}

/*
 * Attempt reconnection to last connected device
 */
static void attempt_reconnection(void)
{
    if (s_reconnect_attempts >= BT_RECONNECT_MAX_ATTEMPTS) {
        ESP_LOGI(TAG, "Max reconnection attempts reached");  // NOLINT(bugprone-branch-clone)
        set_short_page_timeout(false);
        return;
    }
    
    ESP_LOGI(TAG, "Attempting reconnection (%d/%d) to %s",  // NOLINT(bugprone-branch-clone)
             s_reconnect_attempts + 1, BT_RECONNECT_MAX_ATTEMPTS, s_last_connected_addr);

#if BT_RECONNECT_DEFERRED
    /* Wait on a timer, not here: this runs in the Bluetooth callback task,
     * and sleeping in it stalls every other Bluetooth event for the whole
     * wait, including a different headset trying to connect. */
    if (s_reconnect_delay_ms > 0U &&
        schedule_reconnection(s_reconnect_delay_ms)) {
        s_reconnect_attempts++;
        return;
    }
#else
    /* Wait before trying to reconnect */
    if (s_reconnect_delay_ms > 0U) {
        platform_delay_ms(s_reconnect_delay_ms);
    }
#endif
    
    /* Attempt reconnection */
    esp_bd_addr_t addr;
    if (util_parse_mac(s_last_connected_addr, addr)) {
        if (initiate_connection(addr) == ESP_OK) {
            s_reconnect_attempts++;
            update_connection_state(BT_CONNECTION_STATE_CONNECTING);
        } else {
            /* Count the failed attempt before reporting state so retry_count matches attempts. */
            s_reconnect_attempts++;
            ESP_LOGE(TAG, "Failed to initiate reconnection");  // NOLINT(bugprone-branch-clone)
            update_connection_state(BT_CONNECTION_STATE_FAILED);
            
            /* Try again if retries remain */
            if (s_reconnect_attempts < BT_RECONNECT_MAX_ATTEMPTS) {
                attempt_reconnection();
            }
        }
    } else {
        ESP_LOGE(TAG, "Invalid device address format: %s", s_last_connected_addr);  // NOLINT(bugprone-branch-clone)
        update_connection_state(BT_CONNECTION_STATE_FAILED);
    }
}

/*
 * Update connection state and connection info
 */
static void update_connection_state(bt_connection_state_t new_state)
{
    s_connection_state = new_state;
    
    /* Update connected flag based on state */
    s_connection_info.connected = (new_state == BT_CONNECTION_STATE_CONNECTED);
    s_connection_info.state = new_state;
    
    /* Reset streaming state if disconnected */
    if (new_state == BT_CONNECTION_STATE_DISCONNECTED) {
        update_streaming_state(BT_STREAMING_STATE_STOPPED);
    }
    
    /* Update retry count */
    s_connection_info.retry_count = s_reconnect_attempts;
}

/*
 * Update streaming state and streaming info
 */
static void update_streaming_state(bt_streaming_state_t new_state)
{
    s_streaming_state = new_state;
    s_streaming_info.state = new_state;
    
    /* Update paused flag */
    s_streaming_info.paused = (new_state == BT_STREAMING_STATE_PAUSED);

    /* Reset streaming stats if stopped (CODE_REVIEW5 Task 3.1) */
    if (new_state == BT_STREAMING_STATE_STOPPED) {
        s_streaming_info.bytes_sent = 0;
        s_streaming_info.bytes_requested = 0;
        s_streaming_info.bytes_produced = 0;
        s_streaming_info.bytes_silence = 0;
        s_streaming_info.packets_sent = 0;
        s_streaming_info.packet_errors = 0;
        s_streaming_info.stream_duration = 0;
        /* CODE_REVIEW5 Task 3.2 */
        s_streaming_info.underrun_count = 0;
        s_streaming_info.total_callbacks = 0;
    }
}

/**
 * Public functions
 */

esp_err_t bt_register_connection_callback(bt_connection_callback_t callback, void* user_data)
{
    s_connection_callback = callback;
    s_connection_callback_data = user_data;
    return ESP_OK;
}

esp_err_t bt_register_streaming_callback(bt_stream_callback_t callback, void* user_data)
{
    s_stream_callback = callback;
    s_stream_callback_data = user_data;
    return ESP_OK;
}

bt_connection_state_t bt_get_connection_state_detailed(void)
{
    return s_connection_state;
}

int bt_get_connection_state(void)
{
    return (s_connection_state == BT_CONNECTION_STATE_CONNECTED) ? 1 : 0;
}

bt_streaming_state_t bt_get_streaming_state(void)
{
    return s_streaming_state;
}

int bt_get_streaming_state_int(void)
{
    return (s_streaming_state == BT_STREAMING_STATE_STREAMING) ? 1 : 0;
}

esp_err_t bt_get_connection_info(bt_connection_info_t* info)
{
    if (info == NULL) {
        return ESP_FAIL;
    }
    
    safe_memcpy(info, sizeof(*info), &s_connection_info, sizeof(bt_connection_info_t));
    return ESP_OK;
}

void bt_connection_manager_init(esp_a2d_cb_t conn_cb, esp_a2d_source_data_cb_t audio_cb)
{
    /* Register A2DP callbacks */
    esp_a2d_register_callback(conn_cb);
    esp_a2d_source_register_data_callback(audio_cb);
    
    /* Initialize connection info */
    safe_memset(&s_connection_info, sizeof(bt_connection_info_t), 0, sizeof(bt_connection_info_t));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    
    /* Initialize streaming info */
    safe_memset(&s_streaming_info, sizeof(bt_streaming_info_t), 0, sizeof(bt_streaming_info_t));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    
    ESP_LOGI(TAG, "Connection manager initialized");  // NOLINT(bugprone-branch-clone)
}

/* Test hooks for reconnect sequencing (CONFIG_BT_MOCK_TESTING only) */
#if CONFIG_BT_MOCK_TESTING
static esp_err_t initiate_connection(esp_bd_addr_t addr)
{
    if (s_test_reconnect_results_len > 0U && s_test_reconnect_results_idx < s_test_reconnect_results_len) {
        return s_test_reconnect_results[s_test_reconnect_results_idx++];
    }
    return esp_a2d_source_connect(addr);
}

void bt_conn_test_set_reconnect_results(const esp_err_t *results, size_t len)
{
    if (results == NULL || len == 0U) {
        s_test_reconnect_results_len = 0;
        s_test_reconnect_results_idx = 0;
        return;
    }

    if (len > (sizeof(s_test_reconnect_results) / sizeof(s_test_reconnect_results[0]))) {
        len = sizeof(s_test_reconnect_results) / sizeof(s_test_reconnect_results[0]);
    }

    safe_memset(s_test_reconnect_results, sizeof(s_test_reconnect_results), 0, sizeof(s_test_reconnect_results));
    safe_memcpy(s_test_reconnect_results, sizeof(s_test_reconnect_results), results, len * sizeof(results[0]));
    s_test_reconnect_results_len = len;
    s_test_reconnect_results_idx = 0;
}

void bt_conn_test_set_reconnect_delay_ms(uint32_t delay_ms)
{
    s_reconnect_delay_ms = delay_ms;
}

void bt_conn_test_reset_state(void)
{
#ifdef UNIT_TEST
    bt_connection_manager_reset_state_for_test();
#else
    s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
    s_streaming_state = BT_STREAMING_STATE_STOPPED;
    safe_memset(&s_connection_info, sizeof(s_connection_info), 0, sizeof(s_connection_info));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    safe_memset(&s_streaming_info, sizeof(s_streaming_info), 0, sizeof(s_streaming_info));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;
    s_reconnect_attempts = 0;
    s_takeover_pending = false;
    s_takeover_in_flight = false;
    s_takeover_linked = false;
    s_attempts_before_takeover = 0;
    s_auto_reconnect = true;
    s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
    s_last_connected_addr[0] = '\0';
    s_connection_callback = NULL;
    s_connection_callback_data = NULL;
    s_stream_callback = NULL;
    s_stream_callback_data = NULL;
#endif
    s_test_reconnect_results_len = 0;
    s_test_reconnect_results_idx = 0;
}
#else
static esp_err_t initiate_connection(esp_bd_addr_t addr)
{
    return esp_a2d_source_connect(addr);
}
#endif

/* 
 * These functions are intended to be used as callbacks for the A2DP stack.
 * Adding exports to remove unused function warnings.
 */
void bt_connection_state_cb(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr)
{
    bt_connection_state_handler(state, bd_addr);
}

void bt_audio_state_cb(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr)
{
    bt_audio_state_handler(state, bd_addr);
}

#ifdef UNIT_TEST
void bt_connection_manager_reset_state_for_test(void)
{
    s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
    s_streaming_state = BT_STREAMING_STATE_STOPPED;
    safe_memset(&s_connection_info, sizeof(s_connection_info), 0, sizeof(s_connection_info));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    safe_memset(&s_streaming_info, sizeof(s_streaming_info), 0, sizeof(s_streaming_info));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;
    s_reconnect_attempts = 0;
    s_takeover_pending = false;
    s_takeover_in_flight = false;
    s_takeover_linked = false;
    s_attempts_before_takeover = 0;
    s_auto_reconnect = true;
    s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
    s_last_connected_addr[0] = '\0';
    s_connection_callback = NULL;
    s_connection_callback_data = NULL;
    s_stream_callback = NULL;
    s_stream_callback_data = NULL;
}

void bt_connection_manager_set_auto_reconnect_for_test(bool enable)
{
    s_auto_reconnect = enable;
}

const char *bt_connection_manager_get_last_connected_addr_for_test(void)
{
    return s_last_connected_addr;
}

uint8_t bt_connection_manager_get_reconnect_attempts_for_test(void)
{
    return s_reconnect_attempts;
}
#endif

void bt_connection_manager_note_acl_connected(const uint8_t bda[6])
{
    esp_bd_addr_t target;
    if (bda == NULL || !s_auto_reconnect ||
        s_last_connected_addr[0] == '\0' ||
        !util_parse_mac(s_last_connected_addr, target) ||
        memcmp(bda, target, sizeof(target)) == 0) {
        return;
    }
    if (s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        /* The headset is still connected as far as we know, so the stack
         * turns this device's A2DP connection away. If the headset has in
         * fact gone, its loss is reported seconds later; this device is then
         * connected first, before any attempt to get the headset back. */
        memcpy(s_takeover_addr, bda, sizeof(s_takeover_addr));
        s_takeover_pending = true;
        s_takeover_noted_ms = platform_get_time_ms();
        s_takeover_linked = true;
        s_attempts_before_takeover = 0;
        return;
    }
    if (s_reconnect_attempts == 0U) return;
    const bool round_over = s_reconnect_attempts >= BT_RECONNECT_MAX_ATTEMPTS;
    const bool attempt_in_flight = s_outgoing_attempt ||
        s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTING ||
        s_connection_state == BT_CONNECTION_STATE_CONNECTING;
    if (round_over && !attempt_in_flight) return;

    ESP_LOGI(TAG, "Another device connected: reconnection to %s abandoned",
             s_last_connected_addr);
    s_attempts_before_takeover = s_reconnect_attempts;
    s_reconnect_attempts = BT_RECONNECT_MAX_ATTEMPTS;
    cancel_pending_reconnection();
    if (attempt_in_flight) {
        /* Ask the stack to end the outgoing open (it may still run to its
         * page timeout). Until it has, the newcomer's own A2DP connection is
         * refused, so we make that connection ourselves when the attempt's
         * DISCONNECTED event arrives. */
        (void)esp_a2d_source_disconnect(target);
        memcpy(s_takeover_addr, bda, sizeof(s_takeover_addr));
        s_takeover_pending = true;
        s_takeover_noted_ms = platform_get_time_ms();
        s_takeover_linked = true;
    }
}

void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6])
{
    if (bda == NULL || !s_takeover_linked ||
        memcmp(bda, s_takeover_addr, sizeof(s_takeover_addr)) != 0) {
        return;
    }
    s_takeover_linked = false;
    s_takeover_noted_ms = platform_get_time_ms();
}

#ifdef UNIT_TEST
void bt_connection_manager_age_takeover_for_test(uint32_t ms)
{
    s_takeover_noted_ms -= ms;
}
#endif

void bt_connection_manager_clear_reconnect_target(void)
{
    s_takeover_pending = false;
    s_last_connected_addr[0] = '\0';
}
