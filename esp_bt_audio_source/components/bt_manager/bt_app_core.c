/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "bt_app_core.h"
#include "platform_timing.h"
#include "util_safe.h"

/* Convenience aliases for safe memory functions */
#define safe_memcpy util_safe_memcpy
#define safe_memset util_safe_memset
static const char *TAG = "BT_APP_CORE";

/* Ring buffer for app event queue */
typedef struct {
    bt_app_msg_t msg;
    void *param;
} bt_app_evt_msg_t;

/* Event queue handle */
static QueueHandle_t s_bt_app_queue = NULL;
/* Producers post from several tasks (Bluetooth callbacks, the reconnect
 * timer, the command task) and shutdown deletes the queue. A producer says
 * it is in before it looks at the queue and out after it is done with it;
 * shutdown first refuses newcomers and then waits until nobody is in, so the
 * queue is never deleted under a producer that has already seen it. */
static atomic_bool s_bt_app_accepting;
static atomic_uint_least32_t s_bt_app_producers;
#ifdef UNIT_TEST
static void (*s_test_producer_hook)(void);
#endif

static bool bt_app_producer_enter(void)
{
    atomic_fetch_add(&s_bt_app_producers, 1U);
    if (!atomic_load(&s_bt_app_accepting) || s_bt_app_queue == NULL) {
        atomic_fetch_sub(&s_bt_app_producers, 1U);
        return false;
    }
#ifdef UNIT_TEST
    if (s_test_producer_hook != NULL) s_test_producer_hook();
#endif
    return true;
}

static void bt_app_producer_leave(void)
{
    atomic_fetch_sub(&s_bt_app_producers, 1U);
}
/* Task handle */
static TaskHandle_t s_bt_app_task_handle = NULL;

#ifdef ESP_PLATFORM
static atomic_size_t s_bt_app_stack_min_free_bytes_lifetime =
    SIZE_MAX;

static void bt_app_record_stack_high_water_mark(void)
{
    size_t observed = (size_t)uxTaskGetStackHighWaterMark(NULL);
    size_t current = atomic_load_explicit(
        &s_bt_app_stack_min_free_bytes_lifetime, memory_order_relaxed);
    while (observed < current &&
           !atomic_compare_exchange_weak_explicit(
               &s_bt_app_stack_min_free_bytes_lifetime, &current, observed,
               memory_order_relaxed, memory_order_relaxed)) {
    }
}
#endif

static void bt_app_task_handler(void *arg);
static bool bt_app_send_msg(bt_app_msg_t msg, void *param);

bool bt_app_work_post_token(bt_app_cb_t p_cback, uint16_t event, uintptr_t token)
{
    if (p_cback == NULL) {
        return false;
    }
    bt_app_evt_msg_t evt_msg;
    safe_memset(&evt_msg, sizeof(evt_msg), 0, sizeof(evt_msg));
    evt_msg.msg.sig = BT_APP_SIG_WORK_DISPATCH;
    evt_msg.msg.event = event;
    evt_msg.msg.cb = p_cback;
    /* The token travels by value in the parameter slot: nothing to copy and
     * nothing to free. */
    evt_msg.msg.param = (void *)token;
    evt_msg.param = evt_msg.msg.param;
    if (!bt_app_producer_enter()) return false;
    const bool sent = xQueueSend(s_bt_app_queue, &evt_msg, 0) == pdTRUE;
    bt_app_producer_leave();
    return sent;
}

bool bt_app_work_dispatch(bt_app_cb_t p_cback, uint16_t event, void *p_params, int param_len, bt_app_copy_cb_t p_copy_cback)
{
    ESP_LOGD(TAG, "%s event: 0x%x, param len: %d", __func__, event, param_len);  // NOLINT(bugprone-branch-clone)

    bt_app_msg_t msg;
    safe_memset(&msg, sizeof(msg), 0, sizeof(msg));

    msg.sig = BT_APP_SIG_WORK_DISPATCH;
    msg.event = event;
    msg.cb = p_cback;

    /* If caller provided parameters to dispatch, ensure they are copied into
     * the message. If the caller did not provide a custom copy callback,
     * use the default deep-copy helper `bt_app_work_copy_cb` so the task
     * receives a valid `param` pointer. This prevents NULL dereferences in
     * handlers that assume param is present for non-zero param_len. */
    if (param_len && p_params) {
        /* Copy semantics / ownership contract:
         * - Callers may pass a pointer to parameters with non-zero param_len.
         * - If they provide a custom copy callback (p_copy_cback), it will
         *   be used to copy/attach the data into the message.
         * - If no copy callback is provided, the dispatcher will perform a
         *   default deep copy into heap memory via bt_app_work_copy_cb.
         * - The queued event will carry ownership of the copied buffer and
         *   will free it using msg.param_free_cb when processed.
         */
        bt_app_copy_cb_t copy_cb = p_copy_cback ? p_copy_cback : bt_app_work_copy_cb;
        if (copy_cb(&msg, p_params, param_len) != BT_APP_WORK_OK) {
            return false;
        }
    }

    return bt_app_send_msg(msg, NULL);
}

