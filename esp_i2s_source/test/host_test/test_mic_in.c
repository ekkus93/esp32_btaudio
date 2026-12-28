/* PR #5 review, R7: mic_in.c's reader and the driver's read timeout.
 *
 * i2s_channel_read() takes milliseconds. mic_in.c passed ticks, which is the
 * same number only at a 1 kHz tick: at this project's 100 Hz it asked for
 * 20 ms where 200 ms was meant. This file is built twice, at 100 Hz and at
 * 1 kHz (CMake sets configTICK_RATE_HZ), and the driver mock below records
 * the number it is given.
 *
 * The reader runs as a real thread and really blocks in the mocked read, so
 * stopping during a pending read is the real sequence. Mock time runs
 * MOCK_SPEEDUP times fast: a 200 ms read timeout waits 20 ms of wall time,
 * the 2 s stop allowance 200 ms. The recorded values are the nominal ones. */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "unity.h"
#include "mic_in.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MOCK_SPEEDUP 10U
#define EXPECTED_READ_TIMEOUT_MS 200U
#define STOP_ALLOWANCE_MS 2000U

static pthread_mutex_t s_mock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_mock_changed = PTHREAD_COND_INITIALIZER;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

static void sleep_real_ms(unsigned ms)
{
    struct timespec ts = { .tv_sec = ms / 1000U,
                           .tv_nsec = (long)(ms % 1000U) * 1000000L };
    nanosleep(&ts, NULL);
}

/* Wait on s_mock_changed, s_mock held, for a nominal duration.
 * Returns false when the time is up. */
static bool wait_nominal_until(const struct timespec *deadline)
{
    return pthread_cond_timedwait(&s_mock_changed, &s_mock, deadline) !=
           ETIMEDOUT;
}

static struct timespec deadline_after_nominal_ms(uint64_t nominal_ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    const uint64_t real_us = nominal_ms * 1000U / MOCK_SPEEDUP;
    ts.tv_sec += (time_t)(real_us / 1000000U);
    ts.tv_nsec += (long)(real_us % 1000000U) * 1000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return ts;
}

/* ================= I2S driver mock ================= */

static int s_channel;                 /* its address is the handle */
static unsigned s_channels_open;
static unsigned s_enable_calls;
static unsigned s_disable_calls;
static unsigned s_delete_calls;

static bool s_clock_present;          /* samples arrive */
static bool s_read_hangs;             /* the read does not come back */
static unsigned s_read_calls;
static uint32_t s_read_timeout_min;
static uint32_t s_read_timeout_max;
static unsigned s_reads_in_progress;
#define CALL_LOG 8
static double s_read_started_at[CALL_LOG];

esp_err_t i2s_new_channel(const i2s_chan_config_t *chan_cfg,
                          i2s_chan_handle_t *tx_handle,
                          i2s_chan_handle_t *rx_handle)
{
    TEST_ASSERT_NOT_NULL(chan_cfg);
    TEST_ASSERT_NULL(tx_handle);
    TEST_ASSERT_NOT_NULL(rx_handle);
    pthread_mutex_lock(&s_mock);
    s_channels_open++;
    pthread_mutex_unlock(&s_mock);
    *rx_handle = &s_channel;
    return ESP_OK;
}

esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t handle,
                                    const i2s_std_config_t *std_cfg)
{
    (void)handle;
    (void)std_cfg;
    return ESP_OK;
}

esp_err_t i2s_channel_enable(i2s_chan_handle_t handle)
{
    (void)handle;
    pthread_mutex_lock(&s_mock);
    s_enable_calls++;
    pthread_mutex_unlock(&s_mock);
    return ESP_OK;
}

esp_err_t i2s_channel_disable(i2s_chan_handle_t handle)
{
    (void)handle;
    pthread_mutex_lock(&s_mock);
    s_disable_calls++;
    pthread_mutex_unlock(&s_mock);
    return ESP_OK;
}

esp_err_t i2s_del_channel(i2s_chan_handle_t handle)
{
    (void)handle;
    pthread_mutex_lock(&s_mock);
    s_delete_calls++;
    s_channels_open--;
    pthread_mutex_unlock(&s_mock);
    return ESP_OK;
}

