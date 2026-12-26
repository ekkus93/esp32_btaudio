#include "unity.h"
#include "esp_err.h"
#include "esp_bt.h"
#include "bt_source.h"
#include "mock_a2dp.h"

/* Forward declare public connection manager APIs not covered by headers. */
esp_err_t bt_register_connection_callback(bt_connection_callback_t callback, void *user_data);
esp_err_t bt_register_streaming_callback(bt_stream_callback_t callback, void *user_data);
void bt_connection_state_cb(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr);
void bt_audio_state_cb(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr);

// Forward declarations for UNIT_TEST helpers in bt_connection_manager.c
void bt_connection_manager_reset_state_for_test(void);
void bt_connection_manager_set_auto_reconnect_for_test(bool enable);
const char *bt_connection_manager_get_last_connected_addr_for_test(void);
uint8_t bt_connection_manager_get_reconnect_attempts_for_test(void);

static void dummy_a2d_event_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param)
{
    (void)event;
    (void)param;
}

static int32_t dummy_data_cb(uint8_t *buf, int32_t len)
{
    (void)buf;
    return len;
}

typedef struct {
    bool invoked;
    bt_connection_info_t info;
    int call_count;
    void *user_data;
} test_connection_ctx_t;

static void test_connection_callback(bt_connection_info_t *info, void *user_data)
{
    test_connection_ctx_t *ctx = (test_connection_ctx_t *)user_data;
    ctx->invoked = true;
    ctx->call_count++;
    ctx->info = *info;
}

typedef struct {
    bool invoked;
    bool streaming_flag;
    bt_streaming_info_t info;
    void *user_data;
} test_stream_ctx_t;

static void test_stream_callback(bool streaming, const bt_streaming_info_t *info, void *user_data)
{
    test_stream_ctx_t *ctx = (test_stream_ctx_t *)user_data;
    ctx->invoked = true;
    ctx->streaming_flag = streaming;
    ctx->info = *info;
}

void setUp(void)
{
    mock_a2dp_reset();
    bt_connection_manager_reset_state_for_test();
}

void tearDown(void)
{
    mock_a2dp_reset();
}

static void init_connection_manager(void)
{
    bt_connection_manager_init(dummy_a2d_event_cb, dummy_data_cb);
}

void test_bt_connection_manager_init_registers_callbacks(void)
{
    init_connection_manager();

    TEST_ASSERT_EQUAL_PTR(dummy_a2d_event_cb, mock_a2dp_get_registered_callback());
    TEST_ASSERT_EQUAL_PTR(dummy_data_cb, mock_a2dp_get_registered_data_callback());
}

void test_bt_connection_state_updates_and_notifies(void)
{
    init_connection_manager();

    test_connection_ctx_t conn_ctx = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_register_connection_callback(test_connection_callback, &conn_ctx));

    esp_bd_addr_t addr = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);

    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_CONNECTED, bt_get_connection_state_detailed());
    TEST_ASSERT_TRUE(conn_ctx.invoked);
    TEST_ASSERT_TRUE(conn_ctx.info.connected);
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:DD:EE:FF", conn_ctx.info.addr);
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_CONNECTED, conn_ctx.info.state);

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTING, addr);
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_DISCONNECTING, bt_get_connection_state_detailed());
}

void test_bt_connection_manager_attempts_reconnect_on_disconnect(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    TEST_ASSERT_EQUAL_STRING("01:02:03:04:05:06", bt_connection_manager_get_last_connected_addr_for_test());

    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("01:02:03:04:05:06", mock_a2dp_get_last_connect_addr());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_CONNECTING, bt_get_connection_state_detailed());

    bt_connection_info_t info = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_get_connection_info(&info));
    TEST_ASSERT_EQUAL_UINT8(1, info.retry_count);
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());
}

