#include <string.h>
#include <time.h>
#include <inttypes.h> // Add for PRIu32 macros
#include <stdarg.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "bt_idf_compat.h"
#include "esp_avrc_api.h"
#include "bt_app_core.h"
#include "bt_source.h"
#include "esp_rom_sys.h"
#include "util_safe.h"
#include "platform_timing.h"
#include "nvs_storage.h"
#include <stdatomic.h>
#include "platform_sync.h"
#include "bt_reconnect_ops.h"
#if defined(ESP_PLATFORM) && !defined(UNIT_TEST)
#include "esp_timer.h"
#define BT_RECONNECT_REAL_OPS 1
#else
#define BT_RECONNECT_REAL_OPS 0
#endif

static const char *TAG = "BT_CONNECTION_MGR";

#define safe_memset util_safe_memset
#define safe_memcpy util_safe_memcpy

/* Static variables for connection management */
static bt_connection_state_t s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
static bt_streaming_state_t s_streaming_state = BT_STREAMING_STATE_STOPPED;
static bt_connection_info_t s_connection_info = {0};
static bt_streaming_info_t s_streaming_info = {0};
static esp_a2d_connection_state_t s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
static esp_a2d_audio_state_t s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;

/* ------------------------------------------------------------------------
 * Reconnection
 *
 * When the connected headset is lost the board tries to get it back: up to
 * BT_RECONNECT_MAX_ATTEMPTS opens, with a pause before each. A different
 * device that shows up meanwhile is let in (see "takeover" below).
 *
 * Four tasks touch this: the Bluetooth callback task (A2DP and GAP events),
 * the timer task (a wait ending), the Bluetooth work task (the deferred
 * open) and the command task (an explicit disconnect). All of the state
 * below belongs to s_rc_lock. The lock is never held across a call into the
 * Bluetooth stack: those calls can block on the stack's queue, and the
 * stack's own task takes this lock in its callbacks. Timer and queue calls
 * are made under it; they do not block.
 *
 * Every wait and every open is one "operation" with an identity fixed when
 * it is scheduled: its id, the round it belongs to, its kind and its target.
 * Deferred work only acts if the operation it was queued for is still the
 * current one, in the current round, waiting, and due. Anything else has
 * lost its authority and does nothing; that is what makes an explicit
 * disconnect final.
 * ------------------------------------------------------------------------ */
#define BT_RECONNECT_MAX_ATTEMPTS 5
/* Pause between attempts. While an attempt is paging (about 5 s) the board
 * hardly hears anyone else, so the pause is also the window in which a
 * different headset can get its link in; that takes up to two page-scan
 * intervals (2.56 s), so 2 s was too short. */
#define BT_RECONNECT_DELAY_MS 4000
/* Takeover: a device that connected at the link level while the headset was
 * connected, or while an open to the old headset was in flight. The stack
 * turned its own A2DP connection away, so the board connects to it instead.
 * A turned-away device normally drops its link within seconds; paging it is
 * only worth doing while it is likely still there: while its link is up, or
 * for this long after the link went. */
#define BT_TAKEOVER_WINDOW_MS 30000U
/* The first try can run into the device still clearing away the connection
 * we refused (seen: failure within 160 ms), so it gets a second one. */
#define BT_TAKEOVER_TRIES 2U
#define BT_TAKEOVER_RETRY_DELAY_MS 1500U
/* How soon an expiry whose work could not be queued is delivered again. */
#define BT_RECONNECT_REDELIVER_MS 250U
/* An open that was cancelled (explicit disconnect) is remembered until the
 * stack reports its end, so that a connection it still produces is not
 * taken for a new one. The callbacks carry only the peer's address, so until
 * then no new attempt to the same peer is started either. The stack always
 * ends an open (page timeout 5.12 s, then service search and AVDTP); this
 * bound only keeps a lost report from blocking the peer for good. */
#define BT_CANCELLED_OPEN_MAX_MS 30000U
/* While another device's link is still up, even with no profile on it, the
 * controller refuses to page ("connection limit exceeded") and the open
 * fails at once. Such a link can take 31 s to close (LMP response timeout).
 * An open waits for that, without being counted, but not for ever: a link
 * that is still there after this long is not closing. */
#define BT_OTHER_LINK_WAIT_MS 35000U
#define BT_OTHER_LINK_POLL_MS 500U
/* An incoming link that was accepted and has reported neither success nor
 * failure for this long is no longer waited for. */
#define BT_INCOMING_LINK_MAX_MS 10000U
#define BT_ACL_SLOTS 3U

typedef enum {
    RC_IDLE = 0,     /* no round, or the round is over */
    RC_WAITING,      /* an operation is scheduled; its open is not submitted */
    RC_HELD,         /* scheduled, but a connection is coming in: wait off */
    RC_SUBMITTING,   /* the work task is preparing or inside the open call */
    RC_OPEN,         /* open submitted; its CONNECTED/DISCONNECTED is awaited */
} rc_phase_t;

typedef enum {
    RC_KIND_ORDINARY = 0,   /* the old headset */
    RC_KIND_TAKEOVER,       /* the device that was turned away */
} rc_kind_t;

typedef struct {
    bool valid;
    uint32_t id;
    uint32_t round;
    rc_kind_t kind;
    esp_bd_addr_t addr;
    uint32_t delay_ms;
    uint64_t due_ms;
} rc_op_t;

static struct {
    rc_phase_t phase;
    /* Changes whenever earlier operations lose their authority. */
    uint32_t round;
    /* Changes only on an explicit cancellation (disconnect, stop). */
    uint32_t cancel_seq;
    uint32_t op_seq;
    rc_op_t op;
    uint8_t takeover_tries;       /* opens submitted to the candidate */
    bool cand_valid;
    bool cand_linked;
    bool cand_wanted;             /* connect to it when the open in flight ends */
    esp_bd_addr_t cand_addr;
    uint64_t cand_noted_ms;
    /* The next open to the headset pages for the full time (boot connect:
     * nobody else is waiting to get in yet, and the short page was seen to
     * miss an idle computer that took 3.1 s to answer). */
    bool next_page_full;
    /* Page timeout: what the state wants, and what the stack last accepted.
     * One task at a time talks to the stack about it (page_busy); it keeps
     * going until the two agree or the stack refuses. */
    bool page_short_wanted;
    bool page_short_applied;
    bool page_busy;
    esp_err_t page_last_error;
    uint32_t page_failures;
    /* RC_SUBMITTING and the open call itself has begun. Before that the
     * submission can still be called off without having cost anything. */
    bool in_call;
    /* Bluetooth is down or going down (or never came up properly): events
     * and work are not acted on. */
    bool stopped;
    /* The peer s_a2d_conn_state is about. */
    bool conn_addr_valid;
    esp_bd_addr_t conn_addr;
    /* An open that was cancelled and whose end has not been reported. */
    bool cancelled_valid;
    bool cancelled_close_sent;
    esp_bd_addr_t cancelled_addr;
    uint64_t cancelled_ms;
    /* An explicit connect that waits for the cancelled open to end: the
     * stack takes no second open while one is running. */
    bool pending_valid;
    esp_bd_addr_t pending_addr;
    /* ACL links that are up, from the GAP events. */
    struct {
        bool up;
        esp_bd_addr_t addr;
    } acl[BT_ACL_SLOTS];
    /* This round's wait for another device's link to close. */
    bool link_wait_started;
    bool link_wait_over;
    uint64_t link_wait_ms;
    uint32_t late_events;
} s_rc;

/* Opens submitted to the old headset in this round. */
static uint8_t s_reconnect_attempts = 0;
static bool s_auto_reconnect = true;
static uint32_t s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
static char s_last_connected_addr[(ESP_BD_ADDR_LEN*2)+6] = {0}; // XX:XX:XX:XX:XX:XX format

static platform_mutex_t s_rc_lock;
/* Held from the last check before an open is handed to the stack until that
 * call has returned, and by an explicit disconnect or stop while it takes
 * the authority away. So a disconnect either comes first, and the open is
 * never made, or finds the open already with the stack and closes it. Taken
 * before s_rc_lock, never by a Bluetooth callback. */
static platform_mutex_t s_submit_lock;
/* The operation the timer is armed for and the time its wait ends (low 32
 * bits of the millisecond clock). Written under s_rc_lock with the sequence
 * odd while they change; read by the timer callback, which takes no lock. */