esp_err_t i2s_channel_write(i2s_chan_handle_t handle, const void *src,
                            size_t size, size_t *bytes_written,
                            TickType_t ticks_to_wait)
{
    (void)handle; (void)src; (void)size; (void)bytes_written;
    (void)ticks_to_wait;
    return ESP_FAIL;                  /* mic_in never writes */
}

/* A 1 kHz tone at 16 kHz, continuous across reads. */
static void fill_tone(int16_t *dst, size_t samples)
{
    static unsigned phase;
    for (size_t i = 0; i < samples; i++) {
        dst[i] = (int16_t)lround(8000.0 * sin(2.0 * 3.14159265358979 *
                                               (double)(phase % 16U) / 16.0));
        phase++;
    }
}

esp_err_t i2s_channel_read(i2s_chan_handle_t handle, void *dest, size_t size,
                           size_t *bytes_read, uint32_t timeout_ms)
{
    (void)handle;
    pthread_mutex_lock(&s_mock);
    if (s_read_calls < CALL_LOG) s_read_started_at[s_read_calls] = now_ms();
    s_read_calls++;
    if (timeout_ms < s_read_timeout_min) s_read_timeout_min = timeout_ms;
    if (timeout_ms > s_read_timeout_max) s_read_timeout_max = timeout_ms;
    s_reads_in_progress++;
    pthread_cond_broadcast(&s_mock_changed);

    const struct timespec deadline = deadline_after_nominal_ms(timeout_ms);
    bool timed_out = false;
    while (s_read_hangs || !s_clock_present) {
        if (s_read_hangs) {
            pthread_cond_wait(&s_mock_changed, &s_mock);
        } else if (!wait_nominal_until(&deadline)) {
            timed_out = !s_clock_present && !s_read_hangs;
            if (timed_out) break;
        }
    }
    s_reads_in_progress--;
    pthread_cond_broadcast(&s_mock_changed);
    pthread_mutex_unlock(&s_mock);

    if (timed_out) {
        *bytes_read = 0U;
        return ESP_ERR_TIMEOUT;
    }
    fill_tone((int16_t *)dest, size / sizeof(int16_t));
    *bytes_read = size;
    sleep_real_ms(2U);                /* a 20 ms block, in mock time */
    return ESP_OK;
}

/* ================= FreeRTOS mock on pthreads ================= */

typedef struct {
    bool binary;
    pthread_mutex_t mutex;            /* the mutex itself, or guards count */
    pthread_cond_t given;
    unsigned count;
} mock_sem_t;

static TickType_t s_last_binary_wait_ticks;

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    mock_sem_t *s = calloc(1, sizeof(*s));
    TEST_ASSERT_NOT_NULL(s);
    pthread_mutex_init(&s->mutex, NULL);
    return s;
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    mock_sem_t *s = calloc(1, sizeof(*s));
    TEST_ASSERT_NOT_NULL(s);
    s->binary = true;
    pthread_mutex_init(&s->mutex, NULL);
    pthread_cond_init(&s->given, NULL);
    return s;
}

int xSemaphoreTake(SemaphoreHandle_t handle, unsigned ticks)
{
    mock_sem_t *s = handle;
    if (!s->binary) {
        pthread_mutex_lock(&s->mutex);
        return pdTRUE;
    }
    s_last_binary_wait_ticks = (TickType_t)ticks;
    const struct timespec deadline = deadline_after_nominal_ms(
        (uint64_t)ticks * 1000U / configTICK_RATE_HZ);
    int taken = pdTRUE;
    pthread_mutex_lock(&s->mutex);
    while (s->count == 0U) {
        if (pthread_cond_timedwait(&s->given, &s->mutex, &deadline) ==
            ETIMEDOUT) {
            taken = (s->count != 0U) ? pdTRUE : pdFALSE;
            break;
        }
    }
    if (taken == pdTRUE) s->count = 0U;
    pthread_mutex_unlock(&s->mutex);
    return taken;
}

