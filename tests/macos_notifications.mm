/**
 * @file tests/macos_notifications.mm
 * @brief Prepare the test app for quiet delivery to macOS Notification Center.
 */
#include "notification_utils.h"
#include "screenshot_utils.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <CoreServices/CoreServices.h>
#include <gtest/gtest.h>
#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QScreen>
#include <QThread>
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

namespace {
  // Send the shortcut from the same process that checks event permissions.
  bool pressKey(CGKeyCode key, CGEventFlags flags = 0) {
    for (bool down : {true, false}) {
      CGEventRef event = CGEventCreateKeyboardEvent(nullptr, key, down);
      if (!event) {
        return false;
      }
      CGEventSetFlags(event, flags);
      CGEventPost(kCGHIDEventTap, event);
      CFRelease(event);
    }
    return true;
  }

  // The user can disable Fn-N. In that case, use the menu bar clock.
  bool clickClock() {
    const auto bounds = CGDisplayBounds(CGMainDisplayID());
    const CGPoint clock = CGPointMake(CGRectGetMaxX(bounds) - 48, 14);
    for (auto type : {kCGEventMouseMoved, kCGEventLeftMouseDown, kCGEventLeftMouseUp}) {
      CGEventRef event = CGEventCreateMouseEvent(nullptr, type, clock, kCGMouseButtonLeft);
      if (!event) {
        return false;
      }
      CGEventPost(kCGHIDEventTap, event);
      CFRelease(event);
      QThread::msleep(100);
    }
    return true;
  }

  // Check the notification area below the menu bar, excluding the tray and clock.
  QImage notificationArea(const QImage &frame) {
    return frame.copy(frame.width() * 3 / 4, frame.height() / 12, frame.width() / 4, frame.height() / 6);
  }

  bool waitForPanel(QScreen *screen, const QImage &desktop, QImage &frame) {
    const QDeadlineTimer deadline(5000);
    do {
      // Let AppKit process the shortcut and the panel finish sliding into view.
      for (int i = 0; i < 15; ++i) {
        tray_loop(0);
        QThread::msleep(50);
      }
      frame = screen->grabWindow(0).toImage();
      if (!frame.isNull() && notificationArea(frame) != desktop) {
        return true;
      }
    } while (!deadline.hasExpired());
    return false;
  }
}  // namespace

bool captureTestNotification(const std::string &name) {
  auto *screen = QGuiApplication::primaryScreen();
  if (!screen || !CGPreflightScreenCaptureAccess() || !CGPreflightPostEventAccess()) {
    ADD_FAILURE() << "Notification Center needs a desktop, screen recording and event posting permission";
    return false;
  }

  QImage frame = screen->grabWindow(0).toImage();
  if (frame.isNull()) {
    ADD_FAILURE() << "Unable to capture the desktop before opening Notification Center";
    return false;
  }
  const QImage desktop = notificationArea(frame);
  bool visible = pressKey(kVK_ANSI_N, kCGEventFlagMaskSecondaryFn) && waitForPanel(screen, desktop, frame);
  if (!visible) {
    visible = clickClock() && waitForPanel(screen, desktop, frame);
  }
  EXPECT_TRUE(pressKey(kVK_Escape));

  if (!visible) {
    const auto processes = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.notificationcenterui"];
    ADD_FAILURE() << "Notification Center did not appear after Fn-N and the clock click"
                  << " (running instances=" << processes.count << ", empty frame=" << frame.isNull() << ")";
  }
  if (!screenshot::capture_full_screen()) {
    frame = frame.copy(frame.width() / 2, 0, frame.width() / 2, frame.height() / 2);
  }
  const auto path = screenshot::output_root() / (name + (visible ? ".png" : "_failed.png"));
  return frame.save(QString::fromUtf8(path.u8string().c_str()), "PNG") && visible;
}