static atomic_uint_least32_t s_armed_seq;
static atomic_uint_least32_t s_armed_op_id;
static atomic_uint_least32_t s_armed_due_lo;
static atomic_uint_least32_t s_undelivered_expiries;
static atomic_uint_least32_t s_lost_expiries;
#ifdef UNIT_TEST
static bool s_test_fail_lock_create;
#endif
static bt_reconnect_ops_t s_ops;

#if CONFIG_BT_MOCK_TESTING
static esp_err_t s_test_reconnect_results[8];
static size_t s_test_reconnect_results_len;
static size_t s_test_reconnect_results_idx;
#endif

/* Callback functions */
static bt_connection_callback_t s_connection_callback = NULL;
static void *s_connection_callback_data = NULL;
static bt_stream_callback_t s_stream_callback = NULL;
static void *s_stream_callback_data = NULL;

/* Function declarations */
static void bt_connection_state_handler(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr);
static void bt_audio_state_handler(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr);
static esp_err_t initiate_connection(esp_bd_addr_t addr);
static void update_connection_state(bt_connection_state_t new_state);
static void update_streaming_state(bt_streaming_state_t new_state);
#ifdef UNIT_TEST
void bt_connection_manager_reset_state_for_test(void);
#endif

static void rc_lock(void)
{
    if (s_rc_lock != NULL) {
        (void)platform_mutex_lock(s_rc_lock, PLATFORM_WAIT_FOREVER);
    }
}

static void rc_unlock(void)
{
    if (s_rc_lock != NULL) (void)platform_mutex_unlock(s_rc_lock);
}

static void submit_lock(void)
{
    if (s_submit_lock != NULL) {
        (void)platform_mutex_lock(s_submit_lock, PLATFORM_WAIT_FOREVER);
    }
}

static void submit_unlock(void)
{
    if (s_submit_lock != NULL) (void)platform_mutex_unlock(s_submit_lock);
}

/* The caller holds s_rc_lock. id 0: nothing is armed. */
static void rc_set_armed_locked(uint32_t op_id, uint64_t due_ms)
{
    atomic_fetch_add(&s_armed_seq, 1U);
    atomic_store(&s_armed_op_id, op_id);
    atomic_store(&s_armed_due_lo, (uint32_t)due_ms);
    atomic_fetch_add(&s_armed_seq, 1U);
}

/* A consistent pair, without the lock. False if it kept changing. */
static bool rc_read_armed(uint32_t *op_id, uint32_t *due_lo)
{
    for (int i = 0; i < 8; i++) {
        const uint32_t before = (uint32_t)atomic_load(&s_armed_seq);
        *op_id = (uint32_t)atomic_load(&s_armed_op_id);
        *due_lo = (uint32_t)atomic_load(&s_armed_due_lo);
        if ((before & 1U) == 0U &&
            before == (uint32_t)atomic_load(&s_armed_seq)) {
            return true;
        }
    }
    return false;
}

/* ---- The outside world: real on the device, replaceable in host tests ---- */

#if BT_RECONNECT_REAL_OPS
/* While the board pages the old headset it cannot be reached by anyone
 * else. A page of 2.56 s, not the stack's 5.12 s, leaves a listening gap in
 * any 5 s stretch, which is how long a headset trying to connect to us keeps
 * paging. But the first 2.56 s of a page use only half of the frequencies,
 * and some headsets listen on the other half: an LG HBS750 answered after 2.8
 * to 3.7 s every time, so short pages never reached it. Tries 1 and 3 are
 * therefore short, 2, 4 and 5 long (rc_page_short()). Units of 0.625 ms. */
#define BT_RECONNECT_PAGE_TIMEOUT 0x1000
#define BT_DEFAULT_PAGE_TIMEOUT   0x2000

/* Created once and never deleted: its callback can be running at any
 * moment, including during shutdown, and it uses nothing but statics. */
static esp_timer_handle_t s_reconnect_timer;

static void real_timer_cb(void *arg)
{
    (void)arg;
    bt_connection_manager_reconnect_timer_expired();
}

static bool real_timer_start(uint32_t delay_ms)
{
    if (s_reconnect_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = real_timer_cb,
            .name = "bt_reconnect",
        };
        if (esp_timer_create(&args, &s_reconnect_timer) != ESP_OK) {
            s_reconnect_timer = NULL;
            return false;
        }
    }
    /* Twice: the callback may re-arm the timer between our stop and start
     * when it could not queue its work. */
    for (int i = 0; i < 2; i++) {
        (void)esp_timer_stop(s_reconnect_timer);
        if (esp_timer_start_once(s_reconnect_timer,
                                 (uint64_t)delay_ms * 1000ULL) == ESP_OK) {
            return true;
        }
    }
    return false;
}

static void real_timer_stop(void)
{
    if (s_reconnect_timer != NULL) (void)esp_timer_stop(s_reconnect_timer);
}

static void real_work(uint16_t event, void *param)
{
    (void)event;
    bt_connection_manager_reconnect_work((uint32_t)(uintptr_t)param);
}

static bool real_dispatch(uint32_t op_id)
{
    return bt_app_work_post_token(real_work, 0, (uintptr_t)op_id);
}

static esp_err_t real_set_page_timeout(bool short_timeout)
{
    return esp_bt_gap_set_page_timeout(short_timeout
                                           ? BT_RECONNECT_PAGE_TIMEOUT
                                           : BT_DEFAULT_PAGE_TIMEOUT);
}
#endif /* BT_RECONNECT_REAL_OPS */

static uint64_t ops_now_ms(void)
{
    return s_ops.now_ms != NULL ? s_ops.now_ms() : platform_get_time_ms();
}

static bool ops_timer_start(uint32_t delay_ms)
{
    if (s_ops.timer_start != NULL) return s_ops.timer_start(delay_ms);
#if BT_RECONNECT_REAL_OPS
    return real_timer_start(delay_ms);
#else
    (void)delay_ms;
    return false;   /* no timer in a host build unless the test brings one */
#endif
}

static void ops_timer_stop(void)
{
    if (s_ops.timer_stop != NULL) {
        s_ops.timer_stop();
        return;
    }
#if BT_RECONNECT_REAL_OPS
    real_timer_stop();
#endif
}

static bool ops_dispatch(uint32_t op_id)
{
    if (s_ops.dispatch != NULL) return s_ops.dispatch(op_id);
#if BT_RECONNECT_REAL_OPS
    return real_dispatch(op_id);
#else
    (void)op_id;
    return false;
#endif
}

static esp_err_t ops_open(esp_bd_addr_t addr)
{
    return s_ops.open != NULL ? s_ops.open(addr)
                              : (esp_err_t)esp_a2d_source_connect(addr);
}

static esp_err_t ops_close(esp_bd_addr_t addr)
{
    return s_ops.close != NULL ? s_ops.close(addr)
                               : (esp_err_t)esp_a2d_source_disconnect(addr);
}

static esp_err_t ops_set_page_timeout(bool short_timeout)
{
    if (s_ops.set_page_timeout != NULL) {
        return s_ops.set_page_timeout(short_timeout);
    }
#if BT_RECONNECT_REAL_OPS
    return real_set_page_timeout(short_timeout);
#else
    (void)short_timeout;
    return ESP_OK;
#endif
}

/* Bring the stack's page timeout in line with what the state wants. Called
 * without the lock, after any change, from any task. Only one of them talks
 * to the stack at a time and it does not stop while the wish differs from
 * what the stack last accepted, so two settings can never overtake each
 * other and the last one the stack sees is the latest wish. A caller that
 * finds another one at work leaves it to that one. "Applied" changes only
 * when the stack has accepted a setting; a refusal is kept and reported, and
 * the next call here tries again. */
static void rc_sync_page_timeout(void)
{
    rc_lock();
    if (s_rc.page_busy) {
        rc_unlock();
        return;
    }
    s_rc.page_busy = true;
    for (int i = 0; i < 4; i++) {
        const bool want = s_rc.page_short_wanted;
        if (want == s_rc.page_short_applied) break;
        rc_unlock();

        const esp_err_t err = ops_set_page_timeout(want);

        rc_lock();
        if (err != ESP_OK) {
            s_rc.page_last_error = err;
            if (s_rc.page_failures != UINT32_MAX) s_rc.page_failures++;
            ESP_LOGE(TAG, "Page timeout (%s) not accepted: error 0x%x",
                     want ? "short" : "default", (unsigned)err);
            break;
        }
        s_rc.page_last_error = ESP_OK;
        s_rc.page_short_applied = want;
    }
    s_rc.page_busy = false;
    rc_unlock();
}