int xSemaphoreGive(SemaphoreHandle_t handle)
{
    mock_sem_t *s = handle;
    if (!s->binary) {
        pthread_mutex_unlock(&s->mutex);
        return pdTRUE;
    }
    pthread_mutex_lock(&s->mutex);
    s->count = 1U;
    pthread_cond_signal(&s->given);
    pthread_mutex_unlock(&s->mutex);
    return pdTRUE;
}

typedef struct {
    void (*entry)(void *);
    void *arg;
} task_start_t;

static unsigned s_tasks_created;
static unsigned s_tasks_ended;
static int s_task_token;

static void *task_trampoline(void *raw)
{
    task_start_t start = *(task_start_t *)raw;
    free(raw);
    start.entry(start.arg);
    return NULL;
}

BaseType_t xTaskCreate(void (*task)(void *), const char *name,
                       unsigned stack_depth, void *params, unsigned priority,
                       TaskHandle_t *out_handle)
{
    (void)name; (void)stack_depth; (void)priority;
    task_start_t *start = malloc(sizeof(*start));
    TEST_ASSERT_NOT_NULL(start);
    start->entry = task;
    start->arg = params;
    pthread_t thread;
    if (pthread_create(&thread, NULL, task_trampoline, start) != 0) {
        free(start);
        return pdFAIL;
    }
    pthread_detach(thread);
    pthread_mutex_lock(&s_mock);
    s_tasks_created++;
    pthread_mutex_unlock(&s_mock);
    if (out_handle != NULL) *out_handle = &s_task_token;
    return pdPASS;
}

/* The reader deletes itself as its last statement. */
void vTaskDelete(TaskHandle_t task)
{
    (void)task;
    pthread_mutex_lock(&s_mock);
    s_tasks_ended++;
    pthread_cond_broadcast(&s_mock_changed);
    pthread_mutex_unlock(&s_mock);
}

/* ================= helpers ================= */

static void set_clock(bool present)
{
    pthread_mutex_lock(&s_mock);
    s_clock_present = present;
    pthread_cond_broadcast(&s_mock_changed);
    pthread_mutex_unlock(&s_mock);
}

static void set_read_hangs(bool hangs)
{
    pthread_mutex_lock(&s_mock);
    s_read_hangs = hangs;
    pthread_cond_broadcast(&s_mock_changed);
    pthread_mutex_unlock(&s_mock);
}

static unsigned read_calls(void)
{
    pthread_mutex_lock(&s_mock);
    const unsigned n = s_read_calls;
    pthread_mutex_unlock(&s_mock);
    return n;
}

static mic_in_status_t status(void)
{
    mic_in_status_t st;
    mic_in_get_status(&st, false);
    return st;
}

/* Poll for up to 3 s of wall time; the caller asserts on the result. */
#define WAIT_FOR(condition) do { \
        for (int spin_ = 0; spin_ < 3000 && !(condition); spin_++) { \
            sleep_real_ms(1U); \
        } \
        TEST_ASSERT_TRUE_MESSAGE((condition), #condition); \
    } while (0)

static void wait_until_a_read_is_pending(void)
{
    pthread_mutex_lock(&s_mock);
    while (s_reads_in_progress == 0U) {
        pthread_cond_wait(&s_mock_changed, &s_mock);
    }
    pthread_mutex_unlock(&s_mock);
}

static void wait_for_reader_to_end(void)
{
    pthread_mutex_lock(&s_mock);
    while (s_tasks_ended < s_tasks_created) {
        pthread_cond_wait(&s_mock_changed, &s_mock);
    }
    pthread_mutex_unlock(&s_mock);
}

void setUp(void)
{
    pthread_mutex_lock(&s_mock);
    s_clock_present = false;
    s_read_hangs = false;
    s_read_calls = 0U;
    s_read_timeout_min = UINT32_MAX;
    s_read_timeout_max = 0U;
    s_enable_calls = 0U;
    s_disable_calls = 0U;
    s_delete_calls = 0U;
    memset(s_read_started_at, 0, sizeof(s_read_started_at));
    pthread_mutex_unlock(&s_mock);
    s_last_binary_wait_ticks = 0U;
}

