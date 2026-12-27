#include "fake_reconnect_sched.h"

#include <stdio.h>
#include <string.h>

#include "esp_bt.h"
#include "bt_reconnect_ops.h"

#define FAKE_MAX_QUEUE 16U
#define FAKE_MAX_CALLS 64U
#define FAKE_LOG_LEN 64U
#define FAKE_MAC_LEN 18U

static struct {
    uint64_t now_ms;
    bool timer_armed;
    uint64_t timer_due_ms;
    uint32_t timer_delay_ms;
    unsigned timer_starts;
    bool timer_fail;
    uint32_t queue[FAKE_MAX_QUEUE];
    size_t queue_len;
    uint32_t last_queued;
    unsigned refuse_dispatches;
    esp_err_t script[FAKE_MAX_CALLS];
    size_t script_len;
    size_t script_idx;
    char opens[FAKE_MAX_CALLS][FAKE_MAC_LEN];
    size_t open_count;
    char closes[FAKE_MAX_CALLS][FAKE_MAC_LEN];
    size_t close_count;
    void (*open_hook)(void);
    unsigned page_calls;
    bool page_short;
    void (*page_hook)(bool short_timeout);
    esp_err_t page_script[FAKE_MAX_CALLS];
    size_t page_script_len;
    size_t page_script_idx;
    void (*expiry_hook)(void);
    void (*refused_hook)(void);
    char log[FAKE_LOG_LEN];
    size_t log_len;
} s_fake;

/* One letter per call into the stack, in the order they were made. */
static void fake_log(char c)
{
    if (s_fake.log_len + 1U < FAKE_LOG_LEN) {
        s_fake.log[s_fake.log_len++] = c;
        s_fake.log[s_fake.log_len] = '\0';
    }
}

