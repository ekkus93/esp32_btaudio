/* console — USB-Serial-JTAG line reader + command dispatch (WIFI-1c). */
#include "console.h"
#include "wifi_mgr.h"
#include "stations.h"
#include "runtime_capabilities.h"
#include "tone.h"
#include "mic_in.h"
#include "afh_feed.h"

#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CONSOLE_LINE_MAX 160

/* WIFI <ssid> [pass] | WIFI STATUS | WIFI RESET */
static void handle_wifi(char *args)
{
    while (*args == ' ') args++;
    if (*args == '\0') {
        printf("ERR|WIFI|MISSING_ARG|usage: WIFI <ssid> [pass] | STATUS | RESET\n");
        return;
    }
    if (strcasecmp(args, "STATUS") == 0) {
        char buf[160];
        wifi_mgr_get_status(buf, sizeof(buf));
        printf("OK|WIFI|STATUS|%s\n", buf);
        return;
    }
    if (strcasecmp(args, "RESET") == 0) {
        esp_err_t e = wifi_mgr_reset();
        if (e == ESP_OK) {
            printf("OK|WIFI|RESET|AP\n");
        } else {
            printf("ERR|WIFI|RESET|%s\n", esp_err_to_name(e));
        }
        return;
    }
    /* WIFI <ssid> [pass] — ssid is the first token, pass is the rest (may be
     * empty for an open network). WPA2 passwords have no spaces in practice. */
    char *ssid = args;
    char *pass = strchr(args, ' ');
    if (pass) {
        *pass++ = '\0';
        while (*pass == ' ') pass++;
    } else {
        pass = "";
    }
    esp_err_t e = wifi_mgr_set_creds(ssid, pass);
    if (e == ESP_OK) {
        printf("OK|WIFI|PROVISIONED|ssid=%s\n", ssid);
    } else {
        printf("ERR|WIFI|SET_FAILED|%s\n", esp_err_to_name(e));
    }
}

/* STATIONS RESET — the only supported subcommand. Recovery path for a
 * CRC-corrupt persisted blob that stations_init() deliberately refused to
 * auto-repair (FIX3 §8.3). Local physical-presence path only: never
 * forwarded to the WROOM32, never reachable over HTTP. Republishes
 * runtime_capabilities so capabilities.stations flips true immediately, no
 * reboot required. */
static void handle_stations(char *args)
{
    while (*args == ' ') args++;
    if (strcasecmp(args, "RESET") != 0) {
        printf("ERR|STATIONS|UNKNOWN_SUBCOMMAND|usage: STATIONS RESET\n");
        return;
    }
    esp_err_t e = stations_reset_persisted();
    if (e == ESP_OK) {
        runtime_capabilities_t caps;
        runtime_capabilities_get(&caps);
        caps.stations = true;
        runtime_capabilities_publish(&caps);
        printf("OK|STATIONS|RESET|count=%d\n", stations_count());
    } else {
        printf("ERR|STATIONS|RESET_FAILED|%s\n", esp_err_to_name(e));
    }
}

/* TONE <hz> [amp_pct] | TONE OFF | TONE STATUS — the test tone the S3 sends
 * to the WROOM32 when the radio is not playing. */
static void handle_tone(char *args)
{
    while (*args == ' ') args++;
    if (strcasecmp(args, "OFF") == 0) {
        tone_off();
    } else if (*args != '\0' && strcasecmp(args, "STATUS") != 0) {
        char *end = NULL;
        long hz = strtol(args, &end, 10);
        if (end == args || hz < TONE_HZ_MIN || hz > TONE_HZ_MAX) {
            printf("ERR|TONE|BAD_ARG|usage: TONE <%d..%d> [amp 0..100] | OFF | STATUS\n",
                   TONE_HZ_MIN, TONE_HZ_MAX);
            return;
        }
        while (*end == ' ') end++;
        if (*end != '\0') {
            char *amp_end = NULL;
            long amp = strtol(end, &amp_end, 10);
            if (amp_end == end || amp < 0 || amp > 100) {
                printf("ERR|TONE|BAD_ARG|amp must be 0..100\n");
                return;
            }
            tone_set_amplitude((int)amp);
        }
        tone_set_voice(TONE_VOICE_SINE);
        tone_set((int)hz);
    } else if (*args == '\0') {
        printf("ERR|TONE|MISSING_ARG|usage: TONE <hz> [amp 0..100] | OFF | STATUS\n");
        return;
    }
    bool on = false;
    int hz_now = 0;
    tone_get(&on, &hz_now);
    printf("OK|TONE|%s|hz=%d\n", on ? "ON" : "OFF", hz_now);
}

/* MIC START | STOP | STATUS | RESET | EXPECT <hz> — measure the WROOM32's HFP
 * microphone I2S output (see mic_in.h for the wiring). STATUS reports the
 * window since the last RESET or EXPECT. */
