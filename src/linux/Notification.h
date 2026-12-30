/**
 * @file src/linux/Notification.h
 * @brief Route freedesktop notifications on one session bus.
 */
#pragma once

#include "NotificationCenter.h"

#include <QDBusConnection>
#include <QHash>
#include <QTemporaryFile>

namespace tray_qt {
  /** @brief Match notifications to their service owner and desktop ID. */
  class Notification final: public QObject, public NotificationBackend {
    Q_OBJECT

  public:
    /**
     * @brief Listen for notification events on the supplied session bus.
     * @param connection Session bus to monitor.
     */
    explicit Notification(QDBusConnection connection);

    /**
     * @brief Send Notify asynchronously, including a default action for clickable messages.
     * @param token Unique delivery token.
     * @param message Content and action options.
     * @return True when the request was sent.
     */
    bool show(quint64 token, const Message &message) override;
    /**
     * @brief Withdraw a notification even if the service reply is still pending.
     * @param token Delivery to withdraw.
     */
    void close(quint64 token) override;
    /** @brief Give cancelled requests a bounded opportunity to return their desktop IDs. */
    void drain() override;

#ifdef TRAY_ENABLE_TEST_HOOKS
    bool delivered(quint64 token) const override {
      const auto it = deliveries.constFind(token);
      return it != deliveries.cend() && it->id != 0;
    }
#endif

  private slots:
    void onAction(uint id, const QString &action);
    void onClosed(uint id, uint reason);

  private:
    struct Delivery {
      uint id;
      bool clickable;
      QString owner;
      std::shared_ptr<QTemporaryFile> image;
    };

    enum class Stage {
      Preparing,
      Submitted,
    };

    bool discardIfStale(quint64 token, quint64 epoch, const QString &owner, Stage stage);
    void queryCapabilities(quint64 token, const Message &message, const QString &owner);
    void sendNotification(quint64 token, const Message &message, const Delivery &delivery, bool markup);
    void withdraw(const Delivery &delivery);
    void complete(uint id, bool clicked);
    QDBusConnection bus;
    bool listening;
    QString currentOwner;
    quint64 generation = 0;
    QHash<quint64, Delivery> deliveries;
  };
}  // namespace tray_qt
