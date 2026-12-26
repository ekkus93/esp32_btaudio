#include "unity.h"

#include <stdint.h>
#include <string.h>

#include "bt_hfp_codec_pref.h"
#include "bt_hfp_manager_command_stub.h"
#include "command_interface.h"
#include "mock_uart.h"

#define PEER "AA:BB:CC:DD:EE:FF"

static const char *execute_command(const char *command)
{
    mock_uart_reset_tx();
    cmd_context_t ctx;
    TEST_ASSERT_EQUAL(CMD_SUCCESS, cmd_parse(command, &ctx));
    TEST_ASSERT_EQUAL(CMD_SUCCESS, cmd_execute(&ctx));
    return mock_uart_get_tx_data();
}

static bt_hfp_manager_status_t connected_status(void)
{
    bt_hfp_manager_status_t status;
    memset(&status, 0, sizeof(status));
    status.manager_initialized = true;
    status.configured_mode = BT_DUPLEX_MODE_AUTO;
    status.duplex.peer_valid = true;
    strcpy(status.duplex.peer_mac, PEER);
    status.duplex.session_generation = 77U;
    status.duplex.requested_mode = BT_DUPLEX_MODE_AUTO;
    status.duplex.effective_mode = BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC;
    status.duplex.a2dp_profile_state = BT_A2DP_PROFILE_CONNECTED;
    status.duplex.a2dp_audio_state = BT_A2DP_AUDIO_STARTED;
    status.duplex.hfp_profile_state = BT_HFP_PROFILE_SLC_CONNECTED;
    status.duplex.hfp_audio_state = BT_HFP_AUDIO_CONNECTED_CVSD;
    status.duplex.codec = BT_HFP_CODEC_CVSD;
    status.duplex.i2s_state = BT_HFP_I2S_RUNNING;
    status.duplex.health = BT_AUDIO_HEALTH_DEGRADED;
    status.duplex.last_error = ESP_ERR_TIMEOUT;
    strcpy(status.duplex.last_error_text, "timed|out,visible\nnow");
    return status;
}

void setUp(void)
{
    mock_uart_init(115200);
    mock_uart_reset_tx();
    mock_bt_hfp_manager_reset();
    cmd_test_reset_cmd_process_state();
}

void tearDown(void) {}

void test_hfp_parser_accepts_all_valid_forms(void)
{
    const char *commands[] = {
        "HFP STATUS", "HFP CONNECT AA:BB:CC:DD:EE:FF",
        "HFP DISCONNECT", "HFP AUDIO START", "HFP AUDIO STOP",
        "HFP MODE DISABLED", "HFP MODE A2DP_MIC",
        "HFP MODE HFP_FULL", "HFP MODE AUTO", "HFP CODEC",
        "HFP STATS", "HFP RESETSTATS",
    };
    for (size_t index = 0U; index < sizeof(commands) / sizeof(commands[0]);
         ++index) {
        cmd_context_t ctx;
        TEST_ASSERT_EQUAL(CMD_SUCCESS, cmd_parse(commands[index], &ctx));
        TEST_ASSERT_EQUAL(CMD_TYPE_HFP, ctx.type);
        TEST_ASSERT_GREATER_THAN_UINT(0U, (unsigned)ctx.param_count);
    }
}

void test_hfp_status_uses_one_consistent_snapshot_and_sanitizes_text(void)
{
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP STATUS");

    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_status_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|STATUS|GEN=77"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "PEER=" PEER));
    TEST_ASSERT_NOT_NULL(strstr(tx, "CONFIG_MODE=AUTO"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "HFP_PROFILE=SLC_CONNECTED"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "HFP_AUDIO=CONNECTED_CVSD"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERROR_TEXT=timed_out_visible_now"));
    TEST_ASSERT_NULL(strstr(tx, "RESPONSE_TOO_LONG"));
}

void test_hfp_connect_reports_acceptance_not_completion(void)
{
    const char *tx = execute_command("HFP CONNECT " PEER);
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_connect_calls());
    TEST_ASSERT_EQUAL_STRING(PEER, mock_bt_hfp_manager_last_connect_mac());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CONNECT_ACCEPTED|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "COMPLETION=HFP_PROFILE_EVENT"));
    TEST_ASSERT_NULL(strstr(tx, "|CONNECTED|"));
}

