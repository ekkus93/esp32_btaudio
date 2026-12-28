/* test_bluetooth_cases.c — the 27 test bodies split out of test_bluetooth.c;
 * linked into the same test_bluetooth executable. */
#include "test_bluetooth_shared.h"

/* mocks/mock_audio_and_btstate.c */
void bt_manager_test_set_handoff_takes_requests(bool takes);
unsigned bt_manager_test_get_user_pauses(void);
unsigned bt_manager_test_get_user_plays(void);
bool bt_manager_test_is_audio_playing(void);
void test_bt_stop_and_start_reach_the_playback_handoff(void);

// Test basic initialization and deinitialization
void test_bt_init_deinit(void) {
    // Already initialized in setUp()
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_deinit());
    
    // Initialize again with different config
    bt_manager_init_t config = {
        .device_name = "ESP32_TEST2",
        .connected_cb = test_bt_connected_cb,
        .disconnected_cb = test_bt_disconnected_cb
    };
    
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_init(&config));
}

// Test device scanning
void test_bt_scanning(void) {
    // Start scan
    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    
    // Simulate device discovery events
    bt_device_t mock_device1 = {
        .mac = "AA:BB:CC:11:22:33",
        .name = "Test Speaker 1",
        .rssi = -70
    };
    
    bt_device_t mock_device2 = {
        .mac = "DD:EE:FF:44:55:66",
        .name = "Test Speaker 2",
        .rssi = -60
    };
    
    bt_manager_mock_device_found(&mock_device1);
    bt_manager_mock_device_found(&mock_device2);
    
    // Stop scan
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_scan());
    
    // Check discovered devices
    bt_device_list_t* devices = bt_get_device_list();
    TEST_ASSERT_NOT_NULL(devices);
    TEST_ASSERT_EQUAL(2, devices->count);
    
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:11:22:33", devices->devices[0].mac);
    TEST_ASSERT_EQUAL_STRING("Test Speaker 1", devices->devices[0].name);
    TEST_ASSERT_EQUAL(-70, devices->devices[0].rssi);
    
    TEST_ASSERT_EQUAL_STRING("DD:EE:FF:44:55:66", devices->devices[1].mac);
    TEST_ASSERT_EQUAL_STRING("Test Speaker 2", devices->devices[1].name);
    TEST_ASSERT_EQUAL(-60, devices->devices[1].rssi);
}

// Test connection to device
void test_bt_connect_disconnect(void) {
    const char* test_mac = "AA:BB:CC:11:22:33";
    const char* test_name = "Test Speaker";
    
    // Start connection
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(test_mac));
    
    // Simulate connection established
    bt_manager_mock_connection_established(test_mac, test_name);
    
    // Verify callback was called
    TEST_ASSERT_TRUE(bt_connected_callback_called);
    TEST_ASSERT_EQUAL_STRING(test_mac, bt_connected_mac);
    TEST_ASSERT_EQUAL_STRING(test_name, bt_connected_name);
    
    // Disconnect
    TEST_ASSERT_EQUAL(ESP_OK, bt_disconnect());
    
    // Simulate disconnection
    bt_manager_mock_connection_closed(test_mac);
    
    // Verify callback was called
    TEST_ASSERT_TRUE(bt_disconnected_callback_called);
    TEST_ASSERT_EQUAL_STRING(test_mac, bt_disconnected_mac);
}

// Test connection by name
void test_bt_connect_by_name(void) {
    // Start scan
    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    
    // Simulate device discovery
    bt_device_t mock_device1 = {
        .mac = "AA:BB:CC:11:22:33",
        .name = "Kitchen Speaker",
        .rssi = -70
    };
    
    bt_device_t mock_device2 = {
        .mac = "DD:EE:FF:44:55:66",
        .name = "Living Room Speaker",
        .rssi = -60
    };
    
    bt_manager_mock_device_found(&mock_device1);
    bt_manager_mock_device_found(&mock_device2);
    
    // Stop scan
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_scan());
    
    // Connect by name
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect_by_name("Living Room Speaker"));
    
    // Simulate connection established
    bt_manager_mock_connection_established("DD:EE:FF:44:55:66", "Living Room Speaker");
    
    // Verify callback was called with correct device
    TEST_ASSERT_TRUE(bt_connected_callback_called);
    TEST_ASSERT_EQUAL_STRING("DD:EE:FF:44:55:66", bt_connected_mac);
    TEST_ASSERT_EQUAL_STRING("Living Room Speaker", bt_connected_name);
}

