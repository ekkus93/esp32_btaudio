/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#include <stdio.h>
/* stdlib.h and string.h removed (CODE_REVIEW4 Task 5.1): No malloc/free/memcpy/strlen used in main.c */
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"

/* Bluetooth includes */
#include "esp_bt.h"
#include "command_interface.h"
#include "uart_audio.h"
#include "driver/uart.h"
#include "audio_processor.h"
/* Needed for pin fallbacks and i2s port constants when auto-initializing audio */
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "nvs_storage.h"
#include "bt_manager.h"

/* log tags */
#define BT_AV_TAG             "BT_AV"

/* device name */
#define LOCAL_DEVICE_NAME     "ESP_A2DP_SRC"

/* DIAG marker helper (CODE_REVIEW4 Task 5.2): Consolidate duplicated printf/esp_rom_printf.
 * WHY: Many diagnostic markers need both printf() (for buffered console) and esp_rom_printf()
 * (for unbuffered ROM output) to ensure maximum reliability across different boot stages and
 * console configurations. This macro eliminates duplication and ensures consistency.
 * Note: esp_rom_printf only available on ESP32, so we conditionally compile it. */
#ifdef CONFIG_IDF_TARGET_ESP32
#define DIAG_MARKER(msg, ...) do { \
    printf(msg "\r\n", ##__VA_ARGS__); \
    esp_rom_printf(msg "\r\n", ##__VA_ARGS__); \
} while(0)
#else
#define DIAG_MARKER(msg, ...) printf(msg "\r\n", ##__VA_ARGS__)
#endif

/* ── Auto-reconnect on boot ────────────────────────────────────────────────
 * If a MAC was persisted to NVS during a previous session and audio autostart
 * is enabled, start a connection round in the connection manager: up to
 * BT_RECONNECT_MAX_ATTEMPTS opens, none of them blocking app_main. One open
 * was not enough: it can fail when the headset pages the board at the same
 * moment, and nothing retried it.
 */
#ifdef ESP_PLATFORM
static void attempt_autoconnect_if_configured(void)
{
    char last_mac[18] = {0};
    esp_err_t err = nvs_storage_get_last_connected_mac(last_mac, sizeof(last_mac));
    if (err != ESP_OK) {
        ESP_LOGI(BT_AV_TAG, "Auto-connect: no last-connected device stored, skipping");  // NOLINT(bugprone-branch-clone)
        return;
    }
    if (!bt_manager_is_autostart_enabled()) {
        ESP_LOGI(BT_AV_TAG, "Auto-connect: autostart disabled, skipping (LAST_MAC=%s)", last_mac);  // NOLINT(bugprone-branch-clone)
        return;
    }
    ESP_LOGI(BT_AV_TAG, "Auto-connect: attempting to reconnect to last device %s", last_mac);  // NOLINT(bugprone-branch-clone)
    esp_err_t conn_err = bt_connection_manager_connect_with_retries(last_mac);
    if (conn_err != ESP_OK) {
        ESP_LOGW(BT_AV_TAG, "Auto-connect: could not be started (%d)", conn_err);  // NOLINT(bugprone-branch-clone)
    }
}
#endif

/* Small FreeRTOS task that polls the command interface */
static void cmd_process_task(void* arg) {
    (void)arg;
    for (;;) {
        cmd_process();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* keepalive output remains silent to avoid audible beeps */

/**
 * @brief Load audio configuration for boot-time initialization
 * 
 * Centralizes all audio policy decisions (pin assignments, sample rate,
 * volume, etc.) in one place. Uses Kconfig compile-time defaults which
 * can be overridden via menuconfig, and checks NVS for persisted pin
 * overrides that take precedence at runtime.
 * 
 * @return audio_config_t Fully-populated audio configuration ready for
 *                        audio_processor_init()
 * 
 * Configuration hierarchy (highest precedence first):
 * 1. NVS runtime overrides (I2S pins only for now)
 * 2. Kconfig compile-time defaults (sample rate, volume, bit depth, autostart)
 * 
 * Benefits:
 * - Single source of truth for audio boot policy
 * - Configurable via menuconfig (idf.py menuconfig)
 * - Runtime NVS overrides for field customization
 * - Separates "what" (policy) from "how" (initialization)
 */
/* Helper to map Kconfig sample rate to enum without nested conditionals */
static audio_sample_rate_t map_sample_rate_from_kconfig(void)
{
    switch (CONFIG_AUDIO_DEFAULT_SAMPLE_RATE) {
        case 44100: return AUDIO_SAMPLE_RATE_44K;
        case 48000: return AUDIO_SAMPLE_RATE_48K;
        case 32000: return AUDIO_SAMPLE_RATE_32K;
        case 22050: return AUDIO_SAMPLE_RATE_22K;
        case 16000: return AUDIO_SAMPLE_RATE_16K;
        default:    return AUDIO_SAMPLE_RATE_44K;  /* fallback if custom value */
    }
}

/* Helper to map Kconfig bit depth to enum without nested conditionals */
static audio_bit_depth_t map_bit_depth_from_kconfig(void)
{
    switch (CONFIG_AUDIO_DEFAULT_BIT_DEPTH) {
        case 16: return AUDIO_BIT_DEPTH_16;
        case 24: return AUDIO_BIT_DEPTH_24;
        case 32: return AUDIO_BIT_DEPTH_32;
        default: return AUDIO_BIT_DEPTH_16;  /* fallback */
    }
}

static audio_config_t load_audio_boot_config(void)
{
    audio_config_t aconf = {
        /* Use Kconfig defaults - configurable via menuconfig */
        .sample_rate = map_sample_rate_from_kconfig(),
        .bit_depth = map_bit_depth_from_kconfig(),
        .channels = AUDIO_CHANNEL_STEREO,
        .volume = CONFIG_AUDIO_DEFAULT_VOLUME,
        .mute = false,
        /* I2S1 on ESP32-classic. I2S0 is the multi-mode controller
         * (DAC/ADC/LCD/camera/PDM). During bring-up every clock-output test
         * failed on I2S0 — but that was the DAC-pin routing (BCLK/WS were on
         * GPIO25/26 then), NOT the port: with BCLK/WS on plain GPIO18/19 and
         * the framing fixed, I2S0 was re-verified working (laptop A2DP FFT,
         * 100% purity). I2S1 kept as the proven original; no reason to churn
         * a working selection. */
        .i2s_port = I2S_NUM_1,
        /* Fallback pin assignments match internal defaults in audio_processor.c
         * to ensure consistent behavior across boot paths */
        /* BCLK/WS moved off the DAC pins (GPIO25/26) to GPIO18/19: as I2S
         * master the WROOM32 must OUTPUT the clock, and GPIO25/26 (DAC) did
         * not route the I2S peripheral clock out (verified — pads stayed at the
         * noise floor while the internal clock ran). GPIO18/19 are plain
         * output-capable GPIOs. DIN stays GPIO22. Rewire the two clock jumpers
         * on the WROOM32 side accordingly. */
        .i2s_bclk_pin = GPIO_NUM_18,
        .i2s_ws_pin = GPIO_NUM_19,
        .i2s_din_pin = GPIO_NUM_22,
        .i2s_dout_pin = GPIO_NUM_NC,
    };

    /* Best-effort NVS override: if user has stored custom I2S pins, use them.
     * This allows runtime pin configuration without recompiling. */
    int bclk = -1;
    int word_select = -1;
    int din = -1;
    int dout = -1;
    if (nvs_storage_get_i2s_pins(&bclk, &word_select, &din, &dout) == ESP_OK) {
        if (bclk >= 0) {
            aconf.i2s_bclk_pin = bclk;
        }
        if (word_select >= 0) {
            aconf.i2s_ws_pin = word_select;
        }
        if (din >= 0) {
            aconf.i2s_din_pin = din;
        }
        if (dout >= 0) {
            aconf.i2s_dout_pin = dout;
        }
    }

    return aconf;
}

/*********************************
 * MAIN ENTRY POINT
 * 
 * Error Handling Policy:
 * - Platform services (NVS, UART, BLE mem release): ESP_ERROR_CHECK (fail-fast)
 *   Rationale: System cannot function without these. Failing fast prevents
 *   confusing "half-working" states and makes issues immediately visible.
 *   UART is foundational - cmd interface and all diagnostics depend on it.
 * 
 * - Subsystems (BT, Audio, CMD): Log errors but continue (graceful degradation)
 *   Rationale: Partial functionality > completely dead. Device remains useful
 *   for diagnostics even if one subsystem fails. Enables BT-only mode,
 *   audio-only mode, etc. Field robustness over brittleness.
 ********************************/

void app_main(void)
{
    /* Subsystem initialization status tracking (CODE_REVIEW4 Task 3.1).
     * WHY: "Ready" banner should reflect actual subsystem state, not just
     * completion of init sequence. If cmd or BT fails, banner would be
     * misleading. These flags enable accurate status reporting.
     * Updated as each subsystem initializes successfully. */
    bool cmd_ok = false;
    bool bt_ok = false;
    bool audio_ok = false;

    /* Free BLE controller memory to give Classic BT more DRAM.
     * WHY: This application uses only Bluetooth Classic (A2DP), not BLE.
     * ESP32 memory is limited; releasing unused BLE controller memory (21KB+)
     * reduces Classic BT stack pressure and prevents out-of-memory errors
     * during streaming. Must be called before esp_bt_controller_init(). */
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));    

    /* Very early unbuffered boot marker for programmatic test harness.
     * WHY: External test tools need a synchronization point to know when the
     * device has actually booted (vs. bootloader output or previous session).
     * This marker appears BEFORE subsystem init to prevent test scripts from
     * sending commands before the device is ready to process them.
     * Use DIAG_MARKER macro for reliable dual-output (buffered + unbuffered). */
    DIAG_MARKER("DIAG|BOOT|EARLY_BOOT_MARKER");

    ESP_LOGI(BT_AV_TAG, "ESP32 Bluetooth Audio Source starting");  // NOLINT(bugprone-branch-clone)
    /* Quiet the very chatty audio processor logs so CLI commands aren't
     * drowned out during diagnostics. Raise as needed when deep-diving.
     */
    esp_log_level_set("AUDIO_PROC", ESP_LOG_WARN);

    /* ========== UART Driver Initialization (Early Boot) ==========
     * 
     * OWNERSHIP: main.c owns UART driver installation for early diagnostics.
     * cmd_init() and all other components assume UART is already operational.
     * 
     * CONFIGURATION OWNERSHIP (CODE_REVIEW4 Task 2.3):
     *   - ESP-IDF boot ROM and console subsystem configure the console UART
     *     (pins, baud rate, data bits, parity, stop bits) during early boot
     *   - Default pins: UART0 uses GPIO1 (TX), GPIO3 (RX) - standard USB-serial
     *   - Default baud: 115200 (configurable via bootloader config or strap pins)
     *   - main.c ONLY installs the driver (allocates RX/TX buffers, enables interrupts)
     *   - We do NOT call uart_param_config() or uart_set_pin() - already done by ROM
     * 
     * USAGE: This console UART is used for BOTH:
     *   1. Console logging (ESP_LOGx, printf, esp_rom_printf)
     *   2. Command interface (cmd_process() reads commands from same UART)
     * 
     * RATIONALE: 
     *   - Early boot diagnostics require unbuffered uart_write_bytes()
     *     before subsystems initialize (printf/esp_rom_printf are insufficient)
     *   - Single UART architecture simplifies configuration and development
     *   - No need for separate debug/command channels in this BT audio application
     *   - (CODE_REVIEW4 Task 2.2 - Option A: commands always on console UART)
     * 
     * CONTRACT: Single install only - NEVER call uart_driver_delete() after
     * install as it breaks esp-console, logging, and the cmd layer.
     * 
     * ERROR HANDLING: UART is a platform service (fail-fast). If UART driver
     * installation fails, the device cannot function (cmd interface dead,
     * no control/diagnostics). ESP_ERROR_CHECK enforces this contract.
     */
#ifdef ESP_PLATFORM
    /* RX buffer sized for UARTAUDIO streaming: at 921600 baud (~92 KB/s)
     * 1024 B is only ~11 ms of slack — guaranteed overflow under normal
     * scheduler jitter. Default 8192 B gives ~89 ms of stall tolerance. */
#ifdef CONFIG_UART_AUDIO_RX_BUF_BYTES
    const int uart_rx_buf = CONFIG_UART_AUDIO_RX_BUF_BYTES;
#else
    const int uart_rx_buf = 1024;
#endif
    const int uart_tx_buf = 1024;
    
#ifdef CONFIG_ESP_CONSOLE_UART_NUM
    const int console_uart = CONFIG_ESP_CONSOLE_UART_NUM;
#else
    const int console_uart = UART_NUM_0;
#endif

    /* Event queue (UARTAUDIO diagnostics): lets the streaming reader task
     * distinguish hardware FIFO overruns from driver-buffer overflow and
     * wire errors. Depth 64 absorbs the ~15 UART_DATA events that can
     * accumulate between 20 ms reader drains at 921600 baud; outside
     * streaming nobody drains it, which is harmless (full queue just
     * drops further events, data flow is unaffected). */
    QueueHandle_t uart_evt_queue = NULL;
    ESP_ERROR_CHECK(uart_driver_install(console_uart, uart_rx_buf, uart_tx_buf, 64, &uart_evt_queue, 0));  // NOLINT(readability-suspicious-call-argument)
    uart_audio_set_event_queue(uart_evt_queue);
    
    /* Success markers for test harness: UART driver installed successfully */
    DIAG_MARKER("DIAG|BOOT|UART_INSTALL_SUCCESS|installed=1");

    /* Emit critical marker for test harness: UART driver is ready, cmd layer
     * can now perform synchronous I/O without driver installation races. */
    const char ready[] = "DIAG|BOOT|UART_READY_FOR_CMD_LAYER\r\n";
    uart_write_bytes(console_uart, ready, sizeof(ready)-1);
    uart_wait_tx_done(console_uart, pdMS_TO_TICKS(50));
#endif
    
    /* ========== Platform Services Initialization ==========
     * WHY: Platform services (NVS, UART) are foundational resources that
     * multiple subsystems depend on. main.c owns these to ensure single
     * initialization and clear ownership - prevents race conditions and
     * redundant init calls that could cause errors.
     * 
     * NVS (Non-Volatile Storage) must be initialized ONCE before any
     * component accesses persistent config (bt_manager for pairing info,
     * audio_processor for pin overrides, etc.). nvs_storage_init() handles
     * version mismatch and partition erase internally.
     */
    ESP_ERROR_CHECK(nvs_storage_init());
    
    /* ========== Command Interface Initialization ==========
     * WHY INIT ORDER MATTERS: Command interface is the "control plane" and
     * must be ready BEFORE the "data plane" (BT/Audio subsystems) starts.
     * 
     * Problem if reversed: BT manager would initialize and be ready to accept
     * connections, but commands like SCAN/PAIR/VOLUME wouldn't work yet.
     * Test harness and users would see confusing failures.
     * 
     * Correct order (control → data):
     *   1. cmd_init() - command parser ready
     *   2. cmd_process_task - command processing loop starts
     *   3. bt_manager_init() - BT subsystem can now be controlled
     *   4. audio_processor_init() - audio can now be controlled
     * 
     * This ensures commands are always available when subsystems need them.
     * 
     * ERROR HANDLING: cmd_init() is a subsystem (graceful degrade). If it
     * fails, we skip task creation and continue boot - device will function
     * without command interface (BT/Audio can still work). Failure is rare
     * (cmd_init() currently has no failure paths), but we check defensively.
     */
#ifdef ESP_PLATFORM
    cmd_status_t cmd_result = cmd_init();
    if (cmd_result != CMD_SUCCESS) {
        ESP_LOGE(BT_AV_TAG, "cmd_init() failed (%s) - command interface unavailable", cmd_status_to_name(cmd_result));  // NOLINT(bugprone-branch-clone)
        DIAG_MARKER("ERROR|CMD_IF|INIT_FAILED|code=%s|impact=NO_CMD_IF", cmd_status_to_name(cmd_result));
        ESP_LOGW(BT_AV_TAG, "Device will boot without command interface - BT/Audio may still function");  // NOLINT(bugprone-branch-clone)
        // Skip cmd task creation - device continues but cmd interface dead
    } else {
        // cmd_init() succeeded - proceed with task creation
        DIAG_MARKER("INFO|CMD_IF|BOOT_DIAG|CMD_INIT_SUCCESS");

        // Create command processing task - this starts the command interface
        // event loop so commands can be processed as soon as they arrive.
        // ERROR HANDLING: Task creation can fail (heap/stack exhausted). Check
        // return value and emit diagnostics. Device continues boot (graceful
        // degrade) but cmd processing unavailable.
        // Stack: HFP commands peak at about 5.2 KiB on hardware (MEM reports
        // CMD_STACK_MIN); 4096 overflowed on "HFP MODE".
        BaseType_t task_created = xTaskCreate(cmd_process_task, "cmd_proc", 8192, NULL, tskIDLE_PRIORITY + 1, NULL);
        if (task_created != pdPASS) {
            ESP_LOGE(BT_AV_TAG, "Failed to create cmd_process_task - heap/stack exhausted?");  // NOLINT(bugprone-branch-clone)
            DIAG_MARKER("ERROR|CMD_IF|TASK_CREATE_FAILED|impact=NO_CMD_PROCESSING");
            ESP_LOGW(BT_AV_TAG, "Device will boot without cmd processing - BT/Audio may still function");  // NOLINT(bugprone-branch-clone)
        } else {
            // Task created successfully - emit success markers
            DIAG_MARKER("INFO|CMD_IF|CMD_TASK_STARTED");
            // Mark command interface as fully operational (CODE_REVIEW4 Task 3.1)
            cmd_ok = true;
        }
    }
#endif

    /* ========== Bluetooth Initialization ==========
     * WHY NOW: Command interface is ready (control plane), so BT can safely
     * initialize knowing that users/tests can immediately control it via
     * SCAN/PAIR/CONNECT commands. BT stack initialization is slow (~1-2 sec)
     * and would block if done earlier.
     * 
     * WHY BEFORE AUDIO: BT manager owns the A2DP connection state. Audio
     * streaming can't start until BT is ready. If audio init fails, BT can
     * still be useful for diagnostics and manual pairing.
     */
    bt_manager_init_t bt_cfg = {
        .device_name = LOCAL_DEVICE_NAME,
        .connected_cb = NULL,
        .disconnected_cb = NULL,
    };

    if (bt_manager_init(&bt_cfg) != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "bt_manager_init failed");  // NOLINT(bugprone-branch-clone)
    } else {
        ESP_LOGI(BT_AV_TAG, "Bluetooth manager initialized - SCAN/PAIR commands ready");  // NOLINT(bugprone-branch-clone)
        // Mark Bluetooth subsystem as operational (CODE_REVIEW4 Task 3.1)
        bt_ok = true;

        /* ── Auto-reconnect on boot (only when BT and CMD are both ready) ── */
#ifdef ESP_PLATFORM
        if (cmd_ok) {
            /* Sync runtime autostart flag from NVS before the auto-connect check.
             * bt_manager_init() always resets s_autostart_enabled to true; without
             * this read the check in attempt_autoconnect_if_configured() would
             * ignore any NVS-persisted AUDIO_AUTOSTART=off setting. */
            {
                uint8_t autostart_nv = CONFIG_AUDIO_AUTOSTART_DEFAULT ? 1 : 0;
                nvs_storage_get_audio_autostart(&autostart_nv);
                bt_manager_set_autostart_enabled(autostart_nv != 0);
            }
            attempt_autoconnect_if_configured();
        }
#endif
    }

    /* ========== Audio Initialization ==========
     * WHY CONFIGURABLE AUTOSTART: Audio/I2S initialization allocates DMA
     * buffers, configures hardware pins, and starts interrupt handlers.
     * Not all deployments need audio immediately at boot:
     *   - Test harnesses may want to control init timing
     *   - Battery-powered devices may defer until actually needed
     *   - Multi-function devices may use BT for other purposes first
     * 
     * WHY LAST: Audio depends on both BT (for streaming) and CMD (for control).
     * Initializing audio before its dependencies would require complex
     * synchronization. Init order: Platform → Control → BT → Audio ensures
     * each layer has what it needs.
     * 
     * Configuration hierarchy (highest precedence first):
     * 1. NVS runtime setting - user can toggle via AUDIO_AUTOSTART command
     * 2. Kconfig compile-time default - project-wide default via menuconfig
     * 
     * load_audio_boot_config() encapsulates all policy (pins/rate/volume).
     * 
     * ERROR HANDLING (CODE_REVIEW4 Task 4.1): NVS reads can fail for multiple
     * reasons (corruption, flash errors, invalid data). We handle all error
     * paths explicitly to avoid undefined behavior from uninitialized variables.
     */
#ifdef ESP_PLATFORM
    {
#ifdef CONFIG_AUDIO_AUTOSTART_DEFAULT
        uint8_t autostart = CONFIG_AUDIO_AUTOSTART_DEFAULT ? 1 : 0; /* Kconfig default */
#else
        uint8_t autostart = 0; /* Default to disabled if not configured */
#endif
        esp_err_t autostart_err = nvs_storage_get_audio_autostart(&autostart);
        
        /* Explicit error handling: handle all possible NVS error codes */
        if (autostart_err == ESP_OK) {  // NOLINT(bugprone-branch-clone)
            /* NVS value read successfully - use it (already in autostart variable) */
            ESP_LOGI(BT_AV_TAG, "Audio autostart from NVS: %s", autostart ? "enabled" : "disabled");  // NOLINT(bugprone-branch-clone)
        } else if (autostart_err == ESP_ERR_NOT_FOUND) {
            /* Not set in NVS - use Kconfig default (already initialized above) */
            ESP_LOGI(BT_AV_TAG, "Audio autostart not set in NVS, using Kconfig default: %s",  // NOLINT(bugprone-branch-clone)
                     autostart ? "enabled" : "disabled");
        } else {
            /* Other NVS error (corruption, flash failure, etc.) - log warning and fall back to default */
#ifdef CONFIG_AUDIO_AUTOSTART_DEFAULT
            ESP_LOGW(BT_AV_TAG, "Failed to read audio_autostart from NVS (%s), using Kconfig default: %s",  // NOLINT(bugprone-branch-clone)
                     esp_err_to_name(autostart_err),
                     (CONFIG_AUDIO_AUTOSTART_DEFAULT ? "enabled" : "disabled"));
            autostart = CONFIG_AUDIO_AUTOSTART_DEFAULT ? 1 : 0; /* Reset to default on error */
#else
            ESP_LOGW(BT_AV_TAG, "Failed to read audio_autostart from NVS (%s), using default: disabled",  // NOLINT(bugprone-branch-clone)
                     esp_err_to_name(autostart_err));
            autostart = 0; /* Reset to disabled on error */
#endif
            printf("DIAG|AUDIO|NVS_READ_ERROR|key=autostart|err=%s|fallback=kconfig_default\r\n",
                   esp_err_to_name(autostart_err));
        }

        if (autostart) {
            audio_config_t aconf = load_audio_boot_config();

            esp_err_t aerr = audio_processor_init(&aconf);
            if (aerr != ESP_OK) {
                printf("DIAG|AUDIO|STATUS|init_failed|err=%s\r\n", esp_err_to_name(aerr));
            } else {
                aerr = audio_processor_start();
                if (aerr != ESP_OK) {
                    printf("DIAG|AUDIO|STATUS|start_failed|err=%s\r\n", esp_err_to_name(aerr));
                } else {
                    printf("DIAG|AUDIO|STATUS|initialized=1|running=1|autostart=1|volume=%u|mute=%d|rate=%d|bits=%d|ch=%d\r\n",
                           (unsigned)aconf.volume,
                           aconf.mute ? 1 : 0,
                           (int)aconf.sample_rate,
                           (int)aconf.bit_depth,
                           (int)aconf.channels);
                    // Mark audio subsystem as operational (CODE_REVIEW4 Task 3.1)
                    audio_ok = true;
                }
            }
        } else {
            printf("DIAG|AUDIO|STATUS|autostart=0|deferred=1\r\n");
            ESP_LOGI(BT_AV_TAG, "Audio autostart disabled - audio initialization deferred");  // NOLINT(bugprone-branch-clone)
        }
    }
#endif
    
    /* ========== Subsystem Status Banner (CODE_REVIEW4 Task 3.2) ==========
     * WHY CONDITIONAL: Banner should accurately reflect actual subsystem state.
     * Claiming "Ready" when cmd or BT failed misleads users and test harnesses.
     * 
     * STATUS TRACKING: Flags (cmd_ok, bt_ok, audio_ok) set during init sequence.
     * Only true if both init AND task/start succeeded (Task 3.1).
     * 
     * DIAG MARKER: Machine-readable subsystem status for test automation.
     */
    
    /* Emit machine-readable subsystem status for test harness */
#ifdef ESP_PLATFORM
    DIAG_MARKER("DIAG|BOOT|SUBSYSTEM_STATUS|cmd=%d|bt=%d|audio=%d", 
                cmd_ok ? 1 : 0, bt_ok ? 1 : 0, audio_ok ? 1 : 0);
#endif

    ESP_LOGI(BT_AV_TAG, "====================================================");  // NOLINT(bugprone-branch-clone)
    
    /* Conditional banner based on actual subsystem status */
    if (cmd_ok && bt_ok) {
        /* All critical subsystems operational - device fully functional */
        ESP_LOGI(BT_AV_TAG, "ESP32 Bluetooth Audio Source - Ready");  // NOLINT(bugprone-branch-clone)
        ESP_LOGI(BT_AV_TAG, "Use SCAN/PAIR/CONNECT commands to control BT");  // NOLINT(bugprone-branch-clone)
        ESP_LOGI(BT_AV_TAG, "Use START/STOP/VOLUME/BEEP commands to control audio");  // NOLINT(bugprone-branch-clone)
    } else {
        /* One or more subsystems failed - warn user of limited functionality */
        ESP_LOGI(BT_AV_TAG, "ESP32 Bluetooth Audio Source - Started with limited functionality:");  // NOLINT(bugprone-branch-clone)
        if (!cmd_ok) {
            ESP_LOGI(BT_AV_TAG, "  ⚠️  Command interface unavailable");  // NOLINT(bugprone-branch-clone)
        }
        if (!bt_ok) {
            ESP_LOGI(BT_AV_TAG, "  ⚠️  Bluetooth unavailable");  // NOLINT(bugprone-branch-clone)
        }
        if (cmd_ok || bt_ok) {
            ESP_LOGI(BT_AV_TAG, "Some features may still work.");  // NOLINT(bugprone-branch-clone)
        }
    }
    
    ESP_LOGI(BT_AV_TAG, "====================================================");  // NOLINT(bugprone-branch-clone)
    
    /* app_main() returns to FreeRTOS scheduler.
     * WHY THIS IS SAFE: FreeRTOS tasks (cmd_process_task, BT stack tasks,
     * audio I2S tasks) have already been created and are running. The
     * scheduler keeps them alive. An infinite loop here would waste CPU
     * cycles and stack space for no benefit. */
}
