#ifndef BT_RECONNECT_OPS_H
#define BT_RECONNECT_OPS_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What the reconnect logic in bt_connection_manager.c needs from the outside:
 * a clock, a one-shot timer, a way to hand work to the Bluetooth work task,
 * and the stack calls. The firmware supplies the real ones; host tests supply
 * fakes so that a timer expiring and the work it queued running are separate,
 * controllable steps. A NULL member means "use the default". */
typedef struct {
    uint64_t (*now_ms)(void);
    /* Arm the one-shot timer, replacing a wait that is still armed. On expiry
     * bt_connection_manager_reconnect_timer_expired() must be called. */
    bool (*timer_start)(uint32_t delay_ms);
    void (*timer_stop)(void);
    /* Queue bt_connection_manager_reconnect_work(op_id) on the work task.
     * Must not block; false when it could not be queued. */
    bool (*dispatch)(uint32_t op_id);
    esp_err_t (*open)(uint8_t *addr);
    esp_err_t (*close)(uint8_t *addr);
    esp_err_t (*set_page_timeout)(bool short_timeout);
} bt_reconnect_ops_t;

/* Timer expiry. Short and nonblocking: it only queues the work. Runs in the
 * timer task on the device. */
void bt_connection_manager_reconnect_timer_expired(void);

/* Deferred reconnect work for the operation that was current when it was
 * queued. Work that has lost its authority since then (cancelled, superseded,
 * not yet due) does nothing. Runs on the Bluetooth work task. */
void bt_connection_manager_reconnect_work(uint32_t op_id);

/* Bring the reconnect logic up before Bluetooth callbacks can arrive, and
 * take away the authority of everything still pending when Bluetooth goes
 * down. Both may be called more than once. */
void bt_connection_manager_start(void);
void bt_connection_manager_stop(void);

#ifdef UNIT_TEST
void bt_connection_manager_set_reconnect_ops_for_test(
    const bt_reconnect_ops_t *ops);
/* Expiries whose work could not be queued (each is retried). */
uint32_t bt_connection_manager_get_undelivered_expiries_for_test(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BT_RECONNECT_OPS_H */