/* STOP and START reach the playback handoff (bt_hfp_manager_fd16.c), which
 * decides whether they are its business. Audit F7. */
void test_bt_stop_and_start_reach_the_playback_handoff(void) {
    const char *mac = "AA:BB:CC:11:22:33";
    bt_manager_test_set_handoff_takes_requests(false);

    /* Not connected: nothing to start. */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bt_start_audio());
    TEST_ASSERT_EQUAL_UINT(0U, bt_manager_test_get_user_plays());

    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(mac));
    bt_manager_mock_connection_established(mac, "Test Speaker");
    bt_manager_mock_audio_state_changed(1);
    bt_manager_test_set_handoff_takes_requests(false);

    /* A STOP counts although nothing is playing: a call may have stopped the
     * stream and would start it again. */
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_audio());
    TEST_ASSERT_EQUAL_UINT(1U, bt_manager_test_get_user_pauses());

    TEST_ASSERT_EQUAL(ESP_OK, bt_start_audio());
    TEST_ASSERT_EQUAL_UINT(1U, bt_manager_test_get_user_plays());
    TEST_ASSERT_TRUE(bt_manager_test_is_audio_playing());
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_audio());
    TEST_ASSERT_EQUAL_UINT(2U, bt_manager_test_get_user_pauses());

    /* The handoff takes the start over: it is accepted, but the stream is
     * not marked as playing before it is. */
    bt_manager_test_set_handoff_takes_requests(true);
    TEST_ASSERT_EQUAL(ESP_OK, bt_start_audio());
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());
    bt_manager_test_set_handoff_takes_requests(false);
}

// Test audio operations
void test_bt_audio_operations(void) {
    printf("TEST: test_bt_audio_operations running\n");
    const char* test_mac = "AA:BB:CC:11:22:33";
    const char* test_name = "Test Speaker";

    // Test starting audio without connection - should fail
    int ret = bt_start_audio();
    printf("TEST: bt_start_audio() without connection returned %d (expected failure)\n", ret);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, ret);
    
        // Test stopping audio when not playing - should succeed
    ret = bt_stop_audio();
    printf("TEST: bt_stop_audio() when not playing returned %d (expected success)\n", ret);
    TEST_ASSERT_EQUAL(ESP_OK, ret);

    // Connect
    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(test_mac));
    bt_manager_mock_connection_established(test_mac, test_name);

#ifdef UNIT_TEST
    bt_manager_force_initialized(true);
    bt_manager_debug_print();
#endif

    // Test starting audio with connection - should succeed
    printf("TEST: about to call bt_start_audio()\n");
    ret = bt_start_audio();
    printf("TEST: bt_start_audio() returned %d\n", ret);
    TEST_ASSERT_EQUAL(ESP_OK, ret);
    
    // Simulate audio started
    bt_manager_mock_audio_state_changed(2); // Use integer 2 for STARTED state
    
    // Test starting audio again - should succeed (already playing)
    ret = bt_start_audio();
    TEST_ASSERT_EQUAL(ESP_OK, ret);
    
    // Set volume
    TEST_ASSERT_EQUAL(ESP_OK, bt_set_volume(75));
    
    // Stop audio
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_audio());
    
    // Simulate audio stopped
    bt_manager_mock_audio_state_changed(1); // Use integer 1 for STOPPED state
    
    // Test stopping audio again - should succeed (already stopped)
    ret = bt_stop_audio();
    TEST_ASSERT_EQUAL(ESP_OK, ret);
    
    // Disconnect
    TEST_ASSERT_EQUAL(ESP_OK, bt_disconnect());
}

