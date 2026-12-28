/*
 * mic_in — receives the WROOM32's HFP microphone I2S output and measures it.
 *
 * The WROOM32 (esp_bt_audio_source, hfp_i2s_output) is the clock master on its
 * I2S0: BCLK=GPIO32, WS=GPIO33, DOUT=GPIO27, 16 kHz, mono in the left slot,
 * 16-bit Philips. It only drives the clocks while HFP call audio is running.
 * The S3 is a slave receiver on a second I2S port:
 *
 *   WROOM32 GPIO32 (BCLK) -> S3 GPIO9
 *   WROOM32 GPIO33 (WS)   -> S3 GPIO10
 *   WROOM32 GPIO27 (DOUT) -> S3 GPIO11
 *
 * Samples go straight into a mic_meter; nothing is stored or forwarded.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "mic_meter.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MIC_IN_SAMPLE_RATE_HZ 16000
#define MIC_IN_GPIO_BCLK      9
#define MIC_IN_GPIO_WS        10
#define MIC_IN_GPIO_DIN       11

typedef enum {
    MIC_IN_STOPPED = 0,
    MIC_IN_WAITING_FOR_CLOCK,   /* started, but no samples are arriving */
    MIC_IN_RUNNING,
} mic_in_state_t;

typedef struct {
    mic_in_state_t state;
    uint64_t samples_total;     /* since start */
    uint32_t read_timeouts;     /* reads that returned nothing (no clock) */
    uint32_t read_errors;
    mic_meter_report_t window;  /* measurement since the last window reset */
} mic_in_status_t;

const char *mic_in_state_name(mic_in_state_t state);

#ifdef ESP_PLATFORM
#include "esp_err.h"

/* Start/stop are idempotent. Start claims the I2S port and pins. */
esp_err_t mic_in_start(void);
esp_err_t mic_in_stop(void);
/* Expected test-tone frequency for the tone share (0 = none). Restarts the
 * measurement window. */
void mic_in_set_expect(uint32_t hz);
/* Snapshot; with reset_window the measurement window restarts afterwards. */
void mic_in_get_status(mic_in_status_t *out, bool reset_window);
#endif

#ifdef __cplusplus
}
#endif
