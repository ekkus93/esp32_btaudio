#ifndef BT_REAL_STACK_H
#define BT_REAL_STACK_H

/* One condition for "this image contains the real Bluedroid stack".
 *
 * ESP_PLATFORM alone does not say that: the Bluetooth Unity image
 * (test/test_bluetooth) is built for the chip with CONFIG_APP_NO_BLOBS=y,
 * which turns CONFIG_BT_ENABLED off and has bt_stack_stub stand in for the
 * stack. Code that needs Bluedroid's private headers or symbols must use
 * BT_MANAGER_REAL_STACK; bt_manager/CMakeLists.txt applies the same condition
 * to the private include directories and link options. */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#if defined(ESP_PLATFORM) && defined(CONFIG_BT_ENABLED) && \
    !defined(CONFIG_APP_NO_BLOBS)
#define BT_MANAGER_REAL_STACK 1
#else
#define BT_MANAGER_REAL_STACK 0
#endif

#endif /* BT_REAL_STACK_H */
