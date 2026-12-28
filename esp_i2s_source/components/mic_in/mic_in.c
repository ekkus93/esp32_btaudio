/* mic_in — see mic_in.h. Thin IDF glue around mic_meter. */
#include "mic_in.h"

const char *mic_in_state_name(mic_in_state_t state)
{
    switch (state) {
    case MIC_IN_STOPPED:           return "STOPPED";
    case MIC_IN_WAITING_FOR_CLOCK: return "WAITING_FOR_CLOCK";
    case MIC_IN_RUNNING:           return "RUNNING";
    default:                       return "UNKNOWN";
    }
}

#ifdef ESP_PLATFORM
#include <string.h>

#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MIC_IN_BLOCK_SAMPLES 320          /* 20 ms at 16 kHz */
#define MIC_IN_READ_TIMEOUT_MS 200
#define MIC_IN_STOP_WAIT_MS 2000

static const char *TAG = "mic_in";

static SemaphoreHandle_t s_lock;          /* guards everything below */
static i2s_chan_handle_t s_rx_chan;
static TaskHandle_t s_task;
static volatile bool s_stop_requested;
static SemaphoreHandle_t s_task_done;
static mic_meter_t s_meter;
static uint32_t s_expect_hz;
static mic_in_state_t s_state = MIC_IN_STOPPED;
static uint64_t s_samples_total;
static uint32_t s_read_timeouts;
static uint32_t s_read_errors;

static bool ensure_lock(void)
{
    if (s_lock == NULL) s_lock = xSemaphoreCreateMutex();
    return s_lock != NULL;
}

static void reader_task(void *arg)
{
    (void)arg;
    static int16_t block[MIC_IN_BLOCK_SAMPLES];
    while (!s_stop_requested) {
        size_t got = 0;
        /* i2s_channel_read() takes milliseconds, not ticks: it converts the
         * value itself. Passing ticks made this 20 ms at the 100 Hz tick. */
        esp_err_t err = i2s_channel_read(s_rx_chan, block, sizeof(block), &got,
                                         MIC_IN_READ_TIMEOUT_MS);
        size_t samples = got / sizeof(int16_t);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (samples > 0U) {
            mic_meter_feed(&s_meter, block, samples);
            s_samples_total += samples;
            s_state = MIC_IN_RUNNING;
        } else if (err == ESP_ERR_TIMEOUT) {
            s_read_timeouts++;
            s_state = MIC_IN_WAITING_FOR_CLOCK;
        } else if (err != ESP_OK) {
            s_read_errors++;
        }
        xSemaphoreGive(s_lock);
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) vTaskDelay(pdMS_TO_TICKS(100));
    }
    xSemaphoreGive(s_task_done);
    vTaskDelete(NULL);
}

static esp_err_t open_channel(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_SLAVE);
    esp_err_t err = i2s_new_channel(&chan_cfg, NULL, &s_rx_chan);  /* RX only */
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MIC_IN_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_IN_GPIO_BCLK,
            .ws   = MIC_IN_GPIO_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = MIC_IN_GPIO_DIN,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    /* Match the WROOM32 master exactly (hfp_i2s_output_platform.c): 16-bit
     * slots, WS high/low for 16 BCLK each, data in the left slot. */
    std_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_16BIT;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    std_cfg.slot_cfg.ws_width = 16;
    /* Slave sampling margin, as in i2s_out: internal clock well above 8x BCLK
     * (BCLK is 512 kHz here). */
    std_cfg.clk_cfg.bclk_div = 16;

    err = i2s_channel_init_std_mode(s_rx_chan, &std_cfg);
    if (err == ESP_OK) err = i2s_channel_enable(s_rx_chan);
    if (err != ESP_OK) {
        i2s_del_channel(s_rx_chan);
        s_rx_chan = NULL;
    }
    return err;
}

esp_err_t mic_in_start(void)
{
    if (!ensure_lock()) return ESP_ERR_NO_MEM;
    if (s_task != NULL) return ESP_OK;
    if (s_task_done == NULL) s_task_done = xSemaphoreCreateBinary();
    if (s_task_done == NULL) return ESP_ERR_NO_MEM;

    esp_err_t err = open_channel();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S RX setup failed: %s", esp_err_to_name(err));
        return err;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mic_meter_reset(&s_meter, MIC_IN_SAMPLE_RATE_HZ, s_expect_hz);
    s_samples_total = 0;
    s_read_timeouts = 0;
    s_read_errors = 0;
    s_state = MIC_IN_WAITING_FOR_CLOCK;
    xSemaphoreGive(s_lock);

    s_stop_requested = false;
    if (xTaskCreate(reader_task, "mic_in", 4096, NULL, tskIDLE_PRIORITY + 3, &s_task) != pdPASS) {
        s_task = NULL;
        i2s_channel_disable(s_rx_chan);
        i2s_del_channel(s_rx_chan);
        s_rx_chan = NULL;
        s_state = MIC_IN_STOPPED;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t mic_in_stop(void)
{
    if (s_task == NULL) return ESP_OK;
    s_stop_requested = true;
    /* The reader wakes at least every MIC_IN_READ_TIMEOUT_MS. */
    if (xSemaphoreTake(s_task_done, pdMS_TO_TICKS(MIC_IN_STOP_WAIT_MS)) != pdTRUE) {
        s_stop_requested = false;   /* still running: leave everything in place */
        return ESP_ERR_TIMEOUT;
    }
    s_task = NULL;
    i2s_channel_disable(s_rx_chan);
    i2s_del_channel(s_rx_chan);
    s_rx_chan = NULL;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = MIC_IN_STOPPED;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

void mic_in_set_expect(uint32_t hz)
{
    if (!ensure_lock()) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_expect_hz = hz;
    mic_meter_reset(&s_meter, MIC_IN_SAMPLE_RATE_HZ, s_expect_hz);
    xSemaphoreGive(s_lock);
}

void mic_in_get_status(mic_in_status_t *out, bool reset_window)
{
    memset(out, 0, sizeof(*out));
    if (!ensure_lock()) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->state = s_state;
    out->samples_total = s_samples_total;
    out->read_timeouts = s_read_timeouts;
    out->read_errors = s_read_errors;
    mic_meter_report(&s_meter, &out->window);
    if (reset_window) mic_meter_reset(&s_meter, MIC_IN_SAMPLE_RATE_HZ, s_expect_hz);
    xSemaphoreGive(s_lock);
}
#endif /* ESP_PLATFORM */
