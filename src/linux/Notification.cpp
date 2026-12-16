/**
 * @file src/linux/Notification.cpp
 * @brief Clickable desktop notifications for the Linux tray.
 */
// standard includes
#include <utility>

// qt includes
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QFileInfo>
#include <QGuiApplication>
#include <QUrl>

// local includes
#include "Notification.h"

namespace {
  const auto service = QStringLiteral("org.freedesktop.Notifications");
  const auto path = QStringLiteral("/org/freedesktop/Notifications");
  const auto defaultAction = QStringLiteral("default");

  QVariantMap notificationHints() {
    auto desktop = QGuiApplication::desktopFileName();
    const auto suffix = QStringLiteral(".desktop");
    if (desktop.endsWith(suffix)) {
      desktop.chop(suffix.size());
    }
    QVariantMap hints;
    if (!desktop.isEmpty()) {
      hints.insert(QStringLiteral("desktop-entry"), desktop);
    }
    return hints;
  }
}  // namespace

namespace tray_qt {
  Notification::Notification(QDBusConnection connection):
      bus(std::move(connection)) {
    listening = bus.connect(service, path, service, QStringLiteral("ActionInvoked"), this, SLOT(onAction(uint, QString))) &&
                bus.connect(service, path, service, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
    // IDs are local to one notification daemon and may be reused after a restart.
    auto *watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &oldOwner, const QString &) {
      if (!oldOwner.isEmpty() && active()) {
        clear();
        emit dismissed();
      }
    });
  }

  void Notification::show(const QString &title, const QString &body, const QString &icon, int timeout, std::function<void()> fallback) {
    clear();
    if (!listening || !bus.isConnected()) {
      fallback();
      return;
    }

    // Plasma needs an explicit default action to make the notification body clickable.
    const QFileInfo file(icon);
    const auto appIcon = file.isFile() ? QUrl::fromLocalFile(file.absoluteFilePath()).toString(QUrl::FullyEncoded) : icon;
    auto request = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Notify"));
    request << QGuiApplication::applicationDisplayName() << 0u << appIcon << title << body.toHtmlEscaped()
            << QStringList {defaultAction, tr("Open")} << notificationHints() << timeout;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
    pending = watcher;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, fallback = std::move(fallback)](QDBusPendingCallWatcher *reply) {
      reply->deleteLater();
      if (reply != pending) {
        return;
      }
      pending = nullptr;
      const QDBusPendingReply<uint> result = *reply;
      if (result.isError() || result.value() == 0) {
        fallback();
        return;
      }
      currentId = result.value();
    });
  }

  void Notification::clear() {
    pending = nullptr;
    currentId = 0;
  }

  bool Notification::active() const {
    return pending || currentId != 0;
  }

  void Notification::onAction(uint id, const QString &action) {
    if (action == defaultAction && id != 0 && id == currentId) {
      clear();
      emit activated();
    }
  }

  void Notification::onClosed(uint id, uint) {
    if (id != 0 && id == currentId) {
      clear();
      emit dismissed();
    }
  }
}  // namespace tray_qt