/* ---- State transitions. The caller holds the lock. ---- */

static bool rc_target_locked(esp_bd_addr_t out)
{
    return s_last_connected_addr[0] != '\0' &&
           util_parse_mac(s_last_connected_addr, out);
}

static bool rc_candidate_fresh_locked(void)
{
    return s_rc.cand_valid &&
           (s_rc.cand_linked ||
            ops_now_ms() - s_rc.cand_noted_ms <= BT_TAKEOVER_WINDOW_MS);
}

static void rc_forget_candidate_locked(void)
{
    s_rc.cand_valid = false;
    s_rc.cand_linked = false;
    s_rc.cand_wanted = false;
    s_rc.takeover_tries = 0;
}

static void rc_note_candidate_locked(const uint8_t bda[6], bool wanted)
{
    memcpy(s_rc.cand_addr, bda, sizeof(s_rc.cand_addr));
    s_rc.cand_valid = true;
    s_rc.cand_linked = true;
    s_rc.cand_wanted = wanted;
    s_rc.cand_noted_ms = ops_now_ms();
    s_rc.takeover_tries = 0;
}

/* The round is over: nothing scheduled, nothing owed. The attempt count is
 * kept for reporting. */
static void rc_end_round_locked(void)
{
    ops_timer_stop();
    rc_set_armed_locked(0U, 0U);
    s_rc.op.valid = false;
    s_rc.phase = RC_IDLE;
    s_rc.in_call = false;
    s_rc.page_short_wanted = false;
}

/* Remember an open that was cancelled until its end is reported. */
static void rc_note_cancelled_locked(const uint8_t bda[6], bool close_sent)
{
    memcpy(s_rc.cancelled_addr, bda, sizeof(s_rc.cancelled_addr));
    s_rc.cancelled_valid = true;
    s_rc.cancelled_close_sent = close_sent;
    s_rc.cancelled_ms = ops_now_ms();
    /* As far as this module goes, that connection is over: nothing more
     * will be taken from its events. */
    if (s_rc.conn_addr_valid &&
        memcmp(bda, s_rc.conn_addr, sizeof(s_rc.conn_addr)) == 0 &&
        s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTING) {
        s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
        s_rc.conn_addr_valid = false;
    }
    if (s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        update_connection_state(BT_CONNECTION_STATE_DISCONNECTED);
    }
}

static bool rc_is_cancelled_locked(const uint8_t bda[6])
{
    if (!s_rc.cancelled_valid) return false;
    if (ops_now_ms() - s_rc.cancelled_ms > BT_CANCELLED_OPEN_MAX_MS) {
        s_rc.cancelled_valid = false;
        return false;
    }
    return bda != NULL &&
           memcmp(bda, s_rc.cancelled_addr, sizeof(s_rc.cancelled_addr)) == 0;
}

static void rc_note_acl_locked(const uint8_t bda[6], bool up)
{
    size_t slot = BT_ACL_SLOTS;
    for (size_t i = 0; i < BT_ACL_SLOTS; i++) {
        if (s_rc.acl[i].up &&
            memcmp(bda, s_rc.acl[i].addr, sizeof(s_rc.acl[i].addr)) == 0) {
            s_rc.acl[i].up = up;
            return;
        }
        if (!s_rc.acl[i].up) slot = i;
    }
    if (!up || slot == BT_ACL_SLOTS) return;
    s_rc.acl[slot].up = true;
    memcpy(s_rc.acl[slot].addr, bda, sizeof(s_rc.acl[slot].addr));
}

static bool rc_other_link_up_locked(const uint8_t bda[6])
{
    for (size_t i = 0; i < BT_ACL_SLOTS; i++) {
        if (s_rc.acl[i].up &&
            memcmp(bda, s_rc.acl[i].addr, sizeof(s_rc.acl[i].addr)) != 0) {
            return true;
        }
    }
    return false;
}

static void rc_reset_link_wait_locked(void)
{
    s_rc.link_wait_started = false;
    s_rc.link_wait_over = false;
}

/* The incoming link that is being set up: accepted, not up yet. Its own
 * atomics, as it is noted from the stack's task, which must not wait for the
 * lock. The address is 0 when there is none. */
static _Atomic uint64_t s_incoming_addr;
static _Atomic uint32_t s_incoming_ms;

static uint64_t incoming_key(const uint8_t bda[6])
{
    uint64_t v = 1U;   /* never 0 */
    for (size_t i = 0; i < 6U; i++) v = (v << 8) | bda[i];
    return v;
}

void bt_connection_manager_note_incoming_link(const uint8_t bda[6],
                                              bool setting_up)
{
    if (bda == NULL) return;
    uint64_t key = incoming_key(bda);
    if (setting_up) {
        atomic_store(&s_incoming_ms, (uint32_t)ops_now_ms());
        atomic_store(&s_incoming_addr, key);
    } else {
        (void)atomic_compare_exchange_strong(&s_incoming_addr, &key, 0U);
    }
}

static bool incoming_link_setting_up(void)
{
    return atomic_load(&s_incoming_addr) != 0U &&
           (uint32_t)ops_now_ms() - atomic_load(&s_incoming_ms) <
               BT_INCOMING_LINK_MAX_MS;
}

/* True: the open to addr has to wait for another device's link. */
static bool rc_wait_for_other_link_locked(const uint8_t addr[6])
{
    /* A page now would be refused, and it would break the link that is being
     * set up: the device connecting to us would not get in. */
    if (incoming_link_setting_up()) {
        ESP_LOGI(TAG, "A device is connecting to us: this attempt waits");
        return true;
    }
    if (s_rc.link_wait_over || !rc_other_link_up_locked(addr)) return false;
    const uint64_t now = ops_now_ms();
    if (!s_rc.link_wait_started) {
        s_rc.link_wait_started = true;
        s_rc.link_wait_ms = now;
        ESP_LOGI(TAG, "Waiting for another device's link to close");
    }
    if (now - s_rc.link_wait_ms < BT_OTHER_LINK_WAIT_MS) return true;
    ESP_LOGW(TAG, "Another device's link did not close: connecting anyway");
    s_rc.link_wait_over = true;
    return false;
}

/* The page length of a round's next try, after done earlier ones. */
static bool rc_page_short(uint8_t done)
{
    return done == 0U || done == 2U;
}

/* Everything scheduled or submitted so far loses its authority. */
static void rc_invalidate_locked(void)
{
    rc_reset_link_wait_locked();
    s_rc.round++;
    rc_end_round_locked();
    rc_forget_candidate_locked();
    s_rc.next_page_full = false;
    s_rc.pending_valid = false;
}

#if defined(UNIT_TEST) || CONFIG_BT_MOCK_TESTING
static void rc_reset_reconnect_for_test(void)
{
    safe_memset(&s_rc, sizeof(s_rc), 0, sizeof(s_rc));
    rc_set_armed_locked(0U, 0U);
    atomic_store(&s_undelivered_expiries, 0U);
    atomic_store(&s_lost_expiries, 0U);
    atomic_store(&s_incoming_addr, 0U);
    s_reconnect_attempts = 0;
}
#endif

/* Schedule the next operation. With no delay its work is queued at once;
 * otherwise the timer does that when the wait ends. Returns false if neither
 * could be arranged, in which case the round is over. */
static bool rc_schedule_locked(rc_kind_t kind, const esp_bd_addr_t addr,
                               uint32_t delay_ms)
{
    ops_timer_stop();
    if (++s_rc.op_seq == 0U) s_rc.op_seq = 1U;
    s_rc.op.valid = true;
    s_rc.op.id = s_rc.op_seq;
    s_rc.op.round = s_rc.round;
    s_rc.op.kind = kind;
    memcpy(s_rc.op.addr, addr, sizeof(s_rc.op.addr));
    s_rc.op.delay_ms = delay_ms;
    s_rc.op.due_ms = ops_now_ms() + delay_ms;
    s_rc.phase = RC_WAITING;
    s_rc.in_call = false;
    rc_set_armed_locked(s_rc.op.id, s_rc.op.due_ms);

    if (delay_ms == 0U && ops_dispatch(s_rc.op.id)) return true;
    if (ops_timer_start(delay_ms != 0U ? delay_ms
                                       : BT_RECONNECT_REDELIVER_MS)) {
        return true;
    }
    ESP_LOGE(TAG, "Could not schedule the next connection attempt");
    rc_end_round_locked();
    update_connection_state(BT_CONNECTION_STATE_FAILED);
    return false;
}