void test_hfp_connect_already_connected_is_explicit(void)
{
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP CONNECT " PEER);
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|ALREADY_CONNECTED|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "GEN=77"));
}

void test_hfp_connect_exact_backend_error_is_reported(void)
{
    mock_bt_hfp_manager_set_connect_result(ESP_ERR_INVALID_STATE);
    const char *tx = execute_command("HFP CONNECT " PEER);
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "ERR|HFP|ESP_ERR_INVALID_STATE|" PEER));
    TEST_ASSERT_NULL(strstr(tx, "CONNECT_ACCEPTED"));
}

void test_hfp_disconnect_acceptance_and_idempotence_are_distinct(void)
{
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP DISCONNECT");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|DISCONNECT_ACCEPTED|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "COMPLETION=HFP_PROFILE_EVENT"));

    mock_bt_hfp_manager_reset();
    tx = execute_command("HFP DISCONNECT");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|ALREADY_DISCONNECTED|"));
}

void test_hfp_audio_start_stop_only_claim_confirmed_success(void)
{
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP AUDIO START");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_audio_start_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|AUDIO_STARTED|GEN=77,CODEC=CVSD"));

    tx = execute_command("HFP AUDIO STOP");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_audio_stop_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|AUDIO_STOPPED|GEN=77"));

    mock_bt_hfp_manager_set_audio_start_result(ESP_ERR_TIMEOUT);
    tx = execute_command("HFP AUDIO START");
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|ESP_ERR_TIMEOUT|"));
    TEST_ASSERT_NULL(strstr(tx, "AUDIO_STARTED"));
}

void test_hfp_mode_parsing_is_exact(void)
{
    struct {
        const char *command;
        bt_duplex_mode_t expected;
        const char *wire;
    } cases[] = {
        {"HFP MODE DISABLED", BT_DUPLEX_MODE_DISABLED, "DISABLED"},
        {"HFP MODE A2DP_MIC", BT_DUPLEX_MODE_A2DP_PLUS_HFP_MIC, "A2DP_MIC"},
        {"HFP MODE HFP_FULL", BT_DUPLEX_MODE_HFP_FULL_DUPLEX, "HFP_FULL"},
        {"HFP MODE AUTO", BT_DUPLEX_MODE_AUTO, "AUTO"},
    };

    for (size_t index = 0U; index < sizeof(cases) / sizeof(cases[0]);
         ++index) {
        mock_bt_hfp_manager_reset();
        const char *tx = execute_command(cases[index].command);
        TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_mode_calls());
        TEST_ASSERT_EQUAL(cases[index].expected,
                          mock_bt_hfp_manager_last_mode());
        char expected[64];
        snprintf(expected, sizeof(expected), "CONFIG_MODE=%s", cases[index].wire);
        TEST_ASSERT_NOT_NULL(strstr(tx, expected));
    }

    mock_bt_hfp_manager_reset();
    const char *tx = execute_command("HFP MODE A2DP");
    TEST_ASSERT_EQUAL_UINT(0U, mock_bt_hfp_manager_mode_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|UNKNOWN_MODE|A2DP"));
}

void test_hfp_codec_reports_authoritative_generation(void)
{
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP CODEC");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_status_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC|GEN=77,CODEC=CVSD"));
}