void bt_app_task_start_up(void)
{
    ESP_LOGI(TAG, "%s", __func__);  // NOLINT(bugprone-branch-clone)

    if (s_bt_app_queue == NULL) {
        s_bt_app_queue = xQueueCreate(20, sizeof(bt_app_evt_msg_t)); // Increased from 10 to 20
        if (!s_bt_app_queue) {
            ESP_LOGE(TAG, "Failed to create app work queue");  // NOLINT(bugprone-branch-clone)
            return;
        }
    }
    atomic_store(&s_bt_app_accepting, true);

    if (s_bt_app_task_handle == NULL) {
        xTaskCreate(bt_app_task_handler, "BtAppTask", 8192, NULL, 10, &s_bt_app_task_handle); // Increased from 4096 to 8192
        if (!s_bt_app_task_handle) {
            ESP_LOGE(TAG, "Failed to create app task");  // NOLINT(bugprone-branch-clone)
            return;
        }
    }
}

bool bt_app_task_is_running(void)
{
    return s_bt_app_queue != NULL && s_bt_app_task_handle != NULL;
}

void bt_app_task_shut_down(void)
{
    ESP_LOGI(TAG, "%s", __func__);  // NOLINT(bugprone-branch-clone)

    /* No new producer gets in; those that are in finish first (each holds
     * the queue for one non-blocking or 10 ms send at most). */
    atomic_store(&s_bt_app_accepting, false);
    while (atomic_load(&s_bt_app_producers) != 0U) {
        platform_delay_ms(1);
    }

    if (s_bt_app_task_handle) {
        vTaskDelete(s_bt_app_task_handle);
        s_bt_app_task_handle = NULL;
    }

    if (s_bt_app_queue) {
        /* Drain pending messages and free any heap-copied params to prevent
         * leaks when shutdown races with in-flight dispatches. */
        bt_app_evt_msg_t pending;
        while (xQueueReceive(s_bt_app_queue, &pending, 0) == pdTRUE) {
            if (pending.param && pending.msg.param_free_cb) {
                pending.msg.param_free_cb(pending.param);
            }
        }
        vQueueDelete(s_bt_app_queue);
        s_bt_app_queue = NULL;
    }
}

