#ifndef BT_MANAGER_H
#define BT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "bt_api.h"
#include "bt_duplex_state.h"

#if defined(ESP_PLATFORM)
#include "esp_bt.h"
#include "esp_a2dp_api.h"
#include "bt_idf_compat.h"
#elif defined(__has_include)
#if __has_include("esp_bt.h")
#include "esp_bt.h"
#else
typedef uint8_t esp_bd_addr_t[6];
#endif
#if __has_include("esp_a2dp_api.h")
#include "esp_a2dp_api.h"
#endif
#else
#include "esp_bt.h"
#endif

#if defined(UNIT_TEST) && !defined(ESP_PLATFORM) && (!defined(__has_include) || !__has_include("esp_a2dp_api.h")) && !defined(ESP_A2D_HOST_STRUCT_DEFINED)
typedef enum {
    ESP_A2D_CONNECTION_STATE_DISCONNECTED = 0,
    ESP_A2D_CONNECTION_STATE_CONNECTING,
    ESP_A2D_CONNECTION_STATE_CONNECTED,
    ESP_A2D_CONNECTION_STATE_DISCONNECTING,
} esp_a2d_connection_state_t;

typedef enum {
    ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND = 0,
    ESP_A2D_AUDIO_STATE_STOPPED,
    ESP_A2D_AUDIO_STATE_STARTED,
} esp_a2d_audio_state_t;

typedef enum {
    ESP_A2D_CONNECTION_STATE_EVT = 0,
    ESP_A2D_AUDIO_STATE_EVT,
} esp_a2d_cb_event_t;

typedef struct {
    esp_a2d_connection_state_t state;
    esp_bd_addr_t remote_bda;
} esp_a2d_conn_stat_t;

typedef struct {
    esp_a2d_audio_state_t state;
    esp_bd_addr_t remote_bda;
} esp_a2d_audio_stat_t;

typedef union {
    esp_a2d_conn_stat_t conn_stat;
    esp_a2d_audio_stat_t audio_stat;
} esp_a2d_cb_param_t;
#endif

/**
 * Bluetooth Manager - Handles A2DP source functionality
 */

// Status codes
// Legacy bt_status_t replaced by canonical bt_err_t (esp_err_t). Use
// bt_err_t for new callers. Old enum kept for backwards compatibility where
// necessary, but public APIs below will return bt_err_t.
typedef enum {
    BT_STATUS_SUCCESS = 0,
    BT_STATUS_ERROR_INVALID_PARAM,
    BT_STATUS_ERROR_INIT_FAILED,
    BT_STATUS_ERROR_SCAN_FAILED,
    BT_STATUS_ERROR_CONNECT_FAILED,
    BT_STATUS_ERROR_NOT_INITIALIZED,
    BT_STATUS_ERROR_ALREADY_CONNECTED
} bt_status_t; // kept for compatibility, do not use for new APIs

// Device info structure
typedef struct {
    char mac[18];
    char name[32];
    int rssi;
} bt_device_t;

// Device list structure
typedef struct {
    bt_device_t devices[20];  // Maximum 20 devices
    int count;
} bt_device_list_t;

// Pending pairing request details exposed to higher layers
typedef struct {
    bool pin_request_pending;      /**< Legacy PIN request is awaiting a reply */
    bool ssp_confirm_pending;      /**< SSP numeric comparison awaiting confirm */
    char mac[18];                  /**< MAC address associated with the request */
    uint32_t passkey;              /**< SSP passkey (valid only when ssp_confirm_pending) */
} bt_pairing_request_info_t;

// Callback function types
typedef void (*bt_connected_cb)(const char* mac, const char* name);
typedef void (*bt_disconnected_cb)(const char* mac);

// Initialization parameters
typedef struct {
    const char* device_name;
    bt_connected_cb connected_cb;
    bt_disconnected_cb disconnected_cb;
} bt_manager_init_t;

