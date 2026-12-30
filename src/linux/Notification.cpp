/**
 * @file src/linux/Notification.cpp
 * @brief Clickable desktop notifications for the Linux tray.
 */
// standard includes
#include <utility>

// qt includes
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDeadlineTimer>
#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QThread>
#include <QUrl>

// local includes
#include "Notification.h"
#include "NotificationImage.h"

namespace {
  const auto service = QStringLiteral("org.freedesktop.Notifications");
  const auto path = QStringLiteral("/org/freedesktop/Notifications");
  const auto defaultAction = QStringLiteral("default");

  QVariantMap notificationHints() {
    auto desktop = QGuiApplication::desktopFileName();
    if (const auto suffix = QStringLiteral(".desktop"); desktop.endsWith(suffix)) {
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
  std::unique_ptr<NotificationBackend> createNotificationBackend() {
    return std::make_unique<Notification>(QDBusConnection::sessionBus());
  }

  Notification::Notification(QDBusConnection connection):
      bus(std::move(connection)) {
    listening = bus.connect(service, path, service, QStringLiteral("ActionInvoked"), this, SLOT(onAction(uint, QString))) &&
                bus.connect(service, path, service, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
    // IDs are local to one notification daemon and may be reused after a restart.
    auto *watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &oldOwner, const QString &newOwner) {
      currentOwner = newOwner;
      if (oldOwner.isEmpty()) {
        return;
      }
      ++generation;
      // An outstanding lookup may already refer to the replacement daemon.
      for (auto it = deliveries.begin(); it != deliveries.end();) {
        if (!it->id || (!it->owner.isEmpty() && it->owner != oldOwner)) {
          ++it;
          continue;
        }
        const auto token = it.key();
        it = deliveries.erase(it);
        emit events->finished(token, false);
      }
    });
  }

  bool Notification::show(quint64 token, const Message &message) {
    if (!listening || !bus.isConnected()) {
      return false;
    }

    // The daemon cannot see application-specific Qt themes and may lack an ICO decoder.
    // Convert those icons with the same fallback artwork as the other platforms.
    QFileInfo file(message.icon);
    std::shared_ptr<QTemporaryFile> image;
    if (!file.isFile() || file.suffix().compare(QStringLiteral("ico"), Qt::CaseInsensitive) == 0) {
      image = notificationImage(message.icon, trayIcon);
      if (image) {
        file.setFile(image->fileName());
      }
    }
    auto content = message;
    if (file.isFile()) {
      content.icon = QUrl::fromLocalFile(file.absoluteFilePath()).toString(QUrl::FullyEncoded);
    }
    deliveries.insert(token, Delivery {0, message.clickable, {}, std::move(image)});

    // Qt can omit the sender on method replies. Resolve the destination before
    // posting so both Notify and CloseNotification go to the same daemon.
    auto lookup = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"), QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetNameOwner"));
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(lookup << service), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, token, content, epoch = generation](QDBusPendingCallWatcher *reply) {
      reply->deleteLater();
      auto it = deliveries.find(token);
      if (it == deliveries.end()) {
        return;
      }
      // An unowned service can still be activated by calling its well-known name.
      const QDBusPendingReply<QString> result = *reply;
      const auto owner = result.isValid() ? result.value() : QString();
      if (discardIfStale(token, epoch, owner, Stage::Preparing)) {
        return;
      }
      it->owner = owner;
      queryCapabilities(token, content, owner);
    });
    return true;
  }

  bool Notification::discardIfStale(quint64 token, quint64 epoch, const QString &owner, Stage stage) {
    if (epoch == generation || (!owner.isEmpty() && owner == currentOwner)) {
      return false;
    }
    // Only unsent messages need a fallback. The old daemon may already have shown a submitted one.
    if (deliveries.remove(token)) {
      if (stage == Stage::Preparing) {
        emit events->failed(token);
      } else {
        emit events->finished(token, false);
      }
    }
    return true;
  }

  void Notification::queryCapabilities(quint64 token, const Message &message, const QString &owner) {
    const auto query = QDBusMessage::createMethodCall(owner.isEmpty() ? service : owner, path, service, QStringLiteral("GetCapabilities"));
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(query), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, token, message, epoch = generation](QDBusPendingCallWatcher *reply) {
      reply->deleteLater();
      auto it = deliveries.find(token);
      if (it == deliveries.end() || discardIfStale(token, epoch, it->owner, Stage::Preparing)) {
        return;
      }
      // Some servers accept Notify but silently ignore actions. Keep those callbacks in the tray menu.
      const QDBusPendingReply<QStringList> result = *reply;
      if (result.isValid() && message.clickable && !result.value().contains(QStringLiteral("actions"))) {
        deliveries.erase(it);
        emit events->failed(token);
        return;
      }
      // Preserve best-effort delivery if the server cannot answer GetCapabilities.
      const bool markup = result.isError() || result.value().contains(QStringLiteral("body-markup"));
      sendNotification(token, message, it.value(), markup);
    });
  }

  void Notification::sendNotification(quint64 token, const Message &message, const Delivery &delivery, bool markup) {
    QStringList actions;
    if (message.clickable) {
      actions << defaultAction << tr("Open");
    }
    // Zero requests no expiration. The desktop chooses the duration for -1.
    const int requestedTimeout = message.persistent ? 0 : -1;
    const int timeout = message.legacy ? 10000 : requestedTimeout;
    const auto &destination = delivery.owner.isEmpty() ? service : delivery.owner;
    auto request = QDBusMessage::createMethodCall(destination, path, service, QStringLiteral("Notify"));
    request << QGuiApplication::applicationDisplayName() << 0u << message.icon << message.title
            << (markup ? message.text.toHtmlEscaped() : message.text) << actions << notificationHints() << timeout;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
    // Keep artwork alive even if the caller cancels before the daemon reads it.
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, token, epoch = generation, delivery](QDBusPendingCallWatcher *reply) {
      reply->deleteLater();
      if (discardIfStale(token, epoch, delivery.owner, Stage::Submitted)) {
        return;
      }
      const QDBusPendingReply<uint> result = *reply;
      if (result.isError() || result.value() == 0) {
        if (deliveries.remove(token)) {
          emit events->failed(token);
        }
        return;
      }
      auto it = deliveries.find(token);
      if (it == deliveries.end()) {
        withdraw({result.value(), false, delivery.owner, {}});
        return;
      }
      it->id = result.value();
    });
  }

  void Notification::withdraw(const Delivery &delivery) {
    if (delivery.id != 0) {
      const auto &destination = delivery.owner.isEmpty() ? service : delivery.owner;
      auto request = QDBusMessage::createMethodCall(destination, path, service, QStringLiteral("CloseNotification"));
      bus.call(request << delivery.id, QDBus::NoBlock);
    }
  }

  void Notification::close(quint64 token) {
    if (deliveries.contains(token)) {
      withdraw(deliveries.take(token));
    }
  }

  void Notification::drain() {
    // Include requests cancelled before shutdown. Use one deadline for all of
    // them and only dispatch the watchers' completions, never unrelated UI work.
    QDeadlineTimer deadline(1000);
    const auto requests = findChildren<QDBusPendingCallWatcher *>();
    for (auto *request : requests) {
      while (!request->isFinished() && !deadline.hasExpired()) {
        QThread::msleep(5);
      }
      if (request->isFinished()) {
        request->waitForFinished();
      } else {
        qWarning() << "Timed out waiting for a notification ID during tray shutdown";
      }
    }
  }

  void Notification::complete(uint id, bool clicked) {
    for (auto it = deliveries.begin(); it != deliveries.end(); ++it) {
      if (id != 0 && it->id == id && (!clicked || it->clickable)) {
        const auto token = it.key();
        // Dunst can leave an activated notification visible. Retire it before
        // the callback so a second action reaches the next message.
        if (clicked) {
          withdraw(it.value());
        }
        deliveries.erase(it);
        emit events->finished(token, clicked);
        return;
      }
    }
  }

  void Notification::onAction(uint id, const QString &action) {
    if (action == defaultAction) {
      complete(id, true);
    }
  }

  void Notification::onClosed(uint id, uint) {
    complete(id, false);
  }
}  // namespace tray_qt
