/**
 * @file src/linux/Notification.h
 * @brief Track a clickable freedesktop notification on the session bus.
 */
#pragma once

// standard includes
#include <functional>

// qt includes
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QObject>
#include <QString>

namespace tray_qt {
  /**
   * @brief Route only the current notification's default action to the tray.
   */
  class Notification final: public QObject {
    Q_OBJECT

  public:
    /**
     * @brief Listen for actions and dismissals from the notification service.
     * @param connection Session bus used for this tray.
     */
    explicit Notification(QDBusConnection connection);

    /**
     * @brief Send a notification without blocking the tray event loop.
     * @param title Notification summary.
     * @param body Plain notification text.
     * @param icon Icon file or theme name.
     * @param timeout Display duration in milliseconds.
     * @param fallback Show the message through Qt if the service is unavailable.
     */
    void show(const QString &title, const QString &body, const QString &icon, int timeout, std::function<void()> fallback);

    /**
     * @brief Ignore further replies and signals for the current message.
     */
    void clear();

    /**
     * @brief Check whether the current callback belongs to a D-Bus notification.
     * @return True while awaiting a reply or an action.
     */
    bool active() const;

  signals:
    /** @brief The user activated the default action. */
    void activated();
    /** @brief The notification was closed without activating it. */
    void dismissed();

  private slots:
    void onAction(uint id, const QString &action);
    void onClosed(uint id, uint reason);

  private:
    QDBusConnection bus;
    bool listening;
    QDBusPendingCallWatcher *pending = nullptr;  ///< Owned by this object until the reply arrives.
    uint currentId = 0;  ///< Server-assigned ID, valid only for this service owner.
  };
}  // namespace tray_qt
