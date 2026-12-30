/**
 * @file tests/macos_notifications.mm
 * @brief Prepare the test app for quiet delivery to macOS Notification Center.
 */
#include "notification_utils.h"
#include "screenshot_utils.h"

#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h>
#include <gtest/gtest.h>
#include <QDeadlineTimer>
#include <QImage>
#include <QProcess>
#import <UserNotifications/UserNotifications.h>

void authorizeTestNotifications() {
  NSBundle *bundle = NSBundle.mainBundle;
  ASSERT_NE(bundle.bundleIdentifier.length, 0u);

  // CI runs the executable directly so GoogleTest's exit status reaches the shell.
  // Register the app before contacting Notification Center on a fresh desktop.
  static const OSStatus registration = LSRegisterURL((__bridge CFURLRef) bundle.bundleURL, true);
  ASSERT_EQ(registration, noErr) << "Launch Services could not register " << bundle.bundlePath.UTF8String;

  UNUserNotificationCenter *center = UNUserNotificationCenter.currentNotificationCenter;
  dispatch_semaphore_t ready = dispatch_semaphore_create(0);
  __block BOOL granted = NO;
  __block NSError *requestError = nil;
  __block UNAuthorizationStatus status = UNAuthorizationStatusNotDetermined;
  [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionProvisional
                        completionHandler:^(BOOL allowed, NSError *error) {
                          granted = allowed;
                          requestError = error;
                          [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings *settings) {
                            status = settings.authorizationStatus;
                            dispatch_semaphore_signal(ready);
                          }];
                        }];

  // Keep AppKit responsive while the system resolves the asynchronous request.
  const QDeadlineTimer deadline(10000);
  while (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_MSEC)) != 0) {
    ASSERT_FALSE(deadline.hasExpired()) << "Timed out requesting notification permission for " << bundle.bundleIdentifier.UTF8String;
    tray_loop(0);
  }

  if (requestError || !granted || (status != UNAuthorizationStatusAuthorized && status != UNAuthorizationStatusProvisional)) {
    NSString *details = requestError ? [NSString stringWithFormat:@"%@ (%ld): %@", requestError.domain, static_cast<long>(requestError.code), requestError.localizedDescription] : @"No NSError returned";
    FAIL() << "Notification permission failed for " << bundle.bundleIdentifier.UTF8String
           << " (granted=" << static_cast<bool>(granted) << ", authorizationStatus=" << status << ") "
           << details.UTF8String;
  }
}

bool captureTestNotification(const std::string &name) {
  // Ignore the clock and tray icon. A successful click alone does not mean the panel opened.
  const auto file = QString::fromUtf8((screenshot::output_root() / (name + ".png")).u8string().c_str());
  const auto panel = [&]() {
    if (!screenshot::capture(name)) {
      return QImage {};
    }
    const QImage frame(file);
    return frame.copy(frame.width() / 2, frame.height() / 6, frame.width() / 2, frame.height() / 3);
  };

  const auto desktop = panel();
  if (desktop.isNull()) {
    return false;
  }
  // Move over the clock before clicking so the menu bar has time to appear.
  const auto x = static_cast<int>(NSWidth(NSScreen.screens.firstObject.frame)) - 48;
  const auto clock = QStringLiteral("%1,14").arg(x);
  if (QProcess::execute("cliclick", {"m:" + clock, "w:250", "c:" + clock}) != 0) {
    ADD_FAILURE() << "Unable to click the clock";
    return false;
  }

  bool visible = false;
  for (int attempt = 0; attempt < 3 && !visible; ++attempt) {
    tray_loop(0);
    const auto current = panel();
    visible = !current.isNull() && current != desktop;
  }
  EXPECT_EQ(QProcess::execute("cliclick", {"kp:esc"}), 0);
  if (!visible) {
    ADD_FAILURE() << "Notification Center did not appear after clicking " << clock.toStdString()
                  << " (screen capture=" << CGPreflightScreenCaptureAccess() << ", post events=" << CGPreflightPostEventAccess() << ")";
  }
  return visible;
}