// NVS init/count failures should not prevent manager init nor populate paired list
void test_bt_init_survives_nvs_failures(void) {
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_deinit());

    nvs_storage_mock_set_init_result(ESP_FAIL);
    bt_manager_init_t config = {
        .device_name = "ESP32_TEST",
        .connected_cb = test_bt_connected_cb,
        .disconnected_cb = test_bt_disconnected_cb
    };
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_init(&config));
    TEST_ASSERT_EQUAL(0, bt_get_paired_devices()->count);

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_deinit());

    // Count failure should also leave list empty
    nvs_storage_mock_reset();
    nvs_storage_mock_set_get_count_result(ESP_FAIL);
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_init(&config));
    TEST_ASSERT_EQUAL(0, bt_get_paired_devices()->count);
}

// Paired device load failures should be skipped without crashing
void test_bt_init_skips_corrupt_paired_device_entries(void) {
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_deinit());
    nvs_storage_mock_reset();

    // Seed paired storage with an entry but force retrieval failure
    TEST_ASSERT_EQUAL(ESP_OK, nvs_storage_add_paired_device("AA:BB:CC:DD:EE:FF", "Stored"));
    nvs_storage_mock_set_get_device_result(ESP_FAIL);

    bt_manager_init_t config = {
        .device_name = "ESP32_TEST",
        .connected_cb = test_bt_connected_cb,
        .disconnected_cb = test_bt_disconnected_cb
    };

    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_init(&config));
    TEST_ASSERT_EQUAL(0, bt_get_paired_devices()->count);
}

// Stop failure should leave playing state intact until an explicit STOP event clears it
void test_bt_stop_failure_then_recovery_on_state_event(void) {
    const char* mac = "30:31:32:33:34:35";
    const char* name = "StopFailSink";

    /* Ensure autostart is enabled even if a prior test disabled it. */
    bt_manager_set_autostart_enabled(true);

    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(mac));
    bt_manager_mock_connection_established(mac, name);
    bt_manager_mock_audio_state_changed(2);

    bt_manager_test_set_force_stop_failure(1);
    TEST_ASSERT_EQUAL(-1, bt_manager_stop_audio());

    // Still playing, so autostart guard should block
    TEST_ASSERT_FALSE(bt_manager_test_autostart_on_connect());

    bt_manager_test_set_force_stop_failure(0);
    bt_manager_mock_audio_state_changed(1);

    // With playback marked stopped, autostart helper can trigger start again
    TEST_ASSERT_TRUE(bt_manager_test_autostart_on_connect());
}

// Ensure scan hook fires once per start, respects idempotence, and restarts after stop
void test_bt_scan_hook_counts(void) {
    bt_manager_test_reset_forces();

    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_scan_start_count());

    // Starting again while already scanning should be idempotent
    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_scan_start_count());

    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_scan());
    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    TEST_ASSERT_EQUAL(2, bt_manager_test_get_scan_start_count());
}

// Verify start_scan fails when manager not initialized
void test_bt_scan_requires_init(void) {
    bt_manager_test_reset_forces();
    bt_manager_force_initialized(false);
    TEST_ASSERT_EQUAL(ESP_FAIL, bt_start_scan());
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_scan_start_count());

    // Restore for other tests
    bt_manager_force_initialized(true);
}

// Verify disconnect wrapper surfaces forced failure and leaves connection intact,
// then succeeds once the hook is cleared.
void test_bt_disconnect_failure_then_success(void) {
    const char* mac = "11:22:33:44:55:66";
    const char* name = "Retry Speaker";

    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(mac));
    bt_manager_mock_connection_established(mac, name);
    TEST_ASSERT_EQUAL(1, bt_manager_is_connected());

    bt_manager_test_set_force_disconnect_failure(1);
    TEST_ASSERT_EQUAL(-1, bt_manager_disconnect());
    TEST_ASSERT_EQUAL(1, bt_manager_is_connected());

    bt_manager_test_set_force_disconnect_failure(0);
    TEST_ASSERT_EQUAL(0, bt_manager_disconnect());
    TEST_ASSERT_EQUAL(0, bt_manager_is_connected());
}