void test_hfp_codec_reports_preference_peer_and_reason(void)
{
    bt_hfp_codec_pref_test_reset();
    bt_hfp_manager_status_t status = connected_status();
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    const char *tx = execute_command("HFP CODEC");
    TEST_ASSERT_NOT_NULL(strstr(tx,
        "OK|HFP|CODEC|GEN=77,CODEC=CVSD,PREF=AUTO,PEER_MSBC=UNKNOWN,"
        "CVSD_REASON=NONE,REJECT_REASON=NONE"));

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_CVSD));
    bt_hfp_codec_pref_on_stack_codec(true);
    (void)bt_hfp_codec_pref_on_audio(true, true);
    tx = execute_command("HFP CODEC");
    TEST_ASSERT_NOT_NULL(strstr(tx,
        "OK|HFP|CODEC|GEN=77,CODEC=CVSD,PREF=CVSD,PEER_MSBC=YES,"
        "CVSD_REASON=FORCED,REJECT_REASON=NONE"));

    TEST_ASSERT_EQUAL(ESP_OK, bt_hfp_codec_pref_set(BT_HFP_CODEC_PREF_MSBC));
    (void)bt_hfp_codec_pref_on_audio(true, true);
    (void)bt_hfp_codec_pref_on_audio(false, false);
    tx = execute_command("HFP CODEC");
    TEST_ASSERT_NOT_NULL(strstr(tx,
        "PREF=MSBC,PEER_MSBC=YES,CVSD_REASON=NONE,"
        "REJECT_REASON=MSBC_SETUP_FAILED"));
    bt_hfp_codec_pref_test_reset();
}

static esp_err_t s_codec_save_result;

static esp_err_t codec_load_none(uint8_t *value)
{
    (void)value;
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t codec_save(uint8_t value)
{
    (void)value;
    return s_codec_save_result;
}

void test_hfp_codec_set_reports_whether_it_was_stored(void)
{
    static const bt_hfp_codec_pref_storage_t storage = {
        .load = codec_load_none,
        .save = codec_save,
    };
    bt_hfp_codec_pref_test_reset();
    bt_hfp_codec_pref_set_storage(&storage);

    s_codec_save_result = ESP_OK;
    const char *tx = execute_command("HFP CODEC CVSD");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC_SET|PREF=CVSD,STORED=YES"));

    /* A failed write is not an error: the preference still applies. */
    s_codec_save_result = ESP_FAIL;
    tx = execute_command("HFP CODEC MSBC");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC_SET|PREF=MSBC,STORED=NO"));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_MSBC, bt_hfp_codec_pref_get());
    bt_hfp_codec_pref_test_reset();
}

void test_hfp_codec_preference_is_set_and_parsed_exactly(void)
{
    bt_hfp_codec_pref_test_reset();
    const char *tx = execute_command("HFP CODEC CVSD");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC_SET|PREF=CVSD,STORED=NO"));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_CVSD, bt_hfp_codec_pref_get());

    tx = execute_command("HFP CODEC auto");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC_SET|PREF=AUTO"));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());

    tx = execute_command("HFP CODEC MSBC");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|CODEC_SET|PREF=MSBC"));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_MSBC, bt_hfp_codec_pref_get());
    (void)execute_command("HFP CODEC AUTO");

    const char *bad[] = { "HFP CODEC SBC", "HFP CODEC CVS", "HFP CODEC 1" };
    for (size_t index = 0U; index < sizeof(bad) / sizeof(bad[0]); ++index) {
        tx = execute_command(bad[index]);
        TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|UNKNOWN_CODEC_PREF|"));
        TEST_ASSERT_NULL(strstr(tx, "CODEC_SET"));
        TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
    }
    tx = execute_command("HFP CODEC CVSD EXTRA");
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|"));
    TEST_ASSERT_EQUAL(BT_HFP_CODEC_PREF_AUTO, bt_hfp_codec_pref_get());
}

void test_hfp_audio_start_under_msbc_preference_never_reports_cvsd(void)
{
    bt_hfp_codec_pref_test_reset();
    bt_hfp_manager_status_t status = connected_status();   /* codec CVSD */
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    (void)execute_command("HFP CODEC MSBC");

    /* Peer known not to offer mSBC: refused before anything is started. */
    bt_hfp_codec_pref_on_stack_codec(false);
    const char *tx = execute_command("HFP AUDIO START");
    TEST_ASSERT_EQUAL_UINT(0U, mock_bt_hfp_manager_audio_start_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|MSBC_UNAVAILABLE|PEER_NO_MSBC"));
    TEST_ASSERT_NULL(strstr(tx, "AUDIO_STARTED"));

    /* Peer offers mSBC but the link came up on CVSD: reported as an error. */
    bt_hfp_codec_pref_on_stack_codec(true);
    tx = execute_command("HFP AUDIO START");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_audio_start_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx,
        "ERR|HFP|MSBC_UNAVAILABLE|MSBC_SETUP_FAILED"));
    TEST_ASSERT_NULL(strstr(tx, "AUDIO_STARTED"));

    /* A wideband link is a normal success. */
    status.duplex.codec = BT_HFP_CODEC_MSBC;
    mock_bt_hfp_manager_set_status(&status, ESP_OK);
    tx = execute_command("HFP AUDIO START");
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|AUDIO_STARTED|GEN=77,CODEC=MSBC"));
    bt_hfp_codec_pref_test_reset();
}

