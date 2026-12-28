/**
 * bt_manager_api_mock.c — mock for the bt_manager wrapper API
 *
 * command_interface's handlers call the bt_manager_* / bt_pairing_* /
 * bt_unpair* wrapper layer. In this fully-mocked test app those symbols
 * must resolve here: any reference satisfied from libbt_manager.a pulls
 * real objects whose other definitions collide with bt_source_mock.c.
 *
 * This file includes bt_manager.h for its types; the base mock functions
 * it delegates to are declared locally because bt_manager.h's bt_device_t
 * conflicts with bt_source.h's (bt_source_mock.c owns that side).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt_reconnect_ops.h"
#include "esp_err.h"
#include "bt_manager.h"

/* base mock implementations (bt_source_mock.c / bt_source_stubs.c) */
extern bool bt_is_connected(void);
extern bool bt_is_streaming(void);
extern esp_err_t bt_connect_device(const char* addr);
extern esp_err_t bt_disconnect(void);
extern esp_err_t bt_scan_start(void);
extern esp_err_t bt_start_pairing(const char* addr);
extern esp_err_t bt_send_pin_code(const char* pin);
extern esp_err_t bt_ssp_confirm(bool confirm);
extern bool bt_is_ssp_confirm_requested(void);
extern esp_err_t bt_get_ssp_passkey(char* passkey, size_t size);
extern esp_err_t bt_mock_unpair_device(const char* addr);
extern esp_err_t bt_mock_unpair_all_devices(void);
extern esp_err_t bt_a2dp_start_streaming(void);
extern esp_err_t bt_a2dp_stop_streaming(void);
extern void bt_source_mock_set_initialized(bool initialized);

bt_err_t bt_manager_init(const bt_manager_init_t* config)
{
    (void)config;
    bt_source_mock_set_initialized(true);
    return ESP_OK;
}

void bt_manager_force_initialized(bool value)
{
    bt_source_mock_set_initialized(value);
}

int bt_manager_is_connected(void)
{
    return bt_is_connected() ? 1 : 0;
}

int bt_manager_connect(const char* mac)
{
    return bt_connect_device(mac);
}

int bt_manager_disconnect(void)
{
    return bt_disconnect();
}

int bt_manager_start_scan(void)
{
    return bt_scan_start();
}

int bt_manager_set_name(const char* name)
{
    (void)name; /* mock has no GAP name */
    return ESP_OK;
}

int bt_manager_start_audio(void)
{
    return bt_a2dp_start_streaming();
}

int bt_manager_stop_audio(void)
{
    return bt_a2dp_stop_streaming();
}

bt_err_t bt_manager_start_pair(const char* mac)
{
    /* EVENT|PAIR|* lines are emitted by the production notifier
     * (bt_pairing_store.c, linked with UNIT_TEST hooks in this app) —
     * do not emit here or events duplicate. */
    return bt_start_pairing(mac);
}

bt_err_t bt_pairing_confirm(const char* mac, bool accept)
{
    (void)mac;
    return bt_ssp_confirm(accept);
}

bt_err_t bt_pairing_submit_pin(const char* mac, const char* pin)
{
    (void)mac;
    return bt_send_pin_code(pin);
}

bt_err_t bt_unpair(const char* mac)
{
    return bt_mock_unpair_device(mac);
}

bt_err_t bt_unpair_all(void)
{
    return bt_mock_unpair_all_devices();
}

bool bt_pairing_get_pending_request(bt_pairing_request_info_t* info)
{
    if (info == NULL) {
        return false;
    }
    memset(info, 0, sizeof(*info));
    if (bt_is_ssp_confirm_requested()) {
        info->ssp_confirm_pending = true;
        char passkey[16] = {0};
        if (bt_get_ssp_passkey(passkey, sizeof(passkey)) == ESP_OK) {
            info->passkey = (uint32_t)strtoul(passkey, NULL, 10);
        }
        return true;
    }
    return false;
}

int bt_get_streaming_state_int(void)
{
    return bt_is_streaming() ? 1 : 0;
}

void bt_connection_manager_clear_reconnect_target(void)
{
    /* mock has no reconnect machinery */
}

/* The GAP callback reports ACL links to the connection manager. Without these
 * the linker pulls the production bt_connection_manager.c out of the
 * bt_manager library to satisfy it, and that collides with the mocks here. */
void bt_connection_manager_note_acl_connected(const uint8_t bda[6])
{
    (void)bda;
}

void bt_connection_manager_note_incoming_link(const uint8_t bda[6], bool setting_up)
{
    (void)bda;
    (void)setting_up;
}

void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6])
{
    (void)bda;
}

/* The A2DP handler and bt_connect()/bt_disconnect() ask the connection
 * manager about opens that were cancelled (PR #5 audit, F2). The mock has
 * none; same linker reason as above. */
void bt_connection_manager_note_cancelled_open(const uint8_t bda[6],
                                               bool close_sent)
{
    (void)bda;
    (void)close_sent;
}

bt_explicit_connect_t bt_connection_manager_explicit_connect(const uint8_t bda[6])
{
    (void)bda;
    return BT_EXPLICIT_CONNECT_GO;
}

bool bt_connection_manager_open_unresolved(const uint8_t bda[6])
{
    (void)bda;
    return false;
}

bool bt_connection_manager_late_connected(const uint8_t bda[6])
{
    (void)bda;
    return false;
}

/* bt_manager.c brings the reconnect logic up and down around the stack; the
 * mock has none (see above for why these must be defined here). */
esp_err_t bt_connection_manager_start(void)
{
    return ESP_OK;
}

void bt_connection_manager_stop(void)
{
}

void bt_manager_test_gap_auth_complete(const char* mac, bool success)
{
    (void)mac;
    (void)success;
}

/* bt_ctx_lock()/bt_ctx_unlock() (bt_manager.c) guard the real bt_ctx mutex.
 * The HFP duplex code (bt_hfp_manager_fd11.c, bt_hfp_manager_fd16.c) calls
 * them directly; without a mock here that reference pulls bt_manager.c.obj
 * out of libbt_manager.a, which cascades into bt_connection.c.obj /
 * bt_manager_ops.c.obj / bt_manager_mocks.c.obj / bt_pairing_store.c.obj —
 * all of which redefine symbols this file and bt_source_mock*.c already
 * mock. This test app is single-threaded, so no real locking is needed. */
esp_err_t bt_ctx_lock(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return ESP_OK;
}

void bt_ctx_unlock(void)
{
}