/* An open of the given kind has ended without a connection (or, for a fresh
 * round, none has been made yet): decide what comes next. One decision per
 * ended open; nothing here blocks or recurses. */
static void rc_next_locked(rc_kind_t ended_kind)
{
    esp_bd_addr_t target;
    s_rc.op.valid = false;
    s_rc.phase = RC_IDLE;
    if (!s_auto_reconnect || !rc_target_locked(target)) {
        rc_end_round_locked();
        return;
    }

    if (ended_kind == RC_KIND_TAKEOVER) {
        if (s_rc.takeover_tries < BT_TAKEOVER_TRIES &&
            rc_candidate_fresh_locked()) {
            (void)rc_schedule_locked(RC_KIND_TAKEOVER, s_rc.cand_addr,
                                     BT_TAKEOVER_RETRY_DELAY_MS);
            return;
        }
        /* The round for the headset carries on where it stopped. */
        rc_forget_candidate_locked();
    } else if (s_rc.cand_valid && s_rc.cand_wanted) {
        if (rc_candidate_fresh_locked()) {
            ESP_LOGI(TAG, "Connecting to the device that was turned away earlier");
            s_rc.cand_wanted = false;
            s_rc.takeover_tries = 0;
            s_rc.page_short_wanted = false;
            (void)rc_schedule_locked(RC_KIND_TAKEOVER, s_rc.cand_addr, 0U);
            return;
        }
        rc_forget_candidate_locked();
    }

    if (s_reconnect_attempts >= BT_RECONNECT_MAX_ATTEMPTS) {
        ESP_LOGI(TAG, "Max reconnection attempts reached");  // NOLINT(bugprone-branch-clone)
        rc_end_round_locked();
        return;
    }
    ESP_LOGI(TAG, "Attempting reconnection (%d/%d) to %s",  // NOLINT(bugprone-branch-clone)
             s_reconnect_attempts + 1, BT_RECONNECT_MAX_ATTEMPTS, s_last_connected_addr);
    (void)rc_schedule_locked(RC_KIND_ORDINARY, target, s_reconnect_delay_ms);
}

/* Connect to addr with a fresh round: up to BT_RECONNECT_MAX_ATTEMPTS opens,
 * the first at once and with the full page time. False if it could not be
 * scheduled. */
static bool rc_start_round_locked(const esp_bd_addr_t addr)
{
    util_format_mac(addr, s_last_connected_addr, sizeof(s_last_connected_addr));
    s_rc.round++;
    rc_end_round_locked();
    rc_forget_candidate_locked();
    s_rc.pending_valid = false;
    s_reconnect_attempts = 0;
    rc_reset_link_wait_locked();
    s_rc.next_page_full = true;
    if (s_a2d_conn_state != ESP_A2D_CONNECTION_STATE_CONNECTING) {
        return rc_schedule_locked(RC_KIND_ORDINARY, addr, 0U);
    }
    /* A connection is already coming in. The first open waits for its
     * outcome, like any attempt that is overtaken by one. */
    if (++s_rc.op_seq == 0U) s_rc.op_seq = 1U;
    s_rc.op.valid = true;
    s_rc.op.id = s_rc.op_seq;
    s_rc.op.round = s_rc.round;
    s_rc.op.kind = RC_KIND_ORDINARY;
    memcpy(s_rc.op.addr, addr, sizeof(s_rc.op.addr));
    s_rc.op.delay_ms = s_reconnect_delay_ms;
    s_rc.op.due_ms = ops_now_ms();
    s_rc.phase = RC_HELD;
    return true;
}

/* ---- Entry points ---- */

void bt_connection_manager_reconnect_timer_expired(void)
{
    uint32_t op_id = 0U;
    uint32_t due_lo = 0U;
    uint32_t delay_ms = BT_RECONNECT_REDELIVER_MS;
    const bool read_ok = rc_read_armed(&op_id, &due_lo);
    if (read_ok) {
        if (op_id == 0U) return;
        /* An expiry belongs to the wait that was armed for it. One that was
         * already on its way when a later operation was armed finds that
         * operation's name here, but not its time: it is not that
         * operation's expiry and may not act for it. All it does is make
         * sure the later wait still has its timer. */
        const int32_t early_ms = (int32_t)(due_lo - (uint32_t)ops_now_ms());
        if (early_ms > 0) {
            delay_ms = (uint32_t)early_ms;
        } else {
            if (ops_dispatch(op_id)) return;
            /* The work queue is full. Nothing is lost: say so and deliver
             * again shortly. The work itself decides whether it still
             * applies. */
            atomic_fetch_add(&s_undelivered_expiries, 1U);
            ESP_LOGW(TAG, "Reconnect work could not be queued; retrying in %u ms",
                     (unsigned)BT_RECONNECT_REDELIVER_MS);
        }
    }

    /* Arm again, but only for work that is still wanted, and never once
     * Bluetooth is going down. Under the lock, so that a stop or a new
     * operation cannot slip in between the check and the timer call. */
    rc_lock();
    if (s_rc.stopped || !s_rc.op.valid || s_rc.phase != RC_WAITING ||
        (read_ok && s_rc.op.id != op_id)) {
        rc_unlock();
        return;
    }
    if (!ops_timer_start(delay_ms)) {
        /* Neither queued nor re-armed: the round cannot go on. End it where
         * it can be seen, so that a later connect starts cleanly. */
        atomic_fetch_add(&s_lost_expiries, 1U);
        ESP_LOGE(TAG, "Reconnect work lost: the timer could not be re-armed");
        rc_end_round_locked();
        update_connection_state(BT_CONNECTION_STATE_FAILED);
        rc_unlock();
        rc_sync_page_timeout();
        return;
    }
    rc_unlock();
}