// Exercise start/stop wrappers under forced failure hooks and ensure recovery works.
void test_bt_start_stop_failure_recovery(void) {
    const char* mac = "22:33:44:55:66:77";
    const char* name = "A2DP Sink";

    TEST_ASSERT_EQUAL(ESP_OK, bt_connect(mac));
    bt_manager_mock_connection_established(mac, name);

    bt_manager_test_set_force_start_failure(1);
    TEST_ASSERT_EQUAL(-1, bt_manager_start_audio());
    // Not playing, so stop should still be a no-op success
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_audio());

    bt_manager_test_set_force_start_failure(0);
    TEST_ASSERT_EQUAL(0, bt_manager_start_audio());

    // Now simulate stop failure while playing
    bt_manager_test_set_force_stop_failure(1);
    TEST_ASSERT_EQUAL(-1, bt_manager_stop_audio());

    bt_manager_test_set_force_stop_failure(0);
    TEST_ASSERT_EQUAL(0, bt_manager_stop_audio());

    // Cleanly disconnect for good measure
    TEST_ASSERT_EQUAL(0, bt_manager_disconnect());
}

// Test pairing operations
void test_bt_pairing(void) {
    const char* test_mac = "BB:CC:DD:11:22:33";
    
    // Start pairing
    TEST_ASSERT_EQUAL(ESP_OK, bt_pair(test_mac));
    
    // Simulate pairing success
    bt_manager_mock_pairing_complete(test_mac, true);
    
    // Test unpair
    TEST_ASSERT_EQUAL(ESP_OK, bt_unpair(test_mac));
    
    // Test set PIN
    TEST_ASSERT_EQUAL(ESP_OK, bt_set_pin("1234"));
}

// Ensure discovered devices are ignored when not scanning and after stop
void test_bt_scan_ignores_when_not_scanning(void) {
    bt_device_t mock_device = {
        .mac = "01:02:03:04:05:06",
        .name = "Ignored",
        .rssi = -30
    };

    /* Ensure we are not marked as scanning from prior tests. */
    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_scan());

    int baseline = bt_get_device_list()->count;

    bt_manager_mock_device_found(&mock_device);
    TEST_ASSERT_EQUAL(baseline, bt_get_device_list()->count);

    TEST_ASSERT_EQUAL(ESP_OK, bt_start_scan());
    bt_manager_mock_device_found(&mock_device);
    TEST_ASSERT_EQUAL(baseline + 1, bt_get_device_list()->count);

    TEST_ASSERT_EQUAL(ESP_OK, bt_stop_scan());
    bt_manager_mock_device_found(&mock_device);
    TEST_ASSERT_EQUAL(baseline + 1, bt_get_device_list()->count);
}

// Verify pairing pending helpers handle out-of-order SSP/PIN and clear on auth complete
void test_bt_pairing_pending_out_of_order(void) {
    bt_pairing_request_info_t info;
    bt_manager_test_reset_pending();

    TEST_ASSERT_TRUE(bt_manager_test_gap_ssp_confirm("AA:BB:CC:11:22:33", 123456));
    TEST_ASSERT_TRUE(bt_pairing_get_pending_request(&info));
    TEST_ASSERT_FALSE(info.pin_request_pending);
    TEST_ASSERT_TRUE(info.ssp_confirm_pending);
    TEST_ASSERT_EQUAL_UINT32(123456, info.passkey);
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:11:22:33", info.mac);

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("00:11:22:33:44:55"));
    TEST_ASSERT_TRUE(bt_pairing_get_pending_request(&info));
    TEST_ASSERT_TRUE(info.pin_request_pending);
    TEST_ASSERT_FALSE(info.ssp_confirm_pending);
    TEST_ASSERT_EQUAL_UINT32(0, info.passkey);
    TEST_ASSERT_EQUAL_STRING("00:11:22:33:44:55", info.mac);

    bt_manager_test_gap_auth_complete("00:11:22:33:44:55", true);
    TEST_ASSERT_FALSE(bt_pairing_get_pending_request(&info));
}

