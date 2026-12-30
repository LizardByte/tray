/**
 * @file notification_utils.h
 * @brief Native notification helpers for tests.
 */
#pragma once

#include "../src/tray.h"

/**
 * @brief Validate a public handle and, in native test builds, wait for desktop acknowledgement.
 * @param id Independent notification handle.
 * @return False on an invalid handle, fallback or a delivery timeout.
 */
bool verifyNotificationDelivery(tray_notification_id id);

#if defined(__APPLE__) && defined(TRAY_TEST_NATIVE_NOTIFICATIONS)
/** @brief Register the initialized test app and require notification permission before posting. */
void authorizeTestNotifications();
/** @brief Open macOS Notification Center for a screenshot of provisional notifications. */
bool openTestNotificationCenter();
/** @brief Dismiss the macOS notification panel before the next test. */
void closeTestNotificationCenter();
#endif

void dismissNativeNotifications();

void waitForNativeNotificationTimeout();