void bt_connection_manager_reconnect_work(uint32_t op_id)
{
    rc_lock();
    if (s_rc.stopped || !s_rc.op.valid || s_rc.op.id != op_id ||
        s_rc.op.round != s_rc.round || s_rc.phase != RC_WAITING) {
        rc_unlock();
        return;   /* cancelled, superseded, held or already running */
    }
    const uint64_t now = ops_now_ms();
    if (now < s_rc.op.due_ms) {
        /* An expiry from an earlier wait reached us under this operation's
         * name. Its own wait is not over: keep waiting for what is left. */
        (void)ops_timer_start((uint32_t)(s_rc.op.due_ms - now));
        rc_unlock();
        return;
    }
    esp_bd_addr_t target;
    const bool target_ok = rc_target_locked(target);
    if (!s_auto_reconnect || !target_ok ||
        s_a2d_conn_state != ESP_A2D_CONNECTION_STATE_DISCONNECTED ||
        (s_rc.op.kind == RC_KIND_ORDINARY &&
         memcmp(target, s_rc.op.addr, sizeof(target)) != 0)) {
        /* Anything that happened during the wait wins. */
        rc_end_round_locked();
        rc_unlock();
        rc_sync_page_timeout();
        return;
    }
    if (s_rc.op.kind == RC_KIND_TAKEOVER && !rc_candidate_fresh_locked()) {
        /* The turned-away device left during the wait: back to the headset,
         * without a submission. */
        s_rc.takeover_tries = BT_TAKEOVER_TRIES;
        rc_next_locked(RC_KIND_TAKEOVER);
        rc_unlock();
        rc_sync_page_timeout();
        return;
    }

    if (rc_wait_for_other_link_locked(s_rc.op.addr)) {
        /* The same operation, a little later. */
        s_rc.op.due_ms = now + BT_OTHER_LINK_POLL_MS;
        rc_set_armed_locked(s_rc.op.id, s_rc.op.due_ms);
        if (!ops_timer_start(BT_OTHER_LINK_POLL_MS)) {
            ESP_LOGE(TAG, "Could not schedule the next connection attempt");
            rc_end_round_locked();
            update_connection_state(BT_CONNECTION_STATE_FAILED);
        }
        rc_unlock();
        rc_sync_page_timeout();
        return;
    }

    /* Preparation: the page timeout this open wants. Nothing is counted
     * yet; until the open is handed over below, a disconnect, a stop or a
     * connection coming in can still call it off at no cost. */
    const rc_kind_t kind = s_rc.op.kind;
    const uint32_t round = s_rc.round;
    const uint32_t cancel_seq = s_rc.cancel_seq;
    esp_bd_addr_t addr;
    memcpy(addr, s_rc.op.addr, sizeof(addr));
    ops_timer_stop();
    rc_set_armed_locked(0U, 0U);
    s_rc.phase = RC_SUBMITTING;
    s_rc.in_call = false;
    s_rc.page_short_wanted =
        kind == RC_KIND_ORDINARY && !s_rc.next_page_full &&
        rc_page_short(s_reconnect_attempts);
    rc_unlock();

    rc_sync_page_timeout();

    /* The last check and the call into the stack are one step as far as a
     * disconnect is concerned (see s_submit_lock). */
    submit_lock();
    rc_lock();
    if (s_rc.stopped || s_rc.cancel_seq != cancel_seq ||
        s_rc.round != round || s_rc.phase != RC_SUBMITTING ||
        !s_rc.op.valid || s_rc.op.id != op_id) {
        /* Called off during the preparation. Whoever did it has arranged
         * what follows; the page timeout goes back to what is wanted now. */
        rc_unlock();
        submit_unlock();
        rc_sync_page_timeout();
        return;
    }
    /* This is a submission: count it now, whatever the stack answers. */
    if (kind == RC_KIND_ORDINARY) {
        s_reconnect_attempts++;
        s_rc.next_page_full = false;
    } else {
        s_rc.takeover_tries++;
    }
    s_rc.in_call = true;
    rc_unlock();

    const esp_err_t err = initiate_connection(addr);

    bool notify = false;
    bt_connection_info_t info;
    rc_lock();
    s_rc.in_call = false;
    if (s_rc.cancel_seq != cancel_seq) {
        /* Bluetooth was restarted under the open (a disconnect waits for
         * this call to return): it must not outlive that. */
        rc_unlock();
        if (err == ESP_OK) (void)ops_close(addr);
        submit_unlock();
        return;
    }
    if (s_rc.round != round || s_rc.phase != RC_SUBMITTING) {
        rc_unlock();
        submit_unlock();
        return;   /* its outcome has already been dealt with */
    }
    if (err == ESP_OK) {
        s_rc.phase = RC_OPEN;
        update_connection_state(BT_CONNECTION_STATE_CONNECTING);
    } else {
        ESP_LOGE(TAG, "Failed to initiate %s",  // NOLINT(bugprone-branch-clone)
                 kind == RC_KIND_ORDINARY ? "reconnection"
                                          : "the connection to the waiting device");
        /* No DISCONNECTED will come for an open that was never accepted:
         * this is its end. */
        update_connection_state(BT_CONNECTION_STATE_FAILED);
        rc_next_locked(kind);
    }
    notify = s_connection_callback != NULL;
    safe_memcpy(&info, sizeof(info), &s_connection_info, sizeof(bt_connection_info_t));
    const bt_connection_callback_t callback = s_connection_callback;
    void *const callback_data = s_connection_callback_data;
    rc_unlock();
    submit_unlock();

    rc_sync_page_timeout();
    if (notify) callback(&info, callback_data);
}

/*
 * A2DP connection state callback
 */
static void bt_connection_state_handler(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr)
{
    ESP_LOGI(TAG, "Connection state changed: %d", state);  // NOLINT(bugprone-branch-clone)
    char addr_str[sizeof(s_last_connected_addr)] = {0};
    bool persist_mac = false;

    rc_lock();
    if (s_rc.stopped) {
        /* Bluetooth is going down: whatever still arrives is not acted on. */
        if (s_rc.late_events != UINT32_MAX) s_rc.late_events++;
        rc_unlock();
        return;
    }
    if (rc_is_cancelled_locked(bd_addr)) {
        /* The rest of an open that was cancelled. Its end is the only thing
         * of interest: it frees the peer for a new attempt. Nothing else is
         * taken from it; a connection it still produced is not a success
         * (bt_connection_manager_late_connected() keeps it from the rest of
         * the firmware) and its end starts no round. */
        if (s_rc.late_events != UINT32_MAX) s_rc.late_events++;
        if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            s_rc.cancelled_valid = false;
            if (s_rc.pending_valid) {
                /* The stack is free for the connect that was asked for. */
                esp_bd_addr_t addr;
                memcpy(addr, s_rc.pending_addr, sizeof(addr));
                (void)rc_start_round_locked(addr);
            }
        }
        rc_unlock();
        /* A page timeout the stack refused to restore gets another try. */
        rc_sync_page_timeout();
        return;
    }
    const esp_a2d_connection_state_t previous_state = s_a2d_conn_state;
    s_a2d_conn_state = state;
    if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        s_rc.conn_addr_valid = false;
    } else {
        memcpy(s_rc.conn_addr, bd_addr, sizeof(s_rc.conn_addr));
        s_rc.conn_addr_valid = true;
    }

    switch (state) {
        case ESP_A2D_CONNECTION_STATE_DISCONNECTED:
            ESP_LOGI(TAG, "Device disconnected");  // NOLINT(bugprone-branch-clone)
            update_connection_state(BT_CONNECTION_STATE_DISCONNECTED);

            if (!s_auto_reconnect || s_last_connected_addr[0] == '\0') {
                /* Nothing to get back, for instance after an explicit
                 * disconnect: an open that was in flight ends here. */
                if (s_rc.phase != RC_IDLE) rc_end_round_locked();
                break;
            }
            if (previous_state == ESP_A2D_CONNECTION_STATE_CONNECTED ||
                previous_state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
                /* The loss of a connection that was up, and only that,
                 * starts a fresh round. A device that linked up while the
                 * headset still counted as connected goes first. */
                s_rc.round++;
                rc_end_round_locked();
                s_reconnect_attempts = 0;
                rc_reset_link_wait_locked();
                s_rc.takeover_tries = 0;
                if (s_rc.cand_valid) s_rc.cand_wanted = true;
                update_connection_state(BT_CONNECTION_STATE_DISCONNECTED);
                rc_next_locked(RC_KIND_ORDINARY);
            } else if (s_rc.phase == RC_OPEN ||
                       (s_rc.phase == RC_SUBMITTING && s_rc.in_call)) {
                /* The end of our own open. Its submission was counted when
                 * it was made, so this decides only what follows. (While an
                 * open is still being prepared nothing of ours is with the
                 * stack: an end reported then is not this operation's.) */
                rc_next_locked(s_rc.op.kind);
            } else if (s_rc.phase == RC_HELD) {
                /* The connection that interrupted the wait came to nothing:
                 * the same operation waits again. Nothing was submitted, so
                 * nothing is counted. */
                const rc_kind_t kind = s_rc.op.kind;
                const uint32_t delay_ms = s_rc.op.delay_ms;
                esp_bd_addr_t addr;
                memcpy(addr, s_rc.op.addr, sizeof(addr));
                (void)rc_schedule_locked(kind, addr, delay_ms);
            }
            break;

        case ESP_A2D_CONNECTION_STATE_CONNECTING:
            ESP_LOGI(TAG, "Connecting to device");  // NOLINT(bugprone-branch-clone)
            /* A connection is on its way, ours or a peer's: an operation
             * that is still waiting, or still preparing its open, must not
             * start another one on top. (An open that is already with the
             * stack reports CONNECTING too; that is not a second one.) */
            if (s_rc.phase == RC_WAITING ||
                (s_rc.phase == RC_SUBMITTING && !s_rc.in_call)) {
                ops_timer_stop();
                rc_set_armed_locked(0U, 0U);
                s_rc.phase = RC_HELD;
            }
            if (s_rc.cand_valid &&
                memcmp(bd_addr, s_rc.cand_addr, sizeof(s_rc.cand_addr)) == 0 &&
                !((s_rc.phase == RC_OPEN || s_rc.phase == RC_SUBMITTING) &&
                  s_rc.op.kind == RC_KIND_TAKEOVER)) {
                rc_forget_candidate_locked(); /* it got through by itself */
            }
            update_connection_state(BT_CONNECTION_STATE_CONNECTING);
            break;

        case ESP_A2D_CONNECTION_STATE_CONNECTED:
            ESP_LOGI(TAG, "Connected to device");  // NOLINT(bugprone-branch-clone)
            rc_invalidate_locked();
            util_format_mac(bd_addr, addr_str, sizeof(addr_str));
            safe_memset(s_last_connected_addr, sizeof(s_last_connected_addr), 0, sizeof(s_last_connected_addr));
            safe_memcpy(s_last_connected_addr, sizeof(s_last_connected_addr), addr_str, strlen(addr_str));
            safe_memset(s_connection_info.addr, sizeof(s_connection_info.addr), 0, sizeof(s_connection_info.addr));
            safe_memcpy(s_connection_info.addr, sizeof(s_connection_info.addr), addr_str, strlen(addr_str));
            s_connection_info.connect_time = (uint32_t)time(NULL);
            s_reconnect_attempts = 0;
            update_connection_state(BT_CONNECTION_STATE_CONNECTED);
            persist_mac = true;
            break;

        case ESP_A2D_CONNECTION_STATE_DISCONNECTING:
            ESP_LOGI(TAG, "Disconnecting from device");  // NOLINT(bugprone-branch-clone)
            update_connection_state(BT_CONNECTION_STATE_DISCONNECTING);
            break;

        default:
            ESP_LOGW(TAG, "Unhandled A2DP connection state: %d", state);  // NOLINT(bugprone-branch-clone)
            break;
    }

    bt_connection_info_t info;
    safe_memcpy(&info, sizeof(info), &s_connection_info, sizeof(bt_connection_info_t));
    const bt_connection_callback_t callback = s_connection_callback;
    void *const callback_data = s_connection_callback_data;
    rc_unlock();

    rc_sync_page_timeout();
    if (persist_mac) {
        /* Persist last-connected MAC to NVS for auto-reconnect on next boot */
        esp_err_t nvs_err = nvs_storage_set_last_connected_mac(addr_str);
        if (nvs_err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to persist last-connected MAC to NVS: %d", nvs_err);  // NOLINT(bugprone-branch-clone)
        }
    }

    /* Notify application via callback */
    if (callback) {
        callback(&info, callback_data);
    }
}

