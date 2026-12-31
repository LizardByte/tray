/**
 * @file src/macos/Notification.mm
 * @brief Deliver independent notifications through the macOS notification center.
 */
// platform includes
#import <Foundation/Foundation.h>
#import <UserNotifications/UserNotifications.h>

// standard includes
#include <atomic>
#include <map>

// local includes
#include "NotificationCenter.h"
#include "NotificationImage.h"

/** @brief Forward activation to the owning tray thread without retaining the tray. */
@interface LBTrayNotificationDelegate: NSObject <UNUserNotificationCenterDelegate> {
@public
  std::weak_ptr<tray_qt::NotificationEvents> receiver;  ///< Weak reference to the tray event relay.
  NSString *prefix;  ///< Per-instance identifier prefix.
}
@end

@implementation LBTrayNotificationDelegate

- (void)userNotificationCenter:(UNUserNotificationCenter *)center
       willPresentNotification:(UNNotification *)notification
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions))completion {
  if (@available(macOS 11.0, *)) {
    completion(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList);
  } else {
    completion(UNNotificationPresentationOptionAlert);
  }
}

- (void)userNotificationCenter:(UNUserNotificationCenter *)center
  didReceiveNotificationResponse:(UNNotificationResponse *)response
           withCompletionHandler:(void (^)(void))completion {
  NSString *identifier = response.notification.request.identifier;
  if ([identifier hasPrefix:prefix]) {
    if (auto target = receiver.lock()) {
      const auto token = [[identifier substringFromIndex:prefix.length] longLongValue];
      emit target->finished(token, [response.actionIdentifier isEqualToString:UNNotificationDefaultActionIdentifier]);
    }
  }
  completion();
}

@end

namespace tray_qt {
  namespace {
    /** @brief Withdraw only requests created by this instance. */
    void withdraw(UNUserNotificationCenter *center, NSString *identifier) {
      [center removePendingNotificationRequestsWithIdentifiers:@[identifier]];
      [center removeDeliveredNotificationsWithIdentifiers:@[identifier]];
    }

    class MacNotifications final: public NotificationBackend {
    public:
      MacNotifications() {
        delegate->receiver = events;
        delegate->prefix = [NSUUID.UUID.UUIDString stringByAppendingString:@"-"];
      }

      bool show(quint64 token, const Message &message) override {
        // Command line tools lack a notification identity. Never replace the host app's delegate.
        if (!NSBundle.mainBundle.bundleIdentifier.length) {
          return false;
        }
        UNUserNotificationCenter *center = UNUserNotificationCenter.currentNotificationCenter;
        if (center.delegate && center.delegate != delegate) {
          return false;
        }
        center.delegate = delegate;

        UNMutableNotificationContent *content = [[UNMutableNotificationContent alloc] init];
        content.title = message.title.toNSString();
        content.body = message.text.toNSString();
        const std::shared_ptr<QTemporaryFile> image = notificationImage(message.icon, trayIcon);
        if (image) {
          NSURL *url = [NSURL fileURLWithPath:image->fileName().toNSString()];
          UNNotificationAttachment *attachment = [UNNotificationAttachment attachmentWithIdentifier:@"icon" URL:url options:nil error:nullptr];
          if (attachment) {
            content.attachments = @[attachment];
          }
        }

        NSString *identifier = identifierFor(token);
        UNNotificationRequest *request = [UNNotificationRequest requestWithIdentifier:identifier content:content trigger:nil];
        auto cancelled = std::make_shared<std::atomic_bool>(false);
        active.emplace(token, cancelled);
        const std::weak_ptr<NotificationEvents> receiver = events;
        [center addNotificationRequest:request
                 withCompletionHandler:^(NSError *error) {
                   // The system may still be copying the attachment until this point.
                   (void) image;
                   if (cancelled->load()) {
                     withdraw(center, identifier);
                   } else if (error) {
                     if (auto target = receiver.lock()) {
                       emit target->failed(token);
                     }
                   }
                 }];
        return true;
      }

#ifdef TRAY_ENABLE_TEST_HOOKS
      bool delivered(quint64 token) const override {
        NSString *identifier = identifierFor(token);
        dispatch_semaphore_t ready = dispatch_semaphore_create(0);
        __block bool found = false;
        [UNUserNotificationCenter.currentNotificationCenter getDeliveredNotificationsWithCompletionHandler:^(NSArray<UNNotification *> *notifications) {
          for (UNNotification *notification in notifications) {
            if ([notification.request.identifier isEqualToString:identifier]) {
              found = true;
              break;
            }
          }
          dispatch_semaphore_signal(ready);
        }];
        return dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) == 0 && found;
      }
#endif

      void close(quint64 token) override {
        auto entry = active.extract(token);
        if (!entry.empty()) {
          entry.mapped()->store(true);
          UNUserNotificationCenter *center = UNUserNotificationCenter.currentNotificationCenter;
          withdraw(center, identifierFor(token));
          if (active.empty() && center.delegate == delegate) {
            center.delegate = nil;
          }
        }
      }

    private:
      NSString *identifierFor(quint64 token) const {
        return [delegate->prefix stringByAppendingString:QString::number(token).toNSString()];
      }

      LBTrayNotificationDelegate *delegate = [[LBTrayNotificationDelegate alloc] init];
      std::map<quint64, std::shared_ptr<std::atomic_bool>> active;
    };
  }  // namespace

  std::unique_ptr<NotificationBackend> createNotificationBackend() {
    return std::make_unique<MacNotifications>();
  }
}  // namespace tray_qt
