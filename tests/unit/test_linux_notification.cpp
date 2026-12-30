#ifdef TRAY_HAS_DBUS
  // test includes
  #include "tests/conftest.cpp"

  // standard includes
  #include <array>
  #include <memory>
  #include <string>

  // qt includes
  #include <QDBusError>
  #include <QDBusMessage>
  #include <QDBusPendingCallWatcher>
  #include <QDBusVirtualObject>
  #include <QElapsedTimer>
  #include <QEventLoop>
  #include <QFileInfo>
  #include <QGuiApplication>
  #include <QImage>
  #include <QPixmap>
  #include <QProcess>
  #include <QStandardPaths>
  #include <QUrl>

  // local includes
  #include "src/linux/Notification.h"
  #include "src/tray_qt.h"

namespace {
  const auto service = QStringLiteral("org.freedesktop.Notifications");
  const auto path = QStringLiteral("/org/freedesktop/Notifications");

  // A private session keeps the test away from the user's notification daemon.
  class PrivateBus {
  public:
    QProcess daemon;

    ~PrivateBus() {
      QDBusConnection::disconnectFromBus("tray-test-client");
      QDBusConnection::disconnectFromBus("tray-test-server");
      daemon.terminate();
      daemon.waitForFinished(2000);
    }
  };

  class NotificationServer final: public QDBusVirtualObject {
  public:
    bool reject = false;
    bool receivedArtwork = false;
    uint id = 0;
    QList<uint> withdrawn;
    QVariantList arguments;

    QString introspect(const QString &) const override {
      return {};
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override {
      if (message.member() == "CloseNotification") {
        withdrawn.append(message.arguments().front().toUInt());
        return true;
      }
      if (message.member() != "Notify") {
        return false;
      }
      if (reject) {
        return connection.send(message.createErrorReply(QDBusError::Failed, "Notification rejected"));
      }
      arguments = message.arguments();
      receivedArtwork = QFileInfo::exists(arguments.at(2).toUrl().toLocalFile());
      return connection.send(message.createReply(QVariant::fromValue(++id)));
    }
  };

  template<typename Predicate>
  bool waitFor(Predicate ready) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ready() && elapsed.elapsed() < 2000) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return ready();
  }
}  // namespace