void test_bt_connection_manager_limits_reconnect_attempts(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    // Force connect attempts to fail so the manager exercises its retry loop
    mock_a2dp_set_connect_result(ESP_BT_STATUS_FAIL);

    esp_bd_addr_t addr = {0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(5, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(5, bt_connection_manager_get_reconnect_attempts_for_test());
}

void test_bt_connection_manager_reconnect_resets_between_disconnects(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());

    /* A DISCONNECTED that ends our own attempt continues the round. */
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(2, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(2, bt_connection_manager_get_reconnect_attempts_for_test());

    /* Losing a connection that was up starts a fresh round. */
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(3, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());
}

/* The headset is gone: every attempt ends in DISCONNECTED. The round must end
 * after the maximum, not restart on each failure (it used to page the old
 * headset for ever, which kept a different headset from connecting). */
void test_bt_connection_manager_failed_attempts_end_the_round(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    for (int i = 0; i < 12; i++) {
        bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTING, addr);
        bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    }
    TEST_ASSERT_EQUAL(5, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(5, bt_connection_manager_get_reconnect_attempts_for_test());
}

/* Declared in bt_manager.h, which cannot be included next to bt_source.h. */
void bt_connection_manager_note_acl_connected(const uint8_t bda[6]);
void bt_connection_manager_age_takeover_for_test(uint32_t ms);
void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6]);

/* A different headset connecting at the link level ends the round and
 * cancels the attempt in flight; the old headset's own link does not. */
void test_bt_connection_manager_other_device_abandons_the_round(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x30, 0x31, 0x32, 0x33, 0x34, 0x35};
    const uint8_t other[6] = {0x40, 0x41, 0x42, 0x43, 0x44, 0x45};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());

    /* The link to the headset we are reaching for is not "another device". */
    bt_connection_manager_note_acl_connected(addr);
    TEST_ASSERT_EQUAL(0, mock_a2dp_get_disconnect_calls());
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());

    bt_connection_manager_note_acl_connected(other);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_disconnect_calls());
    TEST_ASSERT_EQUAL_UINT8(5, bt_connection_manager_get_reconnect_attempts_for_test());

    /* The cancelled attempt reports DISCONNECTED: no new attempt at the old
     * headset, and one connection to the device that was kept waiting. */
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(2, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("40:41:42:43:44:45", mock_a2dp_get_last_connect_addr());

    /* If that fails it is tried once more... */
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(3, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("40:41:42:43:44:45", mock_a2dp_get_last_connect_addr());

    /* ...and then the round for the headset carries on. */
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(4, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("30:31:32:33:34:35", mock_a2dp_get_last_connect_addr());
    TEST_ASSERT_EQUAL_UINT8(2, bt_connection_manager_get_reconnect_attempts_for_test());
}

/* A device links up while the headset still counts as connected (its loss is
 * only reported after a timeout). When the loss arrives, that device is
 * connected first; if that fails, the usual round for the headset follows. */
void test_bt_connection_manager_waiting_device_is_connected_first(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x50, 0x51, 0x52, 0x53, 0x54, 0x55};
    esp_bd_addr_t other = {0x60, 0x61, 0x62, 0x63, 0x64, 0x65};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_manager_note_acl_connected(other);
    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL(0, mock_a2dp_get_disconnect_calls());

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("60:61:62:63:64:65", mock_a2dp_get_last_connect_addr());

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTING, other);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, other);
    TEST_ASSERT_EQUAL(2, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("60:61:62:63:64:65", mock_a2dp_get_last_connect_addr());
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, other);
    TEST_ASSERT_EQUAL(3, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("50:51:52:53:54:55", mock_a2dp_get_last_connect_addr());
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());
}

/* A device whose link is still up stays a candidate however long ago it
 * linked up. */
void test_bt_connection_manager_linked_waiting_device_does_not_go_stale(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5};
    const uint8_t other[6] = {0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_manager_note_acl_connected(other);
    bt_connection_manager_age_takeover_for_test(600000);

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("C0:C1:C2:C3:C4:C5", mock_a2dp_get_last_connect_addr());
}