// Autostart should not trigger when audio already playing and should honor disable flag
void test_bt_autostart_guard_when_playing(void) {
    bt_manager_set_autostart_enabled(true);
    bt_manager_mock_connection_established("10:20:30:40:50:60", "AutoStartSink");

    TEST_ASSERT_TRUE(bt_manager_test_autostart_on_connect());
    TEST_ASSERT_TRUE(bt_manager_is_autostart_enabled());
    TEST_ASSERT_EQUAL(1, bt_manager_is_connected());

    bt_manager_mock_audio_state_changed(2);
    TEST_ASSERT_FALSE(bt_manager_test_autostart_on_connect());

    bt_manager_set_autostart_enabled(false);
    bt_manager_mock_audio_state_changed(1);
    TEST_ASSERT_FALSE(bt_manager_test_autostart_on_connect());
}

// Connection event should not autostart when autostart is disabled
void test_bt_a2dp_connection_respects_autostart_disable(void) {
    bt_manager_set_autostart_enabled(false);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;

    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    TEST_ASSERT_EQUAL(ESP_A2D_CONNECTION_STATE_CONNECTED, bt_manager_test_get_last_conn_state());
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_start_audio_calls());
}

// A2DP connection event should forward state, fire callbacks, and autostart when enabled.
void test_bt_a2dp_connection_autostart_and_forwarding(void) {
    bt_manager_set_autostart_enabled(true);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;

    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    TEST_ASSERT_TRUE(bt_connected_callback_called);
    TEST_ASSERT_EQUAL(1, bt_manager_is_connected());
    TEST_ASSERT_EQUAL(ESP_A2D_CONNECTION_STATE_CONNECTED, bt_manager_test_get_last_conn_state());
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_autostart_attempts());

    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    TEST_ASSERT_TRUE(bt_disconnected_callback_called);
    TEST_ASSERT_EQUAL(0, bt_manager_is_connected());
    TEST_ASSERT_EQUAL(ESP_A2D_CONNECTION_STATE_DISCONNECTED, bt_manager_test_get_last_conn_state());
}

// Audio state events should forward to the connection manager callbacks without autostart side effects.
void test_bt_a2dp_audio_state_forwarding(void) {
    bt_manager_set_autostart_enabled(false);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;

    // Seed connected state without triggering autostart
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_start_audio_calls());

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;
    memcpy(param.audio_stat.remote_bda, bda, sizeof(bda));
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_EQUAL(ESP_A2D_AUDIO_STATE_STARTED, bt_manager_test_get_last_audio_state());

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STOPPED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_EQUAL(ESP_A2D_AUDIO_STATE_STOPPED, bt_manager_test_get_last_audio_state());
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_start_audio_calls());
}

// Remote suspend should clear playing flag and not trigger autostart
void test_bt_a2dp_remote_suspend_clears_playing(void) {
    bt_manager_set_autostart_enabled(true);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;
    memcpy(param.audio_stat.remote_bda, bda, sizeof(bda));
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_TRUE(bt_manager_test_is_audio_playing());

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());
    TEST_ASSERT_EQUAL(ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND, bt_manager_test_get_last_audio_state());
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_autostart_attempts());
}

// Remote suspend should pause, and a subsequent START resumes playing
void test_bt_a2dp_remote_suspend_then_resume(void) {
    bt_manager_set_autostart_enabled(true);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x41, 0x42, 0x43, 0x44, 0x45, 0x46};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;
    memcpy(param.audio_stat.remote_bda, bda, sizeof(bda));
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_TRUE(bt_manager_test_is_audio_playing());

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());

    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STARTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_TRUE(bt_manager_test_is_audio_playing());
}