/* 
 * A2DP audio state callback
 */
static void bt_audio_state_handler(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr)
{
    ESP_LOGI(TAG, "Audio state changed: %d", state);  // NOLINT(bugprone-branch-clone)
    s_a2d_audio_state = state;
    
    switch (state) {
#if ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND != ESP_A2D_AUDIO_STATE_STOPPED
        case ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND:
            // Remote pause without full stop; keep connection but mark paused
            s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
            update_streaming_state(BT_STREAMING_STATE_PAUSED);
            ESP_LOGI(TAG, "Audio streaming suspended by remote");
            break;
#endif

        case ESP_A2D_AUDIO_STATE_STOPPED: {
            /* When the enum values are identical we still want the
             * REMOTE_SUSPEND behavior. Treat STOPPED as a suspend if we
             * were streaming or if the enum equals REMOTE_SUSPEND. */
            bool remote_suspend = (state == ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND) ||
                                  (s_streaming_state == BT_STREAMING_STATE_STREAMING) ||
                                  (s_streaming_state == BT_STREAMING_STATE_STARTING);
            if (remote_suspend) {
                s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
                update_streaming_state(BT_STREAMING_STATE_PAUSED);
                ESP_LOGI(TAG, "Audio streaming suspended by remote");  // NOLINT(bugprone-branch-clone)
            } else {
                update_streaming_state(BT_STREAMING_STATE_STOPPED);
                ESP_LOGI(TAG, "Audio streaming stopped");  // NOLINT(bugprone-branch-clone)
            }
            break;
        }
            
        case ESP_A2D_AUDIO_STATE_STARTED:
            // When we first get started state, consider it as "starting"
            if (s_streaming_state != BT_STREAMING_STATE_STREAMING) {
                update_streaming_state(BT_STREAMING_STATE_STARTING);
                ESP_LOGI(TAG, "Audio streaming starting");  // NOLINT(bugprone-branch-clone)
                
                // After a short delay, transition to streaming state
                // In a real implementation, this would typically be handled by data flow
                platform_delay_ms(100);
                update_streaming_state(BT_STREAMING_STATE_STREAMING);
                ESP_LOGI(TAG, "Audio streaming started");  // NOLINT(bugprone-branch-clone)
            } else {
                ESP_LOGI(TAG, "Audio streaming continues");  // NOLINT(bugprone-branch-clone)
            }
            break;
            
        default:
            ESP_LOGW(TAG, "Unhandled A2DP audio state: %d", state);  // NOLINT(bugprone-branch-clone)
            break;
    }
    
    /* Notify application via callback */
    if (s_stream_callback) {
        s_stream_callback(s_streaming_state == BT_STREAMING_STATE_STREAMING, 
                         &s_streaming_info, s_stream_callback_data);
    }
}

/*
 * Update connection state and connection info
 */
static void update_connection_state(bt_connection_state_t new_state)
{
    s_connection_state = new_state;
    
    /* Update connected flag based on state */
    s_connection_info.connected = (new_state == BT_CONNECTION_STATE_CONNECTED);
    s_connection_info.state = new_state;
    
    /* Reset streaming state if disconnected */
    if (new_state == BT_CONNECTION_STATE_DISCONNECTED) {
        update_streaming_state(BT_STREAMING_STATE_STOPPED);
    }
    
    /* Update retry count */
    s_connection_info.retry_count = s_reconnect_attempts;
}

/*
 * Update streaming state and streaming info
 */
static void update_streaming_state(bt_streaming_state_t new_state)
{
    s_streaming_state = new_state;
    s_streaming_info.state = new_state;
    
    /* Update paused flag */
    s_streaming_info.paused = (new_state == BT_STREAMING_STATE_PAUSED);

    /* Reset streaming stats if stopped (CODE_REVIEW5 Task 3.1) */
    if (new_state == BT_STREAMING_STATE_STOPPED) {
        s_streaming_info.bytes_sent = 0;
        s_streaming_info.bytes_requested = 0;
        s_streaming_info.bytes_produced = 0;
        s_streaming_info.bytes_silence = 0;
        s_streaming_info.packets_sent = 0;
        s_streaming_info.packet_errors = 0;
        s_streaming_info.stream_duration = 0;
        /* CODE_REVIEW5 Task 3.2 */
        s_streaming_info.underrun_count = 0;
        s_streaming_info.total_callbacks = 0;
    }
}

/**
 * Public functions
 */

esp_err_t bt_register_connection_callback(bt_connection_callback_t callback, void* user_data)
{
    s_connection_callback = callback;
    s_connection_callback_data = user_data;
    return ESP_OK;
}

esp_err_t bt_register_streaming_callback(bt_stream_callback_t callback, void* user_data)
{
    s_stream_callback = callback;
    s_stream_callback_data = user_data;
    return ESP_OK;
}

bt_connection_state_t bt_get_connection_state_detailed(void)
{
    return s_connection_state;
}

int bt_get_connection_state(void)
{
    return (s_connection_state == BT_CONNECTION_STATE_CONNECTED) ? 1 : 0;
}

bt_streaming_state_t bt_get_streaming_state(void)
{
    return s_streaming_state;
}

int bt_get_streaming_state_int(void)
{
    return (s_streaming_state == BT_STREAMING_STATE_STREAMING) ? 1 : 0;
}

esp_err_t bt_get_connection_info(bt_connection_info_t* info)
{
    if (info == NULL) {
        return ESP_FAIL;
    }
    
    rc_lock();
    safe_memcpy(info, sizeof(*info), &s_connection_info, sizeof(bt_connection_info_t));
    rc_unlock();
    return ESP_OK;
}

void bt_connection_manager_init(esp_a2d_cb_t conn_cb, esp_a2d_source_data_cb_t audio_cb)
{
    if (bt_connection_manager_start() != ESP_OK) return;

    /* Register A2DP callbacks */
    esp_a2d_register_callback(conn_cb);
    esp_a2d_source_register_data_callback(audio_cb);
    
    /* Initialize connection info */
    safe_memset(&s_connection_info, sizeof(bt_connection_info_t), 0, sizeof(bt_connection_info_t));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    
    /* Initialize streaming info */
    safe_memset(&s_streaming_info, sizeof(bt_streaming_info_t), 0, sizeof(bt_streaming_info_t));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    
    ESP_LOGI(TAG, "Connection manager initialized");  // NOLINT(bugprone-branch-clone)
}

/* Test hooks for reconnect sequencing (CONFIG_BT_MOCK_TESTING only) */
#if CONFIG_BT_MOCK_TESTING
static esp_err_t initiate_connection(esp_bd_addr_t addr)
{
    if (s_test_reconnect_results_len > 0U && s_test_reconnect_results_idx < s_test_reconnect_results_len) {
        return s_test_reconnect_results[s_test_reconnect_results_idx++];
    }
    return ops_open(addr);
}

