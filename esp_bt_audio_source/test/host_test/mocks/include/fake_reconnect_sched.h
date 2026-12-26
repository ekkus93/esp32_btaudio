#ifndef FAKE_RECONNECT_SCHED_H
#define FAKE_RECONNECT_SCHED_H

/* Fake clock, one-shot timer, work queue and stack for the reconnect logic in
 * bt_connection_manager.c (see bt_reconnect_ops.h). A timer expiring and the
 * work it queued running are separate steps, so a test can put a disconnect,
 * a new connection or a second expiry between them. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* Reset the fake and install it as the manager's ops. Call after the
 * manager's own reset. */
void fake_reconnect_install(void);

/* Clock. */
uint64_t fake_reconnect_now_ms(void);
void fake_reconnect_advance_ms(uint32_t ms);

/* Timer. */
bool fake_reconnect_timer_armed(void);
uint32_t fake_reconnect_timer_delay_ms(void);      /* of the last start */
unsigned fake_reconnect_timer_starts(void);
/* Advance the clock to the armed deadline and deliver the expiry. Returns
 * false if the timer is not armed. */
bool fake_reconnect_fire_timer(void);
/* Deliver an expiry right now, whether or not the timer is armed and without
 * moving the clock: a late or spurious callback. */
void fake_reconnect_fire_timer_spurious(void);
void fake_reconnect_fail_timer_starts(bool fail);

/* Work queue. */
size_t fake_reconnect_queued(void);
/* Run the oldest queued work item. Returns false if the queue is empty. */
bool fake_reconnect_run_one(void);
/* The next n dispatches are refused, as if the queue were full. */
void fake_reconnect_refuse_dispatches(unsigned n);
/* The operation id the most recently queued item carries (0 if none yet). */
uint32_t fake_reconnect_last_queued_op(void);

/* Run queued work and fire the timer until nothing is left to do: the state
 * the firmware reaches if no other event arrives. Returns the steps taken. */
unsigned fake_reconnect_settle(void);

/* Stack. Opens succeed (and are forwarded to the A2DP mock) unless scripted:
 * the scripted results are returned in order, then the default applies. */
void fake_reconnect_script_opens(const esp_err_t *results, size_t count);
size_t fake_reconnect_open_count(void);
const char *fake_reconnect_open_mac(size_t index);   /* "AA:BB:..." */
size_t fake_reconnect_opens_to(const char *mac);
size_t fake_reconnect_close_count(void);
const char *fake_reconnect_close_mac(size_t index);
/* Called from inside each open, before it returns: something happening while
 * the open is being submitted. */
void fake_reconnect_set_open_hook(void (*hook)(void));
unsigned fake_reconnect_page_timeout_calls(void);
bool fake_reconnect_page_timeout_is_short(void);

#endif /* FAKE_RECONNECT_SCHED_H */