/**
 * Initialize Bluetooth Manager
 *
 * @param config Initialization parameters
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_manager_init(const bt_manager_init_t* config);

/**
 * Deinitialize Bluetooth Manager
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_manager_deinit(void);

/**
 * Start device scanning
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_start_scan(void);

/**
 * Stop device scanning
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_stop_scan(void);

/**
 * Connect to a device
 *
 * @param mac MAC address of the device
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_connect(const char* mac);

/**
 * Connect to a device by name
 *
 * @param name Name of the device
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_connect_by_name(const char* name);

/**
 * Disconnect from the current device
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_disconnect(void);

/**
 * Initiate an HFP service-level connection to the active A2DP/ACL peer.
 *
 * The return value reports whether the request was accepted and sent through
 * BtAppTask. Confirmed SLC completion is reported asynchronously in the
 * duplex snapshot. This function never starts SCO audio.
 *
 * @param mac Bluetooth address in XX:XX:XX:XX:XX:XX form. It must match the
 *            currently active A2DP/ACL peer.
 * @return ESP_OK when the lower-level request was accepted, otherwise an
 *         explicit esp_err_t failure.
 */
esp_err_t bt_hfp_connect(const char *mac);

/**
 * Initiate HFP service-level disconnection from the active peer.
 *
 * The return value reports request acceptance only. Confirmed disconnection
 * is reported asynchronously in the duplex snapshot.
 *
 * @return ESP_OK when the lower-level request was accepted or the profile is
 *         already disconnected, otherwise an explicit esp_err_t failure.
 */
esp_err_t bt_hfp_disconnect(void);

/**
 * Get the list of discovered devices
 *
 * @return Pointer to device list (NULL if none)
 */
bt_device_list_t* bt_get_device_list(void);

/**
 * Get the list of paired devices
 *
 * @return Pointer to device list (NULL if none)
 */
bt_device_list_t* bt_get_paired_devices(void);

/**
 * Thread-safe snapshot of the discovered device list.
 * Copies current list into caller-supplied buffer via BtAppTask.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG/INVALID_STATE on error.
 */
esp_err_t bt_get_device_list_snapshot(bt_device_list_t *out);

/**
 * Thread-safe snapshot of the paired device list.
 * Copies current list into caller-supplied buffer via BtAppTask.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG/INVALID_STATE on error.
 */
esp_err_t bt_get_paired_devices_snapshot(bt_device_list_t *out);

/**
 * Start audio streaming
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_start_audio(void);

/**
 * Stop audio streaming
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_stop_audio(void);

/**
 * @brief Enable or disable automatic A2DP start after connect/first audio.
 * When disabled, streaming must be started manually via the START command.
 */
void bt_manager_set_autostart_enabled(bool enable);

/**
 * @brief Query whether automatic A2DP start is enabled.
 */
bool bt_manager_is_autostart_enabled(void);

/**
 * Set volume level
 *
 * @param volume Volume level (0-100)
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_set_volume(int volume);

/**
 * Pair with a device
 *
 * @param mac MAC address of the device
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_pair(const char* mac);

/**
 * Unpair a device
 *
 * @param mac MAC address of the device
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_unpair(const char* mac);

/**
 * @brief Clear the in-memory reconnect target so the next explicit DISCONNECT
 * does not trigger the session auto-reconnect loop.  Does not affect NVS.
 */
void bt_connection_manager_clear_reconnect_target(void);

/* An open to this peer was cancelled outside the reconnect logic (an
 * explicit disconnect while an explicit connect was still in flight).
 * close_sent: the stack accepted a close for it. Until the stack reports the
 * end of that open, a connection it still produces is not a success and no
 * new attempt to the same peer is started. */
void bt_connection_manager_note_cancelled_open(const uint8_t bda[6],
                                               bool close_sent);

/* True while a cancelled open to this peer has not been reported ended. */
bool bt_connection_manager_open_unresolved(const uint8_t bda[6]);

/* A2DP reports this peer connected: is that the late result of an open that
 * was cancelled, or does it arrive after Bluetooth was stopped? Then it must
 * not be published: no connected state, no callback, no autostart, nothing
 * stored. If the cancelled open was never closed, this closes it (once). Its
 * DISCONNECTED follows and is handled as usual. Call from the Bluetooth
 * callback task before anything else is done with the event. */
bool bt_connection_manager_late_connected(const uint8_t bda[6]);