static void handle_mic(char *args)
{
    while (*args == ' ') args++;
    bool reset = false;
    if (strcasecmp(args, "START") == 0) {
        esp_err_t e = mic_in_start();
        if (e != ESP_OK) { printf("ERR|MIC|START|%s\n", esp_err_to_name(e)); return; }
    } else if (strcasecmp(args, "STOP") == 0) {
        esp_err_t e = mic_in_stop();
        if (e != ESP_OK) { printf("ERR|MIC|STOP|%s\n", esp_err_to_name(e)); return; }
    } else if (strcasecmp(args, "RESET") == 0) {
        reset = true;
    } else if (strncasecmp(args, "EXPECT", 6) == 0 && (args[6] == ' ' || args[6] == '\0')) {
        char *end = NULL;
        long hz = strtol(args + 6, &end, 10);
        if (end == args + 6 || hz < 0 || hz >= MIC_IN_SAMPLE_RATE_HZ / 2) {
            printf("ERR|MIC|BAD_ARG|usage: MIC EXPECT <0..%d>\n", MIC_IN_SAMPLE_RATE_HZ / 2 - 1);
            return;
        }
        mic_in_set_expect((uint32_t)hz);
    } else if (strcasecmp(args, "STATUS") != 0) {
        printf("ERR|MIC|UNKNOWN_SUBCOMMAND|usage: MIC START | STOP | STATUS | RESET | EXPECT <hz>\n");
        return;
    }
    mic_in_status_t st;
    mic_in_get_status(&st, reset);
    const mic_meter_report_t *w = &st.window;
    int32_t db = w->dbfs_x10;
    printf("OK|MIC|STATUS|STATE=%s,TOTAL=%" PRIu64 ",TIMEOUTS=%" PRIu32 ",ERRORS=%" PRIu32
           ",WIN_SAMPLES=%" PRIu64 ",RMS=%" PRIu32 ",DBFS=%s%" PRId32 ".%" PRId32
           ",PEAK=%" PRId32 ",CLIPPED=%" PRIu64 ",HZ=%" PRIu32 ",EXPECT=%" PRIu32
           ",TONE_PCT=%" PRId32 "\n",
           mic_in_state_name(st.state), st.samples_total, st.read_timeouts, st.read_errors,
           w->samples, w->rms, db < 0 ? "-" : "", (db < 0 ? -db : db) / 10,
           (db < 0 ? -db : db) % 10, w->peak, w->clipped, w->est_hz, w->expect_hz,
           w->tone_pct);
}

/* AFH [STATUS] | SCAN — the Wi-Fi channel reports sent to the WROOM32 (see
 * afh_feed.h). SCAN asks for one now; its result shows in a later STATUS. */
static void handle_afh(char *args)
{
    while (*args == ' ') args++;
    if (strcasecmp(args, "SCAN") == 0) {
        afh_feed_kick();
    } else if (*args != '\0' && strcasecmp(args, "STATUS") != 0) {
        printf("ERR|AFH|UNKNOWN_SUBCOMMAND|usage: AFH [STATUS] | SCAN\n");
        return;
    }
    afh_feed_status_t st;
    afh_feed_get_status(&st);
    char cmd[AFH_REPORT_CMD_MAX] = "";
    (void)afh_report_command(st.strength, cmd, sizeof(cmd));
    printf("OK|AFH|STATUS|RUNNING=%d,SCANS=%" PRIu32 ",SCAN_FAILS=%" PRIu32
           ",SENT=%" PRIu32 ",SEND_FAILS=%" PRIu32 ",WIFI=%s,WROOM=%s\n",
           st.running ? 1 : 0, st.scans_ok, st.scans_failed, st.sent_ok,
           st.sent_failed, cmd + 9, st.wroom);
}

static void dispatch(char *line)
{
    while (*line == ' ') line++;
    if (*line == '\0') return;
    char *args = strchr(line, ' ');
    if (args) *args++ = '\0';
    else args = line + strlen(line);   /* empty args */

    if (strcasecmp(line, "WIFI") == 0) {
        handle_wifi(args);
    } else if (strcasecmp(line, "STATIONS") == 0) {
        handle_stations(args);
    } else if (strcasecmp(line, "TONE") == 0) {
        handle_tone(args);
    } else if (strcasecmp(line, "MIC") == 0) {
        handle_mic(args);
    } else if (strcasecmp(line, "AFH") == 0) {
        handle_afh(args);
    } else if (strcasecmp(line, "STATUS") == 0) {
        char buf[160];
        wifi_mgr_get_status(buf, sizeof(buf));
        printf("OK|STATUS|%s\n", buf);
    } else {
        printf("ERR|UNKNOWN|%s\n", line);
    }
    fflush(stdout);
}

static void console_task(void *arg)
{
    (void)arg;
    uint8_t rx[64];
    char line[CONSOLE_LINE_MAX];
    size_t len = 0;
    printf("DIAG|CONSOLE|READY|cmds=WIFI <ssid> [pass],WIFI STATUS,WIFI RESET,STATIONS RESET,TONE,MIC,AFH,STATUS\n");
    fflush(stdout);
    for (;;) {
        int n = usb_serial_jtag_read_bytes(rx, sizeof(rx), pdMS_TO_TICKS(100));
        for (int i = 0; i < n; i++) {
            char c = (char)rx[i];
            if (c == '\r' || c == '\n') {
                if (len > 0) {
                    line[len] = '\0';
                    dispatch(line);
                    len = 0;
                }
            } else if (len < CONSOLE_LINE_MAX - 1) {
                line[len++] = c;
            }
        }
    }
}

esp_err_t console_start(void)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    esp_err_t err = usb_serial_jtag_driver_install(&cfg);
    if (err != ESP_OK) return err;
    /* Route stdio through the driver so printf() stays consistent with reads. */
    usb_serial_jtag_vfs_use_driver();
    if (xTaskCreate(console_task, "console", 4096, NULL, tskIDLE_PRIORITY + 2, NULL)
            != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