void bt_conn_test_set_reconnect_results(const esp_err_t *results, size_t len)
{
    if (results == NULL || len == 0U) {
        s_test_reconnect_results_len = 0;
        s_test_reconnect_results_idx = 0;
        return;
    }

    if (len > (sizeof(s_test_reconnect_results) / sizeof(s_test_reconnect_results[0]))) {
        len = sizeof(s_test_reconnect_results) / sizeof(s_test_reconnect_results[0]);
    }

    safe_memset(s_test_reconnect_results, sizeof(s_test_reconnect_results), 0, sizeof(s_test_reconnect_results));
    safe_memcpy(s_test_reconnect_results, sizeof(s_test_reconnect_results), results, len * sizeof(results[0]));
    s_test_reconnect_results_len = len;
    s_test_reconnect_results_idx = 0;
}

void bt_conn_test_set_reconnect_delay_ms(uint32_t delay_ms)
{
    s_reconnect_delay_ms = delay_ms;
}

void bt_conn_test_reset_state(void)
{
#ifdef UNIT_TEST
    bt_connection_manager_reset_state_for_test();
#else
    s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
    s_streaming_state = BT_STREAMING_STATE_STOPPED;
    safe_memset(&s_connection_info, sizeof(s_connection_info), 0, sizeof(s_connection_info));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    safe_memset(&s_streaming_info, sizeof(s_streaming_info), 0, sizeof(s_streaming_info));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;
    rc_reset_reconnect_for_test();
    s_auto_reconnect = true;
    s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
    s_last_connected_addr[0] = '\0';
    s_connection_callback = NULL;
    s_connection_callback_data = NULL;
    s_stream_callback = NULL;
    s_stream_callback_data = NULL;
#endif
    s_test_reconnect_results_len = 0;
    s_test_reconnect_results_idx = 0;
}
#else
static esp_err_t initiate_connection(esp_bd_addr_t addr)
{
    return ops_open(addr);
}
#endif

/* 
 * These functions are intended to be used as callbacks for the A2DP stack.
 * Adding exports to remove unused function warnings.
 */
void bt_connection_state_cb(esp_a2d_connection_state_t state, esp_bd_addr_t bd_addr)
{
    bt_connection_state_handler(state, bd_addr);
}

void bt_audio_state_cb(esp_a2d_audio_state_t state, esp_bd_addr_t bd_addr)
{
    bt_audio_state_handler(state, bd_addr);
}

#ifdef UNIT_TEST
void bt_connection_manager_reset_state_for_test(void)
{
    s_connection_state = BT_CONNECTION_STATE_DISCONNECTED;
    s_streaming_state = BT_STREAMING_STATE_STOPPED;
    safe_memset(&s_connection_info, sizeof(s_connection_info), 0, sizeof(s_connection_info));
    s_connection_info.state = BT_CONNECTION_STATE_DISCONNECTED;
    safe_memset(&s_streaming_info, sizeof(s_streaming_info), 0, sizeof(s_streaming_info));
    s_streaming_info.state = BT_STREAMING_STATE_STOPPED;
    s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    s_a2d_audio_state = ESP_A2D_AUDIO_STATE_STOPPED;
    rc_reset_reconnect_for_test();
    s_auto_reconnect = true;
    s_reconnect_delay_ms = BT_RECONNECT_DELAY_MS;
    s_last_connected_addr[0] = '\0';
    s_connection_callback = NULL;
    s_connection_callback_data = NULL;
    s_stream_callback = NULL;
    s_stream_callback_data = NULL;
}

void bt_connection_manager_set_auto_reconnect_for_test(bool enable)
{
    s_auto_reconnect = enable;
}

const char *bt_connection_manager_get_last_connected_addr_for_test(void)
{
    return s_last_connected_addr;
}

uint8_t bt_connection_manager_get_reconnect_attempts_for_test(void)
{
    return s_reconnect_attempts;
}
#endif

void bt_connection_manager_note_acl_connected(const uint8_t bda[6])
{
    bool close_open = false;
    esp_bd_addr_t target;

    rc_lock();
    if (bda != NULL) rc_note_acl_locked(bda, true);
    if (bda == NULL || !s_auto_reconnect || !rc_target_locked(target) ||
        memcmp(bda, target, sizeof(target)) == 0) {
        /* The link of the headset we are reaching for is not "another
         * device". */
        rc_unlock();
        return;
    }
    const bool is_candidate = s_rc.cand_valid &&
        memcmp(bda, s_rc.cand_addr, sizeof(s_rc.cand_addr)) == 0;

    if (s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        /* The headset is still connected as far as we know, so the stack
         * turns this device's A2DP connection away. If the headset has in
         * fact gone, its loss is reported seconds later; this device is then
         * connected first, before any attempt to get the headset back. */
        rc_note_candidate_locked(bda, false);
    } else if (s_rc.phase != RC_IDLE && s_rc.op.kind == RC_KIND_TAKEOVER) {
        /* Already busy with a turned-away device. Its own link coming back
         * keeps it current; a third device has to wait its turn. */
        if (is_candidate) s_rc.cand_linked = true;
    } else if (s_rc.phase == RC_WAITING || s_rc.phase == RC_HELD ||
               (s_rc.phase == RC_SUBMITTING && !s_rc.in_call)) {
        /* No open is in flight (one that is still being prepared is called
         * off here and never made), so the newcomer's own connection will
         * get through: the round ends. Only opens that were submitted have
         * been counted. */
        ESP_LOGI(TAG, "Another device connected: reconnection to %s abandoned",
                 s_last_connected_addr);
        rc_end_round_locked();
    } else if (s_rc.phase == RC_SUBMITTING || s_rc.phase == RC_OPEN) {
        /* An open to the headset is in flight. Until it has ended the
         * newcomer's own A2DP connection is refused, so we end the open (it
         * may still run to its page timeout) and connect to the newcomer
         * ourselves when its DISCONNECTED arrives. The headset's remaining
         * attempts are kept for afterwards. */
        ESP_LOGI(TAG, "Another device connected: reconnection to %s abandoned",
                 s_last_connected_addr);
        rc_note_candidate_locked(bda, true);
        close_open = true;
    }
    rc_unlock();

    if (close_open) (void)ops_close(target);
    rc_sync_page_timeout();
}

void bt_connection_manager_note_acl_disconnected(const uint8_t bda[6])
{
    rc_lock();
    if (bda != NULL) rc_note_acl_locked(bda, false);
    if (bda != NULL && s_rc.cand_valid && s_rc.cand_linked &&
        memcmp(bda, s_rc.cand_addr, sizeof(s_rc.cand_addr)) == 0) {
        s_rc.cand_linked = false;
        s_rc.cand_noted_ms = ops_now_ms();
    }
    rc_unlock();
}

/* An explicit disconnect. When this returns, nothing that was scheduled or
 * queued before it can start a connection any more. */
void bt_connection_manager_clear_reconnect_target(void)
{
    esp_bd_addr_t open_addr;

    /* An open that is being handed to the stack right now is let through
     * first, so that it is seen here and closed. */
    submit_lock();
    rc_lock();
    /* An open the stack already has must go the way of the disconnect. */
    const bool close_open = s_rc.phase == RC_OPEN && s_rc.op.valid;
    if (close_open) memcpy(open_addr, s_rc.op.addr, sizeof(open_addr));
    s_rc.cancel_seq++;
    rc_invalidate_locked();
    s_reconnect_attempts = 0;
    s_last_connected_addr[0] = '\0';
    rc_unlock();

    rc_sync_page_timeout();
    if (close_open) {
        const esp_err_t err = ops_close(open_addr);
        rc_lock();
        rc_note_cancelled_locked(open_addr, err == ESP_OK);
        rc_unlock();
    }
    submit_unlock();
}

void bt_connection_manager_note_cancelled_open(const uint8_t bda[6],
                                               bool close_sent)
{
    if (bda == NULL) return;
    rc_lock();
    rc_note_cancelled_locked(bda, close_sent);
    rc_unlock();
}

bool bt_connection_manager_open_unresolved(const uint8_t bda[6])
{
    rc_lock();
    const bool unresolved = rc_is_cancelled_locked(bda);
    rc_unlock();
    return unresolved;
}