// GAP PIN/SSP/auth events should emit command-interface events and clear pending flags
void test_bt_gap_failure_paths_emit_events_and_clear_pending(void) {
    bt_manager_test_reset_pending();
    bt_manager_test_reset_forces();

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("12:34:56:78:9A:BC"));
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_pair_event_count());
    TEST_ASSERT_EQUAL_STRING("PIN_REQUEST", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_EQUAL_STRING("12:34:56:78:9a:bc", bt_manager_test_get_last_pair_event_data());

    TEST_ASSERT_TRUE(bt_manager_test_gap_ssp_confirm("12:34:56:78:9A:BC", 654321));
    TEST_ASSERT_EQUAL_STRING("CONFIRM", bt_manager_test_get_last_pair_event_subtype());

    bt_manager_test_gap_auth_complete("12:34:56:78:9A:BC", false);
    TEST_ASSERT_EQUAL_STRING("FAILED", bt_manager_test_get_last_pair_event_subtype());

    bt_pairing_request_info_t info = {0};
    TEST_ASSERT_FALSE(bt_pairing_get_pending_request(&info));
}

// GAP auth failure should clear pending and allow a new pairing attempt
void test_bt_gap_auth_failure_allows_retry(void) {
    bt_manager_test_reset_pending();
    bt_manager_test_reset_forces();

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("12:34:56:78:9A:BC"));
    bt_manager_test_gap_auth_complete("12:34:56:78:9A:BC", false);

    bt_pairing_request_info_t info = {0};
    TEST_ASSERT_FALSE(bt_pairing_get_pending_request(&info));

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("12:34:56:78:9A:BC"));
    TEST_ASSERT_TRUE(bt_pairing_get_pending_request(&info));
}

// GAP auth success should emit SUCCESS and clear pending flags
void test_bt_gap_success_emits_success_and_clears_pending(void) {
    bt_pairing_request_info_t info = {0};
    bt_manager_test_reset_pending();
    bt_manager_test_reset_forces();

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("AA:BB:CC:DD:EE:FF"));
    TEST_ASSERT_TRUE(bt_pairing_get_pending_request(&info));

    bt_manager_test_gap_auth_complete("AA:BB:CC:DD:EE:FF", true);
    TEST_ASSERT_EQUAL_STRING("SUCCESS", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_FALSE(bt_pairing_get_pending_request(&info));
}

// GAP PIN/SSP/auth events should emit command-interface events with formatted payloads
void test_bt_gap_events_emit_command_events(void) {
    bt_pairing_request_info_t info = {0};
    bt_manager_test_reset_pending();
    bt_manager_test_reset_forces();

    TEST_ASSERT_TRUE(bt_manager_test_gap_pin_request("AA:BB:CC:DD:EE:FF"));
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_pair_event_count());
    TEST_ASSERT_EQUAL_STRING("PIN_REQUEST", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_EQUAL_STRING("aa:bb:cc:dd:ee:ff", bt_manager_test_get_last_pair_event_data());

    TEST_ASSERT_TRUE(bt_manager_test_gap_ssp_confirm("AA:BB:CC:DD:EE:FF", 987654));
    TEST_ASSERT_EQUAL(2, bt_manager_test_get_pair_event_count());
    TEST_ASSERT_EQUAL_STRING("CONFIRM", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_EQUAL_STRING("aa:bb:cc:dd:ee:ff,987654", bt_manager_test_get_last_pair_event_data());

    bt_manager_test_gap_auth_complete("AA:BB:CC:DD:EE:FF", true);
    TEST_ASSERT_EQUAL(3, bt_manager_test_get_pair_event_count());
    TEST_ASSERT_EQUAL_STRING("SUCCESS", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_EQUAL_STRING("aa:bb:cc:dd:ee:ff", bt_manager_test_get_last_pair_event_data());
    TEST_ASSERT_FALSE(bt_pairing_get_pending_request(&info));

    // A subsequent auth failure for a different MAC should emit FAILED with the new address
    bt_manager_test_gap_auth_complete("01:02:03:04:05:06", false);
    TEST_ASSERT_EQUAL(4, bt_manager_test_get_pair_event_count());
    TEST_ASSERT_EQUAL_STRING("FAILED", bt_manager_test_get_last_pair_event_subtype());
    TEST_ASSERT_EQUAL_STRING("01:02:03:04:05:06", bt_manager_test_get_last_pair_event_data());
}

// Autostart flag and attempt counters should reset across deinit/reinit cycles
void test_bt_autostart_resets_between_sessions(void) {
    // Drive an autostart attempt in the current session to seed state
    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;

    bt_manager_set_autostart_enabled(true);
    bt_manager_test_reset_autostart_attempts();
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_autostart_attempts());

    // Disable autostart then deinit to simulate a session boundary
    bt_manager_set_autostart_enabled(false);
    TEST_ASSERT_FALSE(bt_manager_is_autostart_enabled());
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_deinit());

    // Reinitialize and ensure defaults restore autostart and counters
    bt_manager_init_t config = {
        .device_name = "ESP32_TEST",
        .connected_cb = test_bt_connected_cb,
        .disconnected_cb = test_bt_disconnected_cb
    };
    TEST_ASSERT_EQUAL(ESP_OK, bt_manager_init(&config));
    TEST_ASSERT_TRUE(bt_manager_is_autostart_enabled());

    memset(&param, 0, sizeof(param));
    uint8_t bda2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    memcpy(param.conn_stat.remote_bda, bda2, sizeof(bda2));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);

    // After reinit the attempts counter should start fresh, not accumulate
    TEST_ASSERT_EQUAL(1, bt_manager_test_get_autostart_attempts());
}

