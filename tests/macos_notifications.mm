/**
 * @file tests/macos_notifications.mm
 * @brief Prepare the test app for quiet delivery to macOS Notification Center.
 */
#include "notification_utils.h"

#import <AppKit/AppKit.h>
#include <gtest/gtest.h>
#include <QProcess>
#import <UserNotifications/UserNotifications.h>

namespace {
  /** @brief Request provisional authorization only in the opt-in test bundle. */
  class NotificationEnvironment final: public ::testing::Environment {
  public:
    void SetUp() override {
      ASSERT_NE(NSBundle.mainBundle.bundleIdentifier.length, 0u);
      dispatch_semaphore_t ready = dispatch_semaphore_create(0);
      __block BOOL authorized = NO;
      [UNUserNotificationCenter.currentNotificationCenter
        requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionProvisional
                      completionHandler:^(BOOL granted, NSError *error) {
                        authorized = granted && !error;
                        dispatch_semaphore_signal(ready);
                      }];
      ASSERT_EQ(dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)), 0);
      ASSERT_TRUE(authorized) << "Tray Tests needs provisional notification permission";
    }
  };

  const auto *const environment = ::testing::AddGlobalTestEnvironment(new NotificationEnvironment);
}  // namespace

bool openTestNotificationCenter() {
  // Open history by clicking the clock on the primary menu bar.
  const auto x = static_cast<int>(NSWidth(NSScreen.screens.firstObject.frame)) - 24;
  return QProcess::execute("cliclick", {QStringLiteral("c:%1,12").arg(x)}) == 0;
}

void closeTestNotificationCenter() {
  EXPECT_EQ(QProcess::execute("cliclick", {"kp:esc"}), 0);
}