static void format_mac(const uint8_t *addr, char out[FAKE_MAC_LEN])
{
    (void)snprintf(out, FAKE_MAC_LEN, "%02X:%02X:%02X:%02X:%02X:%02X",
                   addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
}

static uint64_t fake_now(void)
{
    return s_fake.now_ms;
}

static bool fake_timer_start(uint32_t delay_ms)
{
    if (s_fake.timer_fail) return false;
    s_fake.timer_armed = true;
    s_fake.timer_delay_ms = delay_ms;
    s_fake.timer_due_ms = s_fake.now_ms + delay_ms;
    s_fake.timer_starts++;
    return true;
}

static void fake_timer_stop(void)
{
    s_fake.timer_armed = false;
}

static bool fake_dispatch(uint32_t op_id)
{
    if (s_fake.refuse_dispatches > 0U) {
        s_fake.refuse_dispatches--;
        if (s_fake.refused_hook != NULL) {
            void (*const hook)(void) = s_fake.refused_hook;
            s_fake.refused_hook = NULL;
            hook();
        }
        return false;
    }
    if (s_fake.queue_len >= FAKE_MAX_QUEUE) return false;
    s_fake.queue[s_fake.queue_len++] = op_id;
    s_fake.last_queued = op_id;
    return true;
}

static esp_err_t fake_open(uint8_t *addr)
{
    if (s_fake.open_count < FAKE_MAX_CALLS) {
        format_mac(addr, s_fake.opens[s_fake.open_count]);
    }
    s_fake.open_count++;
    fake_log('O');
    if (s_fake.open_hook != NULL) s_fake.open_hook();
    if (s_fake.script_idx < s_fake.script_len) {
        return s_fake.script[s_fake.script_idx++];
    }
    return (esp_err_t)esp_a2d_source_connect(addr);
}

static esp_err_t fake_close(uint8_t *addr)
{
    if (s_fake.close_count < FAKE_MAX_CALLS) {
        format_mac(addr, s_fake.closes[s_fake.close_count]);
    }
    s_fake.close_count++;
    fake_log('C');
    return (esp_err_t)esp_a2d_source_disconnect(addr);
}

static esp_err_t fake_set_page_timeout(bool short_timeout)
{
    s_fake.page_calls++;
    /* The call is in the stack but has not taken effect yet. */
    if (s_fake.page_hook != NULL) s_fake.page_hook(short_timeout);
    if (s_fake.page_script_idx < s_fake.page_script_len) {
        const esp_err_t result = s_fake.page_script[s_fake.page_script_idx++];
        if (result != ESP_OK) {
            fake_log('x');
            return result;
        }
    }
    s_fake.page_short = short_timeout;
    fake_log(short_timeout ? 's' : 'd');
    return ESP_OK;
}

void fake_reconnect_install(void)
{
    memset(&s_fake, 0, sizeof(s_fake));
    s_fake.now_ms = 1000000U;   /* not zero: ages are subtracted from it */
    const bt_reconnect_ops_t ops = {
        .now_ms = fake_now,
        .timer_start = fake_timer_start,
        .timer_stop = fake_timer_stop,
        .dispatch = fake_dispatch,
        .open = fake_open,
        .close = fake_close,
        .set_page_timeout = fake_set_page_timeout,
    };
    bt_connection_manager_set_reconnect_ops_for_test(&ops);
}

uint64_t fake_reconnect_now_ms(void) { return s_fake.now_ms; }
void fake_reconnect_advance_ms(uint32_t ms) { s_fake.now_ms += ms; }

bool fake_reconnect_timer_armed(void) { return s_fake.timer_armed; }
uint32_t fake_reconnect_timer_delay_ms(void) { return s_fake.timer_delay_ms; }
unsigned fake_reconnect_timer_starts(void) { return s_fake.timer_starts; }

bool fake_reconnect_fire_timer(void)
{
    if (!s_fake.timer_armed) return false;
    s_fake.timer_armed = false;
    if (s_fake.now_ms < s_fake.timer_due_ms) {
        s_fake.now_ms = s_fake.timer_due_ms;
    }
    bt_connection_manager_reconnect_timer_expired();
    return true;
}

void fake_reconnect_fire_timer_spurious(void)
{
    if (s_fake.expiry_hook != NULL) {
        void (*const hook)(void) = s_fake.expiry_hook;
        s_fake.expiry_hook = NULL;
        hook();
    }
    bt_connection_manager_reconnect_timer_expired();
}

void fake_reconnect_fail_timer_starts(bool fail) { s_fake.timer_fail = fail; }

size_t fake_reconnect_queued(void) { return s_fake.queue_len; }

bool fake_reconnect_run_one(void)
{
    if (s_fake.queue_len == 0U) return false;
    const uint32_t op_id = s_fake.queue[0];
    s_fake.queue_len--;
    memmove(&s_fake.queue[0], &s_fake.queue[1],
            s_fake.queue_len * sizeof(s_fake.queue[0]));
    bt_connection_manager_reconnect_work(op_id);
    return true;
}

void fake_reconnect_refuse_dispatches(unsigned n) { s_fake.refuse_dispatches = n; }
uint32_t fake_reconnect_last_queued_op(void) { return s_fake.last_queued; }

unsigned fake_reconnect_settle(void)
{
    unsigned steps = 0U;
    while (steps < 200U &&
           (fake_reconnect_run_one() || fake_reconnect_fire_timer())) {
        steps++;
    }
    return steps;
}

void fake_reconnect_script_opens(const esp_err_t *results, size_t count)
{
    s_fake.script_len = 0U;
    s_fake.script_idx = 0U;
    if (results == NULL) return;
    if (count > FAKE_MAX_CALLS) count = FAKE_MAX_CALLS;
    memcpy(s_fake.script, results, count * sizeof(results[0]));
    s_fake.script_len = count;
}

size_t fake_reconnect_open_count(void) { return s_fake.open_count; }

const char *fake_reconnect_open_mac(size_t index)
{
    return index < s_fake.open_count && index < FAKE_MAX_CALLS
               ? s_fake.opens[index] : "";
}

size_t fake_reconnect_opens_to(const char *mac)
{
    size_t n = 0U;
    for (size_t i = 0U; i < s_fake.open_count && i < FAKE_MAX_CALLS; i++) {
        if (strcmp(s_fake.opens[i], mac) == 0) n++;
    }
    return n;
}

size_t fake_reconnect_close_count(void) { return s_fake.close_count; }

const char *fake_reconnect_close_mac(size_t index)
{
    return index < s_fake.close_count && index < FAKE_MAX_CALLS
               ? s_fake.closes[index] : "";
}

void fake_reconnect_set_open_hook(void (*hook)(void)) { s_fake.open_hook = hook; }
unsigned fake_reconnect_page_timeout_calls(void) { return s_fake.page_calls; }
bool fake_reconnect_page_timeout_is_short(void) { return s_fake.page_short; }

void fake_reconnect_set_page_timeout_hook(void (*hook)(bool short_timeout))
{
    s_fake.page_hook = hook;
}

void fake_reconnect_script_page_timeouts(const esp_err_t *results, size_t count)
{
    s_fake.page_script_len = count < FAKE_MAX_CALLS ? count : FAKE_MAX_CALLS;
    s_fake.page_script_idx = 0U;
    if (s_fake.page_script_len > 0U) {
        memcpy(s_fake.page_script, results,
               s_fake.page_script_len * sizeof(results[0]));
    }
}

const char *fake_reconnect_stack_log(void) { return s_fake.log; }

void fake_reconnect_set_expiry_hook(void (*hook)(void))
{
    s_fake.expiry_hook = hook;
}

void fake_reconnect_set_refused_hook(void (*hook)(void))
{
    s_fake.refused_hook = hook;
}
