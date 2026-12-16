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
  #include <QDBusVirtualObject>
  #include <QElapsedTimer>
  #include <QEventLoop>
  #include <QGuiApplication>
  #include <QProcess>
  #include <QStandardPaths>

  // local includes
  #include "src/linux/Notification.h"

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
    uint id = 0;
    QVariantList arguments;

    QString introspect(const QString &) const override {
      return {};
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override {
      if (message.member() != "Notify") {
        return false;
      }
      if (reject) {
        return connection.send(message.createErrorReply(QDBusError::Failed, "Notification rejected"));
      }
      arguments = message.arguments();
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

TEST(LinuxNotificationTest, RoutesOnlyTheCurrentDefaultActionOnAPrivateBus) {
  const auto executable = QStandardPaths::findExecutable("dbus-daemon");
  if (executable.isEmpty()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }

  int argc = 3;
  std::string name = "tray-test";
  std::string platform = "-platform";
  std::string offscreen = "offscreen";
  std::array<char *, 4> argv {name.data(), platform.data(), offscreen.data(), nullptr};
  std::unique_ptr<QGuiApplication> app;
  if (!QCoreApplication::instance()) {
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
  int clicks = 0;
  int dismissed = 0;
  int fallbacks = 0;
  QObject::connect(&notification, &tray_qt::Notification::activated, [&clicks]() {
    ++clicks;
  });
  QObject::connect(&notification, &tray_qt::Notification::dismissed, [&dismissed]() {
    ++dismissed;
  });
  const auto send = [&notification, &fallbacks]() {
    notification.show("Pairing", "One & two", "mail-message-new", 10000, [&fallbacks]() {
      ++fallbacks;
    });
  };
  const auto delivered = [&notification]() {
    return notification.findChild<QDBusPendingCallWatcher *>() == nullptr;
  };
  const auto click = [&server](uint id, const QString &key) {
    auto signal = QDBusMessage::createSignal(path, service, "ActionInvoked");
    EXPECT_TRUE(server.send(signal << id << key));
  };

  send();
  ASSERT_TRUE(waitFor(delivered));
  ASSERT_EQ(handler.id, 1u);
  ASSERT_EQ(handler.arguments.size(), 8);
  EXPECT_EQ(handler.arguments.at(2).toString(), "mail-message-new");
  EXPECT_EQ(handler.arguments.at(3).toString(), "Pairing");
  EXPECT_EQ(handler.arguments.at(4).toString(), "One &amp; two");
  const auto actions = handler.arguments.at(5).toStringList();
  ASSERT_EQ(actions.size(), 2);
  EXPECT_EQ(actions.front(), "default");
  EXPECT_EQ(handler.arguments.at(7).toInt(), 10000);

  send();
  ASSERT_TRUE(waitFor(delivered));
  ASSERT_EQ(handler.id, 2u);
  click(1, "default");
  click(2, "other");
  auto close = QDBusMessage::createSignal(path, service, "NotificationClosed");
  ASSERT_TRUE(server.send(close << 2u << 2u));
  click(2, "default");
  ASSERT_TRUE(waitFor([&dismissed]() {
    return dismissed == 1;
  }));
  EXPECT_EQ(clicks, 0);
  EXPECT_FALSE(notification.active());

  send();
  ASSERT_TRUE(waitFor(delivered));
  click(3, "default");
  click(3, "default");
  ASSERT_TRUE(waitFor([&clicks]() {
    return clicks == 1;
  }));
  EXPECT_FALSE(notification.active());

  send();
  notification.clear();
  ASSERT_TRUE(waitFor(delivered));
  EXPECT_FALSE(notification.active());
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(fallbacks, 0);

  handler.reject = true;
  send();
  ASSERT_TRUE(waitFor(delivered));
  EXPECT_EQ(fallbacks, 1);
  EXPECT_FALSE(notification.active());

  handler.reject = false;
  send();
  ASSERT_TRUE(waitFor(delivered));
  EXPECT_TRUE(notification.active());
  ASSERT_TRUE(server.unregisterService(service));
  ASSERT_TRUE(waitFor([&dismissed]() {
    return dismissed == 2;
  }));
  EXPECT_FALSE(notification.active());
}

TEST(LinuxNotificationTest, FallsBackImmediatelyWithoutABus) {
  tray_qt::Notification notification(QDBusConnection("tray-test-disconnected"));
  bool fallback = false;
  notification.show("Title", "Body", {}, 10000, [&fallback]() {
    fallback = true;
  });
  EXPECT_TRUE(fallback);
  EXPECT_FALSE(notification.active());
}
#endif
