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
      // A call posted before this signal was dispatched may already have reached
      // the replacement daemon. Its reply will identify the actual owner.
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
    const auto icon = file.isFile() ? QUrl::fromLocalFile(file.absoluteFilePath()).toString(QUrl::FullyEncoded) : message.icon;
    QStringList actions;
    if (message.clickable) {
      actions << defaultAction << tr("Open");
    }
    // Zero requests no expiration. The desktop chooses the duration for -1.
    const int requestedTimeout = message.persistent ? 0 : -1;
    const int timeout = message.legacy ? 10000 : requestedTimeout;
    auto request = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Notify"));
    request << QGuiApplication::applicationDisplayName() << 0u << icon << message.title << message.text.toHtmlEscaped()
            << actions << notificationHints() << timeout;
    deliveries.insert(token, Delivery {0, message.clickable, {}, {}});
    // Keep the image until the daemon replies even if the caller cancels immediately.
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, token, epoch = generation, image = std::move(image)](QDBusPendingCallWatcher *reply) {
      reply->deleteLater();
      const QDBusPendingReply<uint> result = *reply;
      if (result.isError() || result.value() == 0) {
        if (deliveries.remove(token)) {
          emit events->failed(token);
        }
        return;
      }
      const auto owner = result.reply().service();
      if (epoch != generation && (owner.isEmpty() || owner != currentOwner)) {
        if (deliveries.remove(token)) {
          emit events->finished(token, false);
        }
        return;
      }
      auto it = deliveries.find(token);
      if (it == deliveries.end()) {
        // A cancellation raced the reply. Withdraw only from the daemon that issued this ID.
        withdraw({result.value(), false, owner, {}});
        return;
      }
      it->id = result.value();
      it->owner = owner;
      it->image = image;
    });
    return true;
  }

  void Notification::withdraw(const Delivery &delivery) {
    if (delivery.id != 0) {
      // Some Qt versions omit the sender for replies dispatched within one process.
      // Owner changes already invalidate deliveries and pending replies above.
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