esp_err_t bt_app_task_get_stack_high_water_mark(size_t *bytes_out)
{
    if (bytes_out == NULL) return ESP_ERR_INVALID_ARG;
#ifdef ESP_PLATFORM
    size_t value = atomic_load_explicit(
        &s_bt_app_stack_min_free_bytes_lifetime, memory_order_relaxed);
    if (value == SIZE_MAX) return ESP_ERR_NOT_FOUND;
    *bytes_out = value;
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static bool bt_app_send_msg(bt_app_msg_t msg, void *param)
{
    if (!bt_app_producer_enter()) {
        ESP_LOGE(TAG, "%s: bt_app_queue is not initialized", __func__);  // NOLINT(bugprone-branch-clone)
        if (msg.param && msg.param_free_cb) {
            msg.param_free_cb(msg.param);
        }
        return false;
    }

    bt_app_evt_msg_t evt_msg;
    evt_msg.msg = msg;
    /* Prefer the parameter stored inside the message (msg.param) which
     * holds a deep-copied buffer when bt_app_work_dispatch copied it.
     * The caller may pass `param` as NULL (the prior bug), so using
     * msg.param ensures handlers receive the actual data pointer. */
    (void)param;
    evt_msg.param = msg.param;

    if (xQueueSend(s_bt_app_queue, &evt_msg, 10 / portTICK_PERIOD_MS) != pdTRUE) {
        /* Queue full: the message is dropped. Callers waiting on a semaphore
         * that BtAppTask would have signalled will time out instead of
         * blocking indefinitely. Log clearly so diagnostics show queue pressure
         * rather than a mysterious BtAppTask hang. */
        ESP_LOGW(TAG, "%s: BtAppTask queue full (sig=0x%x) — message dropped",
                 __func__, msg.sig);  // NOLINT(bugprone-branch-clone)
        /* Free any heap-copied param to prevent a leak when the enqueue fails. */
        bt_app_producer_leave();
        if (msg.param && msg.param_free_cb) {
            msg.param_free_cb(msg.param);
        }
        return false;
    }
    bt_app_producer_leave();
    return true;
}

static void bt_app_task_handler(void *arg)
{
    (void)arg;
    bt_app_evt_msg_t evt_msg;

    ESP_LOGI(TAG, "%s: starting", __func__);  // NOLINT(bugprone-branch-clone)
#ifdef ESP_PLATFORM
    bt_app_record_stack_high_water_mark();
#endif

    while (1) {
        /* Wait for event */
        if (pdTRUE == xQueueReceive(s_bt_app_queue, &evt_msg, (TickType_t)portMAX_DELAY)) {
            ESP_LOGD(TAG, "%s: received signal 0x%x", __func__, evt_msg.msg.sig);  // NOLINT(bugprone-branch-clone)

            switch (evt_msg.msg.sig) {
            case BT_APP_SIG_WORK_DISPATCH:
                ESP_LOGD(TAG, "%s: dispatching event 0x%x", __func__, evt_msg.msg.event);  // NOLINT(bugprone-branch-clone)
                if (evt_msg.msg.cb) {
                    evt_msg.msg.cb(evt_msg.msg.event, evt_msg.param);
                }
                break;
            default:
                ESP_LOGW(TAG, "%s: unhandled signal 0x%x", __func__, evt_msg.msg.sig);  // NOLINT(bugprone-branch-clone)
                break;
            }

            /* Free parameter buffer if needed */
            if (evt_msg.param && evt_msg.msg.param_free_cb) {
                evt_msg.msg.param_free_cb(evt_msg.param);
            }
        } else {
            // If queue receive times out, sleep a bit to prevent tight loop
            platform_delay_ms(10);
        }
#ifdef ESP_PLATFORM
        bt_app_record_stack_high_water_mark();
#endif
    }
}

int bt_app_work_copy_cb(bt_app_msg_t *msg, void *p_dest, int len)
{
    if (msg == NULL || p_dest == NULL || len < 0) {
        return BT_APP_WORK_FAIL;
    }

    if (msg->param) {
        ESP_LOGE(TAG, "%s: already has param", __func__);  // NOLINT(bugprone-branch-clone)
        return BT_APP_WORK_FAIL;
    }

    /* Plain malloc: IDF 6.x keeps bt_common.h (needed by osi/allocator.h)
     * private, and this payload is allocated and freed only in this file. */
    msg->param = malloc((size_t)len);
    if (msg->param) {
        safe_memcpy(msg->param, (size_t)len, p_dest, (size_t)len);
        msg->param_free_cb = bt_app_param_free_cb;
        return BT_APP_WORK_OK;
    }
    ESP_LOGE(TAG, "%s: malloc failed", __func__);  // NOLINT(bugprone-branch-clone)
    return BT_APP_WORK_FAIL;
}

void bt_app_param_free_cb(void *param)
{
    if (param) {
        free(param);
    }
}

#if UNIT_TEST
/* Runs inside a producer, after it has been let in and before it sends. */
void bt_app_core_set_producer_hook_for_test(void (*hook)(void))
{
    s_test_producer_hook = hook;
}

uint32_t bt_app_core_producers_for_test(void)
{
    return (uint32_t)atomic_load(&s_bt_app_producers);
}

bool bt_app_core_accepting_for_test(void)
{
    return atomic_load(&s_bt_app_accepting);
}

/*
 * Test-only helpers to drive the queue without the FreeRTOS task loop.
 * These are no-ops in production builds.
 */
size_t bt_app_core_queue_depth(void)
{
    return s_bt_app_queue ? uxQueueMessagesWaiting(s_bt_app_queue) : 0;
}

bool bt_app_core_process_once(void)
{
    if (s_bt_app_queue == NULL) {
        return false;
    }

    bt_app_evt_msg_t evt_msg;
    if (xQueueReceive(s_bt_app_queue, &evt_msg, 0) != pdTRUE) {
        return false;
    }

    switch (evt_msg.msg.sig) {
    case BT_APP_SIG_WORK_DISPATCH:
        if (evt_msg.msg.cb) {
            evt_msg.msg.cb(evt_msg.msg.event, evt_msg.param);
        }
        break;
    default:
        break;
    }

    if (evt_msg.param && evt_msg.msg.param_free_cb) {
        evt_msg.msg.param_free_cb(evt_msg.param);
    }

    return true;
}

size_t bt_app_core_drain(size_t max_iterations)
{
    size_t drained = 0;
    while (drained < max_iterations && bt_app_core_process_once()) {
        drained++;
    }
    return drained;
}
#endif