void test_hfp_stats_max_values_are_split_without_truncation(void)
{
    bt_hfp_manager_stats_t stats;
    memset(&stats, 0xFF, sizeof(stats));
    stats.peer_valid = true;
    memcpy(stats.peer_mac, PEER, sizeof(PEER));
    mock_bt_hfp_manager_set_stats(&stats, ESP_OK);

    const char *tx = execute_command("HFP STATS");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_stats_calls());
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_diagnostics_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_STATE|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_AUDIO3|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_AUDIO4|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_I2S5|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_RESOURCE1|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "INFO|HFP|STATS_CALLBACK|"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|STATS|"));
    TEST_ASSERT_NULL(strstr(tx, "RESPONSE_TOO_LONG"));
    TEST_ASSERT_NULL(strstr(tx, "STATS_LINE_TOO_LONG"));
}

void test_hfp_stats_reports_fd13_available_diagnostics(void)
{
    bt_hfp_manager_diagnostics_t diagnostics;
    memset(&diagnostics, 0, sizeof(diagnostics));
    diagnostics.heap_available = true;
    diagnostics.free_internal_bytes = 123456U;
    diagnostics.minimum_free_heap_bytes_lifetime = 65432U;
    diagnostics.largest_internal_free_block_bytes = 54321U;
    diagnostics.hfp_app_task_stack_available = true;
    diagnostics.hfp_app_task_min_free_stack_bytes_lifetime = 4096U;
    diagnostics.i2s_writer_task_stack_available = true;
    diagnostics.i2s_writer_task_min_free_stack_bytes_lifetime = 2048U;
    diagnostics.incoming_callback_available = true;
    diagnostics.incoming_callback_budget_us = 2000U;
    diagnostics.incoming_callback_last_us = 123U;
    diagnostics.incoming_callback_max_us_lifetime = 456U;
    diagnostics.incoming_callback_over_budget_lifetime = 7U;
    mock_bt_hfp_manager_set_diagnostics(&diagnostics, ESP_OK);

    const char *tx = execute_command("HFP STATS");
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "INFO|HFP|STATS_RESOURCE1|HEAP_STATE=AVAILABLE,"
            "FREE_INTERNAL_BYTES=123456,"
            "MIN_FREE_HEAP_BYTES_LIFETIME=65432,"
            "LARGEST_INTERNAL_BLOCK_BYTES=54321"));
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "INFO|HFP|STATS_RESOURCE2|HFP_APP_TASK_STATE=AVAILABLE,"
            "HFP_APP_MIN_FREE_STACK_BYTES_LIFETIME=4096,"
            "I2S_WRITER_TASK_STATE=AVAILABLE,"
            "I2S_WRITER_MIN_FREE_STACK_BYTES_LIFETIME=2048"));
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "INFO|HFP|STATS_CALLBACK|STATE=AVAILABLE,BUDGET_US=2000,"
            "LAST_US=123,MAX_US_LIFETIME=456,OVER_BUDGET_LIFETIME=7"));
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|STATS|"));
}