// A2DP DISCONNECTED and STOPPED events should clear playing state and avoid autostart
void test_bt_a2dp_disconnect_and_stop_clear_playing(void) {
    bt_manager_set_autostart_enabled(true);

    esp_a2d_cb_param_t param = {0};
    uint8_t bda[6] = {0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    memcpy(param.conn_stat.remote_bda, bda, sizeof(bda));
    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_CONNECTED;

    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);
    TEST_ASSERT_EQUAL(1, bt_manager_is_connected());

    param.conn_stat.state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    bt_manager_test_invoke_a2dp_event(ESP_A2D_CONNECTION_STATE_EVT, &param);
    TEST_ASSERT_FALSE(bt_manager_is_connected());
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());
    TEST_ASSERT_EQUAL(ESP_A2D_CONNECTION_STATE_DISCONNECTED, bt_manager_test_get_last_conn_state());

    // Simulate audio stop arriving after disconnect to ensure playing flag resets
    param.audio_stat.state = ESP_A2D_AUDIO_STATE_STOPPED;
    memcpy(param.audio_stat.remote_bda, bda, sizeof(bda));
    bt_manager_test_invoke_a2dp_event(ESP_A2D_AUDIO_STATE_EVT, &param);
    TEST_ASSERT_FALSE(bt_manager_test_is_audio_playing());
    TEST_ASSERT_EQUAL(ESP_A2D_AUDIO_STATE_STOPPED, bt_manager_test_get_last_audio_state());
    TEST_ASSERT_EQUAL(0, bt_manager_test_get_start_audio_calls());
}

// Snapshot consistency (RH-WR-01) — bt_manager_get_status() returns coherent fields
void test_bt_status_snapshot_consistency(void) {
    bt_manager_status_t status = {0};

    // Get the snapshot
    esp_err_t err = bt_manager_get_status(&status);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    // The snapshot should be coherent - if connected, MAC and name should be set
    if (status.connected) {
        TEST_ASSERT_TRUE(strlen(status.connected_mac) > 0);
        TEST_ASSERT_TRUE(strlen(status.connected_name) > 0);
    }

    // Verify snapshot is independent from bt_ctx (a second call returns same values)
    bt_manager_status_t status2 = {0};
    err = bt_manager_get_status(&status2);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_INT(status.initialized, status2.initialized);
    TEST_ASSERT_EQUAL_INT(status.connected, status2.connected);
    TEST_ASSERT_EQUAL_INT(status.audio_playing, status2.audio_playing);
    TEST_ASSERT_EQUAL_INT(status.scanning, status2.scanning);

    // NULL arg should fail
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bt_manager_get_status(NULL));
}
