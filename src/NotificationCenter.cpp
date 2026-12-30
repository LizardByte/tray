/**
 * @file src/NotificationCenter.cpp
 * @brief Route clicks and withdrawals without retaining caller-owned strings.
 */
#include "NotificationCenter.h"

#include <utility>

namespace tray_qt {
#if !defined(TRAY_HAS_DBUS) && !defined(TRAY_HAS_WINRT) && !defined(__APPLE__)
  std::unique_ptr<NotificationBackend> createNotificationBackend() {
    return {};
  }
#endif

  NotificationCenter::NotificationCenter(std::unique_ptr<NotificationBackend> platform):
      backend(std::move(platform)) {
    if (backend) {
      connect(backend->events.get(), &NotificationEvents::finished, this, &NotificationCenter::finish, Qt::QueuedConnection);
      connect(backend->events.get(), &NotificationEvents::failed, this, &NotificationCenter::fallback, Qt::QueuedConnection);
    }
  }

  tray_notification_id NotificationCenter::post(const tray_notification &notification) {
    const tray_notification_id id = ++sequence;
    deliver(id, notification);
    return id;
  }

  bool NotificationCenter::update(tray_notification_id id, const tray_notification &notification) {
    if (!close(id)) {
      return false;
    }
    deliver(id, notification);
    return true;
  }

  void NotificationCenter::deliver(tray_notification_id id, const tray_notification &notification) {
    Message message {
      QString::fromUtf8(notification.title),
      QString::fromUtf8(notification.text),
      QString::fromUtf8(notification.icon),
      notification.lifetime == TRAY_NOTIFICATION_PERSISTENT,
      notification.cb != nullptr,
    };
    submit(id, message, [id, cb = notification.cb, context = notification.context]() {
      if (cb) {
        cb(id, context);
      }
    },
           true);
  }

  void NotificationCenter::legacy(const Message &message, std::function<void()> callback, bool native) {
    clearLegacy();
    submit(0, message, std::move(callback), native);
  }

  void NotificationCenter::submit(tray_notification_id id, const Message &message, std::function<void()> callback, bool native) {
    const auto token = ++sequence;
    entries.insert(id, Entry {token, message, std::move(callback)});
    if (!native || !backend || !backend->show(token, message)) {
      fallback(token);
    }
  }

  void NotificationCenter::fallback(quint64 token) {
    for (auto &entry : entries) {
      if (entry.token == token && !entry.fallback) {
        if (backend) {
          backend->close(token);
        }
        entry.fallback = true;
        // Retire the native token before exposing the fallback action.
        entry.token = ++sequence;
        emit showFallback(entry.message);
        return;
      }
    }
  }

  QMap<quint64, Message> NotificationCenter::fallbackMessages() const {
    QMap<quint64, Message> result;
    for (const auto &entry : entries) {
      if (entry.fallback) {
        result.insert(entry.token, entry.message);
      }
    }
    return result;
  }

  void NotificationCenter::finish(quint64 token, bool clicked) {
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
      if (it->token == token) {
        remove(it.key(), clicked);
        return;
      }
    }
  }

  void NotificationCenter::activate(tray_notification_id id) {
    remove(id, true);
  }

  void NotificationCenter::clearLegacy() {
    remove(0, false);
  }

  bool NotificationCenter::close(tray_notification_id id) {
    if (!id || !entries.contains(id)) {
      return false;
    }
    remove(id, false);
    return true;
  }

  void NotificationCenter::closeAll() {
    const auto ids = entries.keys();
    for (auto id : ids) {
      close(id);
    }
  }

  void NotificationCenter::shutdown() {
    clearLegacy();
    closeAll();
    if (backend) {
      backend->drain();
    }
  }

  void NotificationCenter::remove(tray_notification_id id, bool clicked) {
    if (!entries.contains(id)) {
      return;
    }
    // Remove first. A user callback may close another message or re-enter the tray API.
    const auto entry = entries.take(id);
    if (entry.fallback) {
      emit fallbackChanged();
    } else {
      backend->close(entry.token);
    }
    if (clicked && entry.callback) {
      entry.callback();
    }
  }
}  // namespace tray_qt