void test_hfp_stats_reports_unavailable_diagnostics_without_fake_zero(void)
{
    const char *tx = execute_command("HFP STATS");
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "HEAP_STATE=UNAVAILABLE,FREE_INTERNAL_BYTES=NA,"
            "MIN_FREE_HEAP_BYTES_LIFETIME=NA,"
            "LARGEST_INTERNAL_BLOCK_BYTES=NA"));
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "HFP_APP_TASK_STATE=UNAVAILABLE,"
            "HFP_APP_MIN_FREE_STACK_BYTES_LIFETIME=NA,"
            "I2S_WRITER_TASK_STATE=UNAVAILABLE,"
            "I2S_WRITER_MIN_FREE_STACK_BYTES_LIFETIME=NA"));
    TEST_ASSERT_NOT_NULL(strstr(
        tx, "STATS_CALLBACK|STATE=UNAVAILABLE,BUDGET_US=NA,LAST_US=NA,"
            "MAX_US_LIFETIME=NA,OVER_BUDGET_LIFETIME=NA"));
    TEST_ASSERT_NULL(strstr(tx, "FREE_INTERNAL_BYTES=0"));
}

void test_hfp_stats_diagnostic_failure_is_exact_and_not_partial(void)
{
    mock_bt_hfp_manager_set_diagnostics(NULL, ESP_ERR_TIMEOUT);
    const char *tx = execute_command("HFP STATS");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_stats_calls());
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_diagnostics_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|ESP_ERR_TIMEOUT|"));
    TEST_ASSERT_NULL(strstr(tx, "INFO|HFP|STATS_STATE|"));
    TEST_ASSERT_NULL(strstr(tx, "OK|HFP|STATS|"));
}

void test_hfp_resetstats_reports_exact_success_or_failure(void)
{
    const char *tx = execute_command("HFP RESETSTATS");
    TEST_ASSERT_EQUAL_UINT(1U, mock_bt_hfp_manager_reset_stats_calls());
    TEST_ASSERT_NOT_NULL(strstr(tx, "OK|HFP|STATS_RESET|"));

    mock_bt_hfp_manager_set_reset_stats_result(ESP_ERR_INVALID_STATE);
    tx = execute_command("HFP RESETSTATS");
    TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|ESP_ERR_INVALID_STATE|"));
    TEST_ASSERT_NULL(strstr(tx, "STATS_RESET"));
}

void test_hfp_invalid_forms_are_explicit(void)
{
    const char *commands[] = {
        "HFP", "HFP STATUS EXTRA", "HFP CONNECT",
        "HFP DISCONNECT EXTRA", "HFP AUDIO", "HFP AUDIO PAUSE",
        "HFP MODE", "HFP CODEC EXTRA", "HFP CODEC CVSD EXTRA",
        "HFP STATS EXTRA",
        "HFP RESETSTATS EXTRA", "HFP UNKNOWN",
    };
    for (size_t index = 0U; index < sizeof(commands) / sizeof(commands[0]);
         ++index) {
        const char *tx = execute_command(commands[index]);
        TEST_ASSERT_NOT_NULL(strstr(tx, "ERR|HFP|"));
    }
}

void test_response_overflow_fails_closed_without_buffer_overread(void)
{
    char data[700];
    memset(data, 'X', sizeof(data) - 1U);
    data[sizeof(data) - 1U] = '\0';
    mock_uart_reset_tx();
    TEST_ASSERT_EQUAL(CMD_ERROR_TOO_MANY_PARAMS,
                      cmd_send_response(CMD_STATUS_OK, "HFP", "TEST", data));
    TEST_ASSERT_EQUAL_STRING("ERR|HFP|RESPONSE_TOO_LONG|\r\n",
                             mock_uart_get_tx_data());
}
