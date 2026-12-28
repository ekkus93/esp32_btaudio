/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"

/* Signal for BT app task */
enum {
    BT_APP_SIG_WORK_DISPATCH = 0,
};

/* BT app task handler */
typedef void (* bt_app_cb_t)(uint16_t event, void *param);

/* BT app work status */
enum {
    BT_APP_WORK_OK = 0,
    BT_APP_WORK_FAIL,
};

/* BT app message */
typedef struct {
    uint16_t sig;      // Signal
    uint16_t event;    // Event
    bt_app_cb_t cb;    // Callback
    void *param;       // Parameter
    void (*param_free_cb)(void *param);  // Parameter free callback
} bt_app_msg_t;

/* Function declaration */
typedef int (* bt_app_copy_cb_t)(bt_app_msg_t *msg, void *p_dest, int len);

/**
 * @brief     Task startup function
 */
void bt_app_task_start_up(void);

/**
 * @brief     Task shutdown function
 */
void bt_app_task_shut_down(void);

/**
 * @brief     True once both the work queue and the work task exist.
 *            bt_app_task_start_up() returns void, so callers use this to
 *            detect an allocation failure.
 */
bool bt_app_task_is_running(void);

/**
 * @brief Return the process-lifetime minimum free stack observed by BtAppTask.
 *
 * The ESP-IDF high-water mark is already measured in bytes. The value is
 * retained after task shutdown and is never reset by HFP RESETSTATS.
 */
esp_err_t bt_app_task_get_stack_high_water_mark(size_t *bytes_out);

/**
 * @brief     Callback function for parameter deep copy
 */
int bt_app_work_copy_cb(bt_app_msg_t *msg, void *p_dest, int len);

/**
 * @brief     Callback function for parameter free
 */
void bt_app_param_free_cb(void *param);

/**
 * @brief     Work dispatcher
 */
bool bt_app_work_dispatch(bt_app_cb_t p_cback, uint16_t event, void *p_params, int param_len, bt_app_copy_cb_t p_copy_cback);

/**
 * @brief     Queue work without waiting and without allocating.
 *
 * For callers that must not block, such as a timer callback. The token is
 * handed to the callback by value in its param argument; it is not a pointer
 * and is not freed. Returns false if the queue is full or not running; the
 * caller decides how to recover.
 */
bool bt_app_work_post_token(bt_app_cb_t p_cback, uint16_t event, uintptr_t token);

#ifdef UNIT_TEST
void bt_app_core_set_producer_hook_for_test(void (*hook)(void));
uint32_t bt_app_core_producers_for_test(void);
bool bt_app_core_accepting_for_test(void);
#endif


#if UNIT_TEST
/* Test-only helpers to observe and drain the queue in host/unit builds. */
bool bt_app_core_process_once(void);
size_t bt_app_core_queue_depth(void);
size_t bt_app_core_drain(size_t max_iterations);
#endif