TEST(LinuxNotificationTest, RoutesIndependentDefaultActionsOnAPrivateBus) {
  const auto executable = QStandardPaths::findExecutable("dbus-daemon");
  if (executable.isEmpty()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }

  int argc = 1;
  std::string name = "tray-test";
  std::array<char *, 2> argv {name.data(), nullptr};
  std::unique_ptr<QGuiApplication> app;
  if (!QCoreApplication::instance()) {
    // Qt caches icon theme settings from the first GUI application in the process.
    tray_qt::configure_platform();
    app = std::make_unique<QGuiApplication>(argc, argv.data());
  }
  PrivateBus session;
  session.daemon.start(executable, {"--session", "--nofork", "--print-address=1"});
  ASSERT_TRUE(session.daemon.waitForReadyRead(2000));
  const auto address = QString::fromUtf8(session.daemon.readLine().trimmed());
  auto server = QDBusConnection::connectToBus(address, "tray-test-server");
  const auto client = QDBusConnection::connectToBus(address, "tray-test-client");
  NotificationServer handler;
  ASSERT_TRUE(server.registerVirtualObject(path, &handler));
  ASSERT_TRUE(server.registerService(service));

  tray_qt::Notification notification(client);
  QList<quint64> clicks;
  QList<quint64> dismissed;
  QList<quint64> fallbacks;
  QObject::connect(notification.events.get(), &tray_qt::NotificationEvents::finished, [&clicks, &dismissed](quint64 token, bool clicked) {
    (clicked ? clicks : dismissed).append(token);
  });
  QObject::connect(notification.events.get(), &tray_qt::NotificationEvents::failed, [&fallbacks](quint64 token) {
    fallbacks.append(token);
  });
  tray_qt::Message message {"Pairing", "One & two", "tray-test-daemon-only", false, true, true};
  const auto delivered = [&notification]() {
    return notification.findChild<QDBusPendingCallWatcher *>() == nullptr;
  };
  const auto click = [&server](uint id, const QString &key) {
    auto signal = QDBusMessage::createSignal(path, service, "ActionInvoked");
    EXPECT_TRUE(server.send(signal << id << key));
  };

  ASSERT_TRUE(notification.show(11, message));
  EXPECT_FALSE(notification.delivered(11));
  ASSERT_TRUE(waitFor(delivered));
  ASSERT_EQ(handler.id, 1u);
  EXPECT_TRUE(notification.delivered(11));
  ASSERT_EQ(handler.arguments.size(), 8);
  EXPECT_EQ(handler.arguments.at(2).toString(), "tray-test-daemon-only");
  EXPECT_EQ(handler.arguments.at(3).toString(), "Pairing");
  EXPECT_EQ(handler.arguments.at(4).toString(), "One &amp; two");
  const auto actions = handler.arguments.at(5).toStringList();
  ASSERT_EQ(actions.size(), 2);
  EXPECT_EQ(actions.front(), "default");
  EXPECT_EQ(handler.arguments.at(7).toInt(), 10000);

  message.legacy = false;
  message.persistent = true;
  message.icon = "icon.ico";
  ASSERT_TRUE(notification.show(12, message));
  ASSERT_TRUE(waitFor(delivered));
  ASSERT_EQ(handler.id, 2u);
  const auto artwork = handler.arguments.at(2).toUrl().toLocalFile();
  ASSERT_FALSE(QImage(artwork, "PNG").isNull());
  message.icon.clear();
  EXPECT_EQ(handler.arguments.at(7).toInt(), 0);
  click(88, "default");
  click(2, "other");
  click(1, "default");
  click(1, "default");
  ASSERT_TRUE(waitFor([&clicks]() {
    return !clicks.isEmpty();
  }));
  EXPECT_EQ(clicks, QList<quint64> {11});
  EXPECT_FALSE(notification.delivered(11));

  auto close = QDBusMessage::createSignal(path, service, "NotificationClosed");
  ASSERT_TRUE(server.send(close << 2u << 2u));
  click(2, "default");
  ASSERT_TRUE(waitFor([&dismissed]() {
    return !dismissed.isEmpty();
  }));
  EXPECT_EQ(dismissed, QList<quint64> {12});
  EXPECT_FALSE(QFileInfo::exists(artwork));

  message.clickable = false;
  message.persistent = false;
  notification.trayIcon = QIcon("icon.png");
  message.icon = "tray-test-missing-icon";
  ASSERT_TRUE(notification.show(13, message));
  ASSERT_TRUE(waitFor(delivered));
  const QImage fallback(handler.arguments.at(2).toUrl().toLocalFile());
  ASSERT_FALSE(fallback.isNull());
  EXPECT_EQ(fallback.convertToFormat(QImage::Format_ARGB32_Premultiplied), notification.trayIcon.pixmap(128, 128).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied));
  EXPECT_EQ(handler.arguments.at(7).toInt(), -1);
  EXPECT_TRUE(handler.arguments.at(5).toStringList().isEmpty());
  click(3, "default");
  message.icon = "icon.ico";
  ASSERT_TRUE(notification.show(14, message));
  notification.close(14);
  ASSERT_TRUE(waitFor([&handler]() {
    return handler.withdrawn.contains(4u);
  }));
  EXPECT_TRUE(handler.receivedArtwork);
  message.icon.clear();
  EXPECT_EQ(clicks.size(), 1);
  EXPECT_TRUE(handler.withdrawn.contains(1u));
  EXPECT_FALSE(handler.withdrawn.contains(2u));
  EXPECT_EQ(handler.withdrawn.size(), 2);
  notification.close(13);
  ASSERT_TRUE(waitFor([&handler]() {
    return handler.withdrawn.contains(3u);
  }));
  EXPECT_TRUE(fallbacks.isEmpty());

  handler.reject = true;
  ASSERT_TRUE(notification.show(15, message));
  ASSERT_TRUE(notification.show(16, message));
  notification.close(16);
  ASSERT_TRUE(waitFor(delivered));
  EXPECT_EQ(fallbacks, QList<quint64> {15});

  handler.reject = false;
  ASSERT_TRUE(notification.show(17, message));
  ASSERT_TRUE(notification.show(18, message));
  ASSERT_TRUE(waitFor(delivered));
  EXPECT_TRUE(handler.arguments.at(2).toString().isEmpty());
  ASSERT_TRUE(server.unregisterService(service));
  ASSERT_TRUE(waitFor([&dismissed]() {
    return dismissed.size() == 3;
  }));
  EXPECT_TRUE(dismissed.contains(17));
  EXPECT_TRUE(dismissed.contains(18));
  EXPECT_EQ(clicks.size(), 1);
}

TEST(LinuxNotificationTest, FallsBackImmediatelyWithoutABus) {
  tray_qt::Notification notification(QDBusConnection("tray-test-disconnected"));
  EXPECT_FALSE(notification.show(1, {"Title", "Body", {}}));
}
#endif
