/**
 * @file notification_utils.h
 * @brief Native notification helpers for tests.
 */
#pragma once

#include "../src/tray.h"

#include <string>

/**
 * @brief Validate a public handle and, in native test builds, wait for desktop acknowledgement.
 * @param id Independent notification handle.
 * @return False on an invalid handle, fallback or a delivery timeout.
 */
bool verifyNotificationDelivery(tray_notification_id id);

#if defined(__APPLE__) && defined(TRAY_TEST_NATIVE_NOTIFICATIONS)
/** @brief Register the initialized test app and require notification permission before posting. */
void authorizeTestNotifications();
/** @brief Open Notification Center, capture its panel and dismiss it. */
bool captureTestNotification(const std::string &name);
#endif

void dismissNativeNotifications();

void waitForNativeNotificationTimeout();