/* A device that tried long ago is not chased: the headset gets its round. */
void test_bt_connection_manager_stale_waiting_device_is_forgotten(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0x70, 0x71, 0x72, 0x73, 0x74, 0x75};
    const uint8_t other[6] = {0x80, 0x81, 0x82, 0x83, 0x84, 0x85};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_manager_note_acl_connected(other);
    bt_connection_manager_note_acl_disconnected(other);
    bt_connection_manager_age_takeover_for_test(31000);

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_STRING("70:71:72:73:74:75", mock_a2dp_get_last_connect_addr());
    TEST_ASSERT_EQUAL_UINT8(1, bt_connection_manager_get_reconnect_attempts_for_test());
}

void test_bt_connection_manager_skips_reconnect_when_disabled(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(false);

    esp_bd_addr_t addr = {0x21, 0x22, 0x23, 0x24, 0x25, 0x26};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(0, bt_connection_manager_get_reconnect_attempts_for_test());
}

// Disconnect before any successful connection should not trigger reconnect attempts.
void test_bt_connection_manager_disconnect_first_should_not_reconnect(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL_UINT8(0, bt_connection_manager_get_reconnect_attempts_for_test());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_DISCONNECTED, bt_get_connection_state_detailed());
}

// Reconnect failures should drive state to FAILED, cap retries at max, and notify callbacks.
void test_bt_reconnect_failures_report_failed_state_and_retry_count(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);
    mock_a2dp_set_connect_result(ESP_BT_STATUS_FAIL);

    test_connection_ctx_t conn_ctx = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_register_connection_callback(test_connection_callback, &conn_ctx));

    esp_bd_addr_t addr = {0xCA, 0xFE, 0xBA, 0xBE, 0x00, 0x01};
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    TEST_ASSERT_EQUAL_STRING("CA:FE:BA:BE:00:01", bt_connection_manager_get_last_connected_addr_for_test());

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED, bt_get_connection_state_detailed());
    TEST_ASSERT_EQUAL(5, mock_a2dp_get_connect_calls());

    bt_connection_info_t info = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_get_connection_info(&info));
    TEST_ASSERT_EQUAL_UINT8(5, info.retry_count);
    TEST_ASSERT_TRUE(conn_ctx.invoked);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(2, conn_ctx.call_count); // disconnected + failed transitions
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED, conn_ctx.info.state);
    TEST_ASSERT_EQUAL_UINT8(5, conn_ctx.info.retry_count);
}

// Successful reconnect should reset retry_count to 0 after connect event.
void test_bt_reconnect_success_resets_retry_count(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);

    esp_bd_addr_t addr = {0xAA, 0x00, 0x00, 0x00, 0x00, 0x01};

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    TEST_ASSERT_EQUAL_STRING("AA:00:00:00:00:01", bt_connection_manager_get_last_connected_addr_for_test());

    TEST_ASSERT_EQUAL(0, mock_a2dp_get_connect_calls());
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);
    TEST_ASSERT_EQUAL(1, mock_a2dp_get_connect_calls());

    // Simulate the reconnect succeeding so the handler clears retry_count.
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);

    bt_connection_info_t info = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_get_connection_info(&info));
    TEST_ASSERT_EQUAL_UINT8(0, info.retry_count);
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_CONNECTED, info.state);
}

// Failed reconnect attempts should leave state FAILED and streaming stopped.
void test_bt_reconnect_failures_clear_streaming_state(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(true);
    mock_a2dp_set_connect_result(ESP_BT_STATUS_FAIL);

    test_stream_ctx_t stream_ctx = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_register_streaming_callback(test_stream_callback, &stream_ctx));

    esp_bd_addr_t addr = {0xBB, 0x00, 0x00, 0x00, 0x00, 0x02};

    bt_audio_state_cb(ESP_A2D_AUDIO_STATE_STARTED, addr);
    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_STREAMING, bt_get_streaming_state());

    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_CONNECTED, addr);
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(5, mock_a2dp_get_connect_calls());
    TEST_ASSERT_EQUAL(BT_CONNECTION_STATE_FAILED, bt_get_connection_state_detailed());

    // Streaming should be stopped after the disconnect path, even though failures followed.
    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_STOPPED, bt_get_streaming_state());

    bt_connection_info_t info = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_get_connection_info(&info));
    TEST_ASSERT_FALSE(info.connected);
    TEST_ASSERT_EQUAL_UINT8(5, info.retry_count);
}