void tearDown(void)
{
    /* Leave nothing running for the next test, whatever this one did. */
    set_read_hangs(false);
    (void)mic_in_stop();
    wait_for_reader_to_end();
    TEST_ASSERT_EQUAL(MIC_IN_STOPPED, status().state);
}

/* ================= tests ================= */

static void test_the_driver_is_given_200_ms_whatever_the_tick_rate(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    WAIT_FOR(read_calls() >= 4U);
    set_clock(true);
    WAIT_FOR(status().state == MIC_IN_RUNNING);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_stop());

    pthread_mutex_lock(&s_mock);
    const uint32_t lowest = s_read_timeout_min;
    const uint32_t highest = s_read_timeout_max;
    pthread_mutex_unlock(&s_mock);
    TEST_ASSERT_EQUAL_UINT32(EXPECTED_READ_TIMEOUT_MS, lowest);
    TEST_ASSERT_EQUAL_UINT32(EXPECTED_READ_TIMEOUT_MS, highest);
}

static void test_no_clock_is_reported_after_a_timeout_and_counted(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    TEST_ASSERT_EQUAL(MIC_IN_WAITING_FOR_CLOCK, status().state);
    WAIT_FOR(status().read_timeouts >= 3U);

    const mic_in_status_t st = status();
    TEST_ASSERT_EQUAL(MIC_IN_WAITING_FOR_CLOCK, st.state);
    TEST_ASSERT_EQUAL_UINT64(0U, st.samples_total);
    TEST_ASSERT_EQUAL_UINT32(0U, st.read_errors);
    TEST_ASSERT_EQUAL_STRING("WAITING_FOR_CLOCK", mic_in_state_name(st.state));

    /* One timeout per read, and the reads are a read timeout apart: 200 ms
     * nominal is 20 ms of wall time here. The ticks-for-milliseconds bug at
     * 100 Hz made them 2 ms apart. A sleep never ends early, so only the
     * lower bound is checked. */
    pthread_mutex_lock(&s_mock);
    const double first_gap = s_read_started_at[1] - s_read_started_at[0];
    const double second_gap = s_read_started_at[2] - s_read_started_at[1];
    pthread_mutex_unlock(&s_mock);
    const double least = (double)EXPECTED_READ_TIMEOUT_MS / MOCK_SPEEDUP - 1.0;
    TEST_ASSERT_TRUE_MESSAGE(first_gap >= least, "reads closer than the timeout");
    TEST_ASSERT_TRUE_MESSAGE(second_gap >= least, "reads closer than the timeout");
    const unsigned calls = read_calls();
    TEST_ASSERT_UINT32_WITHIN(1U, calls, status().read_timeouts + 1U);
}

static void test_samples_restore_running_and_a_lost_clock_is_seen_again(void)
{
    mic_in_set_expect(1000U);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    WAIT_FOR(status().read_timeouts >= 1U);
    TEST_ASSERT_EQUAL(MIC_IN_WAITING_FOR_CLOCK, status().state);

    set_clock(true);
    WAIT_FOR(status().state == MIC_IN_RUNNING);
    WAIT_FOR(status().samples_total >= 16000U);
    const uint32_t timeouts_while_running = status().read_timeouts;
    mic_in_status_t st;
    mic_in_get_status(&st, false);
    TEST_ASSERT_EQUAL_STRING("RUNNING", mic_in_state_name(st.state));
    TEST_ASSERT_UINT32_WITHIN(20U, 1000U, st.window.est_hz);

    set_clock(false);
    WAIT_FOR(status().state == MIC_IN_WAITING_FOR_CLOCK);
    TEST_ASSERT_GREATER_THAN_UINT32(timeouts_while_running,
                                    status().read_timeouts);
    const uint64_t kept = status().samples_total;

    set_clock(true);
    WAIT_FOR(status().state == MIC_IN_RUNNING);
    WAIT_FOR(status().samples_total > kept);
    mic_in_set_expect(0U);
}

