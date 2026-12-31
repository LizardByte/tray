/**
 * @file src/NotificationCenter.h
 * @brief Manage independent notifications and the single legacy tray message.
 */
#pragma once

#include "tray.h"

#include <functional>
#include <memory>
#include <QIcon>
#include <QMap>
#include <QObject>
#include <QString>

namespace tray_qt {
  /** @brief Owned snapshot of one delivery. Only the center retains caller callbacks. */
  struct Message {
    QString title;  ///< Summary.
    QString text;  ///< Plain body text.
    QString icon;  ///< File path or theme name.
    bool persistent = false;  ///< Request no automatic expiry.
    bool clickable = false;  ///< Include an activation action.
    bool legacy = false;  ///< Use the original tray_update lifetime.
  };

  /** @brief Thread-safe event destination shared with native completion handlers. */
  class NotificationEvents final: public QObject {
    Q_OBJECT
  signals:
    /** @brief The desktop reported activation or dismissal for this delivery. */
    void finished(quint64 token, bool clicked);
    /** @brief The desktop could not deliver this message. */
    void failed(quint64 token);
  };

  /** @brief Platform interface. Each presentation has a unique, non-reusable token. */
  class NotificationBackend {
  public:
    virtual ~NotificationBackend() = default;

    /**
     * @brief Submit a snapshot or return false to use the Qt fallback.
     * @param token Unique delivery token.
     * @param message Content to send.
     * @return True if the backend accepted the request.
     */
    virtual bool show(quint64 token, const Message &message) = 0;
    /**
     * @brief Withdraw this delivery, including any outstanding asynchronous request.
     * @param token Delivery to cancel.
     */
    virtual void close(quint64 token) = 0;

    /** @brief Finish pending withdrawals before the tray event loop stops. */
    virtual void drain() {
      // Most backends can withdraw immediately without waiting for a notification ID.
    }

#ifdef TRAY_ENABLE_TEST_HOOKS
    /**
     * @brief Check whether the desktop has acknowledged this delivery.
     * @param token Delivery to look up.
     * @return True once the desktop has a matching notification.
     */
    virtual bool delivered(quint64 token) const = 0;
#endif

    QIcon trayIcon;  ///< Current artwork for unresolved notification icon names.
    std::shared_ptr<NotificationEvents> events = std::make_shared<NotificationEvents>();  ///< Event relay for asynchronous delivery.
  };

  /**
   * @brief Create the platform backend when available.
   * @return A backend or nullptr for Qt-only delivery.
   */
  std::unique_ptr<NotificationBackend> createNotificationBackend();

  /** @brief Own callback lifetimes on the tray thread, independently of native identifiers. */
  class NotificationCenter final: public QObject {
    Q_OBJECT

  public:
    /**
     * @brief Attach to the platform delivery service.
     * @param backend Platform notification adapter, if available.
     */
    explicit NotificationCenter(std::unique_ptr<NotificationBackend> backend);

    /**
     * @brief Update the fallback artwork for native notifications.
     * @param icon Current tray icon.
     */
    void setTrayIcon(const QIcon &icon) {
      if (backend) {
        backend->trayIcon = icon;
      }
    }

    /**
     * @brief Whether a native backend was built for this platform.
     * @return True when native delivery can be attempted.
     */
    bool hasBackend() const {
      return backend != nullptr;
    }

#ifdef TRAY_ENABLE_TEST_HOOKS
    /**
     * @brief Inspect the current delivery, including asynchronous failure and replacement.
     * @param id Public handle.
     * @return One for native delivery, zero while pending, or -1 for fallback or an inactive handle.
     */
    int nativeStatus(tray_notification_id id) const {
      const auto it = entries.constFind(id);
      if (it == entries.cend() || it->fallback || !backend) {
        return -1;
      }
      return backend->delivered(it->token) ? 1 : 0;
    }
#endif

    /**
     * @brief Post a new message and return its public handle.
     * @param notification Message and optional activation callback.
     * @return New nonzero handle.
     */
    tray_notification_id post(const tray_notification &notification);
    /**
     * @brief Replace a live message without changing the public handle.
     * @param id Public handle to keep.
     * @param notification Replacement content and callback.
     * @return True if the handle was valid.
     */
    bool update(tray_notification_id id, const tray_notification &notification);
    /**
     * @brief Close a live message and discard its callback.
     * @param id Independent notification to withdraw.
     * @return True if the handle was valid.
     */
    bool close(tray_notification_id id);
    /** @brief Close only independent notifications. */
    void closeAll();
    /** @brief Retire all messages and finish outstanding withdrawals on tray exit. */
    void shutdown();
    /**
     * @brief Replace the legacy message, using native delivery for Linux actions and KDE icons.
     * @param message Snapshot of the tray fields.
     * @param callback Single-use activation callback.
     * @param native Try the native service before Qt.
     */
    void legacy(const Message &message, std::function<void()> callback, bool native);
    /** @brief Cancel the legacy message. */
    void clearLegacy();
    /**
     * @brief Activate the requested message once. Zero selects the legacy message.
     * @param id Public handle or zero for the legacy message.
     */
    void activate(tray_notification_id id);
    /**
     * @brief Return active Qt fallback messages by delivery token.
     * @return The messages available from the tray menu.
     */
    QMap<quint64, Message> fallbackMessages() const;
    /**
     * @brief Complete a delivery only if it has not been replaced or cancelled.
     * @param token Delivery reported by the platform or fallback menu.
     * @param clicked Whether to invoke the callback.
     */
    void finish(quint64 token, bool clicked);

  signals:
    /** @brief Display the fallback balloon for a message. */
    void showFallback(const Message &message);
    /** @brief Refresh the fallback menu after a withdrawal. */
    void fallbackChanged();

  private:
    struct Entry {
      quint64 token;
      Message message;
      std::function<void()> callback;
      bool fallback = false;
    };

    void deliver(tray_notification_id id, const tray_notification &notification);
    void submit(tray_notification_id id, const Message &message, std::function<void()> callback, bool native);
    void fallback(quint64 token);
    void remove(tray_notification_id id, bool clicked);

    std::unique_ptr<NotificationBackend> backend;
    QMap<tray_notification_id, Entry> entries;
    quint64 sequence = 0;
  };
}  // namespace tray_qt