/* Connect to a known headset with the retries a lost headset gets: up to
 * five opens, the first at once and with the full page timeout. Used for
 * the auto-connect at boot. ESP_ERR_INVALID_STATE if a connection is up or a
 * round is already running; an explicit disconnect cancels it. */
esp_err_t bt_connection_manager_connect_with_retries(const char *mac);

/* Tell the connection manager that a device has connected at the link level
 * (ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, success). If it is not the headset a
 * reconnect round is trying to reach, the round is abandoned and its
 * outgoing attempt cancelled: while that attempt is in flight the stack
 * turns away anyone else's A2DP connection, so a different headset could not
 * take over until the round had run out. A device that links up while the
 * headset still counts as connected is remembered and connected first if the
 * headset then turns out to be gone. Call from the Bluetooth callback task. */
void bt_connection_manager_note_acl_connected(const uint8_t bda[6]);

/* The counterpart (ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT). A device that was
 * turned away stays a candidate for as long as its link is up and for 30 s
 * after it has gone. */
void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6]);

/**
 * @brief An incoming link was accepted and is being set up, or that ended
 *
 * No connection attempt is started while one is being set up. Does not block.
 */
void bt_connection_manager_note_incoming_link(const uint8_t bda[6],
                                              bool setting_up);

/**
 * @brief Check whether the manager reports an active connection
 *
 * @return 1 if connected, 0 otherwise
 */
int bt_manager_is_connected(void);

/**
 * Wrapper used by the command interface and unit tests to start a pairing
 * operation in a test-observable way. Returns ESP_OK on success.
 */
bt_err_t bt_manager_start_pair(const char* mac);

/**
 * Unpair all devices
 *
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_unpair_all(void);

/**
 * Set PIN code for pairing
 *
 * @param pin PIN code
 * @return ESP_OK (bt_err_t) if successful
 */
bt_err_t bt_set_pin(const char* pin);

/**
 * Retrieve the current pending pairing request information (if any).
 *
 * @param info Output structure populated with pending state when available.
 * @return true when a pairing request is pending and @p info was populated.
 */
bool bt_pairing_get_pending_request(bt_pairing_request_info_t* info);

/* Legacy int-returning helpers used by command_interface and some host tests. */
/* 0 when started, ESP_ERR_INVALID_STATE while music or a call is running,
 * another value on failure. */
int bt_manager_start_scan(void);
int bt_manager_pair(const char* mac);
int bt_manager_connect(const char* mac);
int bt_manager_disconnect(void);
int bt_manager_start_audio(void);
int bt_manager_stop_audio(void);
int bt_manager_set_name(const char* name);

/**
 * Reply to an SSP numeric comparison confirmation request.
 *
 * @param mac Optional MAC address to confirm; if NULL the most recent pending
 *            request (see bt_pairing_get_pending_request) is used.
 * @param accept true to accept the pairing, false to reject it.
 * @return ESP_OK on success or an esp_err_t value on failure.
 */
bt_err_t bt_pairing_confirm(const char* mac, bool accept);

/**
 * Provide a PIN code for a legacy pairing request.
 *
 * @param mac Optional MAC address; if NULL the most recent pending request is used.
 * @param pin ASCII PIN code to reply with.
 * @return ESP_OK on success or an esp_err_t value on failure.
 */
bt_err_t bt_pairing_submit_pin(const char* mac, const char* pin);

// Functions for testing only - not for production use
#ifdef UNIT_TEST
void bt_manager_mock_device_found(const bt_device_t* device);
void bt_manager_mock_connection_established(const char* mac, const char* name);
void bt_manager_mock_connection_closed(const char* mac);
void bt_manager_mock_audio_state_changed(int state);
void bt_manager_mock_pairing_complete(const char* mac, bool success);
void bt_manager_test_reset_pending(void);
bool bt_manager_test_gap_pin_request(const char* mac);
bool bt_manager_test_gap_ssp_confirm(const char* mac, uint32_t passkey);
void bt_manager_test_gap_auth_complete(const char* mac, bool success);
int bt_manager_test_get_autostart_attempts(void);
void bt_manager_test_reset_autostart_attempts(void);
void bt_manager_test_invoke_a2dp_event(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param);
#endif

#endif // BT_MANAGER_H