// Streaming state should reset to STOPPED when a disconnect arrives after a STARTED event.
void test_bt_audio_state_resets_on_disconnect(void)
{
    init_connection_manager();
    bt_connection_manager_set_auto_reconnect_for_test(false);

    test_stream_ctx_t stream_ctx = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_register_streaming_callback(test_stream_callback, &stream_ctx));

    esp_bd_addr_t addr = {0};

    bt_audio_state_cb(ESP_A2D_AUDIO_STATE_STARTED, addr);
    TEST_ASSERT_TRUE(stream_ctx.invoked);
    TEST_ASSERT_TRUE(stream_ctx.streaming_flag);
    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_STREAMING, bt_get_streaming_state());

    stream_ctx.invoked = false;
    bt_connection_state_cb(ESP_A2D_CONNECTION_STATE_DISCONNECTED, addr);

    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_STOPPED, bt_get_streaming_state());
    TEST_ASSERT_FALSE(stream_ctx.invoked); // disconnect alone does not issue a streaming callback
}

void test_bt_audio_state_transitions_and_notifies(void)
{
    init_connection_manager();

    test_stream_ctx_t stream_ctx = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bt_register_streaming_callback(test_stream_callback, &stream_ctx));

    esp_bd_addr_t addr = {0};

    bt_audio_state_cb(ESP_A2D_AUDIO_STATE_STARTED, addr);
    TEST_ASSERT_TRUE(stream_ctx.invoked);
    TEST_ASSERT_TRUE(stream_ctx.streaming_flag);
    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_STREAMING, bt_get_streaming_state());

    stream_ctx.invoked = false;
    bt_audio_state_cb(ESP_A2D_AUDIO_STATE_STOPPED, addr);
    TEST_ASSERT_TRUE(stream_ctx.invoked);
    TEST_ASSERT_FALSE(stream_ctx.streaming_flag);
    TEST_ASSERT_EQUAL(BT_STREAMING_STATE_PAUSED, bt_get_streaming_state());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bt_connection_manager_init_registers_callbacks);
    RUN_TEST(test_bt_connection_state_updates_and_notifies);
    RUN_TEST(test_bt_connection_manager_attempts_reconnect_on_disconnect);
    RUN_TEST(test_bt_connection_manager_limits_reconnect_attempts);
    RUN_TEST(test_bt_connection_manager_reconnect_resets_between_disconnects);
    RUN_TEST(test_bt_connection_manager_failed_attempts_end_the_round);
    RUN_TEST(test_bt_connection_manager_other_device_abandons_the_round);
    RUN_TEST(test_bt_connection_manager_waiting_device_is_connected_first);
    RUN_TEST(test_bt_connection_manager_linked_waiting_device_does_not_go_stale);
    RUN_TEST(test_bt_connection_manager_stale_waiting_device_is_forgotten);
    RUN_TEST(test_bt_connection_manager_skips_reconnect_when_disabled);
    RUN_TEST(test_bt_connection_manager_disconnect_first_should_not_reconnect);
    RUN_TEST(test_bt_reconnect_failures_report_failed_state_and_retry_count);
    RUN_TEST(test_bt_reconnect_success_resets_retry_count);
    RUN_TEST(test_bt_reconnect_failures_clear_streaming_state);
    RUN_TEST(test_bt_audio_state_resets_on_disconnect);
    RUN_TEST(test_bt_audio_state_transitions_and_notifies);
    return UNITY_END();
}