static void test_stop_during_a_pending_read_finishes_within_its_allowance(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    WAIT_FOR(status().read_timeouts >= 1U);
    wait_until_a_read_is_pending();

    const double before = now_ms();
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_stop());
    const double took_nominal_ms = (now_ms() - before) * MOCK_SPEEDUP;

    /* The reader is not interrupted: it comes back when its read times out,
     * well inside the 2 s the stop is prepared to wait. */
    TEST_ASSERT_TRUE_MESSAGE(took_nominal_ms < (double)STOP_ALLOWANCE_MS,
                             "stop took its whole allowance");
    TEST_ASSERT_EQUAL_UINT32(STOP_ALLOWANCE_MS * configTICK_RATE_HZ / 1000U,
                             s_last_binary_wait_ticks);
    TEST_ASSERT_EQUAL(MIC_IN_STOPPED, status().state);
    pthread_mutex_lock(&s_mock);
    TEST_ASSERT_EQUAL_UINT(1U, s_disable_calls);
    TEST_ASSERT_EQUAL_UINT(1U, s_delete_calls);
    TEST_ASSERT_EQUAL_UINT(0U, s_channels_open);
    pthread_mutex_unlock(&s_mock);

    /* Stopped means stopped: no read after the reader has gone. */
    wait_for_reader_to_end();
    const unsigned calls = read_calls();
    sleep_real_ms(3U * EXPECTED_READ_TIMEOUT_MS / MOCK_SPEEDUP);
    TEST_ASSERT_EQUAL_UINT(calls, read_calls());
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_stop());    /* again: nothing to do */
}

static void test_stop_gives_up_after_its_allowance_and_leaves_all_in_place(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    set_read_hangs(true);
    WAIT_FOR(status().read_timeouts >= 1U || read_calls() >= 1U);
    /* Let a read that was already waiting finish, so the next one hangs. */
    sleep_real_ms(2U * EXPECTED_READ_TIMEOUT_MS / MOCK_SPEEDUP);
    wait_until_a_read_is_pending();

    const double before = now_ms();
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, mic_in_stop());
    const double took_nominal_ms = (now_ms() - before) * MOCK_SPEEDUP;
    TEST_ASSERT_TRUE_MESSAGE(took_nominal_ms >= (double)STOP_ALLOWANCE_MS - 10.0,
                             "stop gave up early");
    TEST_ASSERT_TRUE_MESSAGE(took_nominal_ms < 4.0 * STOP_ALLOWANCE_MS,
                             "stop is not bounded");
    TEST_ASSERT_NOT_EQUAL(MIC_IN_STOPPED, status().state);
    pthread_mutex_lock(&s_mock);
    TEST_ASSERT_EQUAL_UINT(0U, s_disable_calls);
    TEST_ASSERT_EQUAL_UINT(0U, s_delete_calls);
    TEST_ASSERT_EQUAL_UINT(1U, s_channels_open);
    pthread_mutex_unlock(&s_mock);

    /* The reader was left running: when the read comes back it carries on,
     * and a second stop succeeds. */
    set_read_hangs(false);
    set_clock(true);
    WAIT_FOR(status().state == MIC_IN_RUNNING);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_stop());
    TEST_ASSERT_EQUAL(MIC_IN_STOPPED, status().state);
}

static void test_restart_begins_with_fresh_counters(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    WAIT_FOR(status().read_timeouts >= 2U);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());   /* already running: no-op */
    pthread_mutex_lock(&s_mock);
    TEST_ASSERT_EQUAL_UINT(1U, s_enable_calls);
    pthread_mutex_unlock(&s_mock);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_stop());
    wait_for_reader_to_end();

    set_clock(true);
    TEST_ASSERT_EQUAL(ESP_OK, mic_in_start());
    WAIT_FOR(status().state == MIC_IN_RUNNING);
    TEST_ASSERT_EQUAL_UINT32(0U, status().read_timeouts);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_driver_is_given_200_ms_whatever_the_tick_rate);
    RUN_TEST(test_no_clock_is_reported_after_a_timeout_and_counted);
    RUN_TEST(test_samples_restore_running_and_a_lost_clock_is_seen_again);
    RUN_TEST(test_stop_during_a_pending_read_finishes_within_its_allowance);
    RUN_TEST(test_stop_gives_up_after_its_allowance_and_leaves_all_in_place);
    RUN_TEST(test_restart_begins_with_fresh_counters);
    return UNITY_END();
}