bool bt_connection_manager_late_connected(const uint8_t bda[6])
{
    bool late = false;
    bool close_now = false;
    esp_bd_addr_t addr = {0};

    rc_lock();
    if (s_rc.stopped) {
        late = true;
    } else if (rc_is_cancelled_locked(bda)) {
        late = true;
        /* The close that went with the cancellation normally ends it. If
         * the stack did not take that close, this is the moment to close;
         * once, either way. */
        if (!s_rc.cancelled_close_sent) {
            s_rc.cancelled_close_sent = true;
            close_now = true;
            memcpy(addr, bda, sizeof(addr));
        }
    }
    if (late && s_rc.late_events != UINT32_MAX) s_rc.late_events++;
    rc_unlock();

    if (close_now) (void)ops_close(addr);
    return late;
}

/* The user asks for a connection to bda. That replaces any attempt to get
 * another device back. The stack handles one open at a time and does not
 * say so: a second one only changes the address it reports the first under,
 * and is never made. So an open to another device is closed here, and the
 * one asked for follows when it has ended (at the latest when its page
 * times out). */
bt_explicit_connect_t bt_connection_manager_explicit_connect(const uint8_t bda[6])
{
    esp_bd_addr_t open_addr;
    bt_explicit_connect_t answer = BT_EXPLICIT_CONNECT_GO;
    if (bda == NULL) return BT_EXPLICIT_CONNECT_BUSY;

    submit_lock();
    rc_lock();
    if (s_rc.stopped) {
        rc_unlock();
        submit_unlock();
        return answer;
    }
    if (s_rc.phase != RC_OPEN &&
        s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTING &&
        s_rc.conn_addr_valid &&
        memcmp(bda, s_rc.conn_addr, sizeof(s_rc.conn_addr)) != 0) {
        /* Another device is connecting, not on this module's behalf: it
         * connected in, or it was asked for just before. */
        rc_unlock();
        submit_unlock();
        return BT_EXPLICIT_CONNECT_BUSY;
    }
    const bool other_round = s_rc.phase != RC_IDLE && s_rc.op.valid &&
        memcmp(bda, s_rc.op.addr, sizeof(s_rc.op.addr)) != 0;
    const bool close_open = other_round && s_rc.phase == RC_OPEN;
    if (other_round) {
        ESP_LOGI(TAG, "Another device asked for: reconnection to %s abandoned",
                 s_last_connected_addr);
        memcpy(open_addr, s_rc.op.addr, sizeof(open_addr));
        rc_invalidate_locked();
        s_reconnect_attempts = 0;
        if (close_open) {
            /* Before the close: its report may come at once. */
            rc_note_cancelled_locked(open_addr, true);
        }
    }
    /* (Asking also drops a note that is too old.) */
    if (!rc_is_cancelled_locked(bda) && s_rc.cancelled_valid) {
        memcpy(s_rc.pending_addr, bda, sizeof(s_rc.pending_addr));
        s_rc.pending_valid = true;
        answer = BT_EXPLICIT_CONNECT_FOLLOWS;
    } else if (rc_other_link_up_locked(bda) && s_auto_reconnect &&
               s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        /* The controller would refuse it now: a round waits for the link. */
        if (rc_start_round_locked(bda)) answer = BT_EXPLICIT_CONNECT_FOLLOWS;
    }
    rc_unlock();

    if (close_open && ops_close(open_addr) != ESP_OK) {
        rc_lock();
        if (rc_is_cancelled_locked(open_addr)) s_rc.cancelled_close_sent = false;
        rc_unlock();
    }
    submit_unlock();
    rc_sync_page_timeout();
    return answer;
}

/* Connect to a known headset the way a lost one is got back: up to
 * BT_RECONNECT_MAX_ATTEMPTS opens, the first at once. This is what the boot
 * auto-connect uses. A single open is not enough there: a headset that pages
 * the board at the moment the board pages it can make both pages fail, and
 * nothing then tried again. */
esp_err_t bt_connection_manager_connect_with_retries(const char *mac)
{
    esp_bd_addr_t addr;
    if (mac == NULL || !util_parse_mac(mac, addr)) return ESP_ERR_INVALID_ARG;

    rc_lock();
    if (s_rc.stopped || !s_auto_reconnect || s_rc.phase != RC_IDLE ||
        rc_is_cancelled_locked(addr) ||
        s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_CONNECTED ||
        s_a2d_conn_state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
        rc_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    const bool ok = rc_start_round_locked(addr);
    rc_unlock();
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t bt_connection_manager_start(void)
{
    /* Before any Bluetooth callback can run, so there is nobody to race
     * with. The locks are never deleted: callbacks and queued work may still
     * be on their way when Bluetooth goes down. Without them nothing here
     * may run: the state stays stopped and the caller must not go on. */
#ifdef UNIT_TEST
    const bool fail = s_test_fail_lock_create;
    s_test_fail_lock_create = false;
#else
    const bool fail = false;
#endif
    if (s_rc_lock == NULL && !fail) s_rc_lock = platform_mutex_create();
    if (s_submit_lock == NULL && !fail) s_submit_lock = platform_mutex_create();
    if (s_rc_lock == NULL || s_submit_lock == NULL) {
        ESP_LOGE(TAG, "Reconnect locks could not be created");
        rc_lock();
        s_rc.stopped = true;
        rc_unlock();
        return ESP_ERR_NO_MEM;
    }
    submit_lock();
    rc_lock();
    s_rc.cancel_seq++;
    rc_invalidate_locked();
    s_reconnect_attempts = 0;
    s_rc.cancelled_valid = false;
    s_rc.conn_addr_valid = false;
    s_rc.stopped = false;
    rc_unlock();
    submit_unlock();
    return ESP_OK;
}

void bt_connection_manager_stop(void)
{
    /* From here on no connection work is accepted: no event is acted on, no
     * expiry is delivered or re-armed, no queued work opens anything. An
     * open that is being handed over right now is let through first. */
    submit_lock();
    rc_lock();
    s_rc.stopped = true;
    s_rc.cancel_seq++;
    rc_invalidate_locked();
    s_reconnect_attempts = 0;
    s_a2d_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
    s_rc.conn_addr_valid = false;
    s_rc.cancelled_valid = false;
    for (size_t i = 0; i < BT_ACL_SLOTS; i++) s_rc.acl[i].up = false;
    atomic_store(&s_incoming_addr, 0U);
    /* The stack is going away and takes its page timeout with it. */
    s_rc.page_short_applied = false;
    rc_unlock();
    submit_unlock();
}

#ifdef UNIT_TEST
void bt_connection_manager_set_reconnect_ops_for_test(
    const bt_reconnect_ops_t *ops)
{
    if (ops != NULL) {
        s_ops = *ops;
    } else {
        safe_memset(&s_ops, sizeof(s_ops), 0, sizeof(s_ops));
    }
}

uint32_t bt_connection_manager_get_undelivered_expiries_for_test(void)
{
    return (uint32_t)atomic_load(&s_undelivered_expiries);
}

void bt_connection_manager_age_takeover_for_test(uint32_t ms)
{
    s_rc.cand_noted_ms -= ms;
}

bool bt_connection_manager_reports_connected_for_test(void)
{
    rc_lock();
    const bool connected =
        s_connection_info.state == BT_CONNECTION_STATE_CONNECTED;
    rc_unlock();
    return connected;
}

uint32_t bt_connection_manager_get_armed_op_for_test(void)
{
    return (uint32_t)atomic_load(&s_armed_op_id);
}

uint32_t bt_connection_manager_get_lost_expiries_for_test(void)
{
    return (uint32_t)atomic_load(&s_lost_expiries);
}

void bt_connection_manager_fail_next_lock_create_for_test(void)
{
    /* As at the very first start: no locks yet, and none to be had. */
    if (s_rc_lock != NULL) platform_mutex_delete(s_rc_lock);
    if (s_submit_lock != NULL) platform_mutex_delete(s_submit_lock);
    s_rc_lock = NULL;
    s_submit_lock = NULL;
    s_test_fail_lock_create = true;
}

void bt_connection_manager_get_page_timeout_for_test(
    bool *applied_short, esp_err_t *last_error, uint32_t *failures)
{
    rc_lock();
    if (applied_short != NULL) *applied_short = s_rc.page_short_applied;
    if (last_error != NULL) *last_error = s_rc.page_last_error;
    if (failures != NULL) *failures = s_rc.page_failures;
    rc_unlock();
}

uint32_t bt_connection_manager_get_late_events_for_test(void)
{
    rc_lock();
    const uint32_t n = s_rc.late_events;
    rc_unlock();
    return n;
}
#endif
