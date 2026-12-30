#ifdef TRAY_HAS_DBUS
  // test includes
  #include "tests/conftest.cpp"

  // standard includes
  #include <array>
  #include <utility>

  // qt includes
  #include <QAction>
  #include <QApplication>
  #include <QCoreApplication>
  #include <QDBusError>
  #include <QDBusMessage>
  #include <QDBusPendingCallWatcher>
  #include <QDBusReply>
  #include <QDBusVariant>
  #include <QDBusVirtualObject>
  #include <QElapsedTimer>
  #include <QEventLoop>
  #include <QFileInfo>
  #include <QImage>
  #include <QMenu>
  #include <QPixmap>
  #include <QProcess>
  #include <QStandardPaths>
  #include <QTimer>
  #include <QUrl>

  // local includes
  #include "src/linux/Notification.h"

namespace {
  const auto service = QStringLiteral("org.freedesktop.Notifications");
  const auto path = QStringLiteral("/org/freedesktop/Notifications");

  // A private session keeps the test away from the user's notification daemon.
  class PrivateBus {
  public:
    QProcess daemon;
    QString address;

    bool start() {
      const auto executable = QStandardPaths::findExecutable("dbus-daemon");
      if (executable.isEmpty()) {
        return false;
      }
      daemon.start(executable, {"--session", "--nofork", "--print-address=1"});
      if (daemon.waitForReadyRead(2000)) {
        address = QString::fromUtf8(daemon.readLine().trimmed());
      }
      return true;
    }

    ~PrivateBus() {
      QDBusConnection::disconnectFromBus("tray-test-client");
      QDBusConnection::disconnectFromBus("tray-test-server");
      QDBusConnection::disconnectFromBus("tray-test-replacement");
      daemon.terminate();
      daemon.waitForFinished(2000);
    }
  };

  const auto watcherService = QStringLiteral("org.kde.StatusNotifierWatcher");
  const auto watcherPath = QStringLiteral("/StatusNotifierWatcher");

  class TrayHost final: public QDBusVirtualObject {
  public:
    QString introspect(const QString &) const override {
      return QStringLiteral(
        "<interface name=\"org.kde.StatusNotifierWatcher\">"
        "<property name=\"IsStatusNotifierHostRegistered\" type=\"b\" access=\"read\"/>"
        "<method name=\"RegisterStatusNotifierItem\"><arg direction=\"in\" type=\"s\"/></method>"
        "</interface>"
      );
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override {
      if (message.member() == "Get") {
        return connection.send(message.createReply(QVariant::fromValue(QDBusVariant(true))));
      }
      if (message.member() == "RegisterStatusNotifierItem") {
        return connection.send(message.createReply());
      }
      return false;
    }
  };

  class NotificationServer final: public QDBusVirtualObject {
  public:
    QStringList capabilities {"body", "body-markup", "actions"};
    bool delayCapabilities = false;
    bool rejectCapabilities = false;
    bool reject = false;
    bool rejectLegacy = false;
    uint independent = 0;
    QList<uint> pending;
    QList<QDBusMessage> pendingReplies;
    bool receivedArtwork = false;
    uint id = 0;
    QList<uint> withdrawn;
    QVariantList arguments;

    void releasePending(const QDBusConnection &connection) {
      for (const auto &reply : std::as_const(pendingReplies)) {
        EXPECT_TRUE(connection.send(reply));
      }
      pendingReplies.clear();
    }

    QString introspect(const QString &) const override {
      return {};
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override {
      if (message.member() == "GetCapabilities") {
        if (rejectCapabilities) {
          return connection.send(message.createErrorReply(QDBusError::UnknownMethod, "No capability query"));
        }
        const auto reply = message.createReply(QVariant::fromValue(capabilities));
        if (delayCapabilities) {
          message.setDelayedReply(true);
          pendingReplies.append(reply);
          return true;
        }
        return connection.send(reply);
      }
      if (message.member() == "ActivateIndependent" || message.member() == "ActivateUnrelated") {
        auto signal = QDBusMessage::createSignal(path, service, "ActionInvoked");
        const auto target = message.member() == "ActivateIndependent" ? independent : independent + 42u;
        EXPECT_TRUE(connection.send(signal << target << QStringLiteral("default")));
        return connection.send(message.createReply());
      }
      if (message.member() == "CountPending") {
        return connection.send(message.createReply(QVariant::fromValue(static_cast<int>(pending.size()))));
      }
      if (message.member() == "ReleasePending") {
        QTimer::singleShot(50, this, [this, connection]() {
          releasePending(connection);
        });
        return connection.send(message.createReply());
      }
      if (message.member() == "Sync") {
        return connection.send(message.createReply());
      }
      if (message.member() == "CloseNotification") {
        withdrawn.append(message.arguments().front().toUInt());
        return true;
      }
      if (message.member() != "Notify") {
        return false;
      }
      const auto title = message.arguments().at(3).toString();
      if (reject || (rejectLegacy && title == "Legacy" && !message.arguments().at(5).toStringList().isEmpty())) {
        return connection.send(message.createErrorReply(QDBusError::Failed, "Notification rejected"));
      }
      arguments = message.arguments();
      receivedArtwork = QFileInfo::exists(arguments.at(2).toUrl().toLocalFile());
      const auto number = ++id;
      const auto reply = message.createReply(QVariant::fromValue(number));
      if (title == "Pending") {
        message.setDelayedReply(true);
        pending.append(number);
        pendingReplies.append(reply);
        return true;
      }
      if (title == "Independent") {
        independent = number;
      }
      return connection.send(reply);
    }
  };

  template<typename Predicate>
  bool waitFor(Predicate ready, int timeout = 2000) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ready() && elapsed.elapsed() < timeout) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return ready();
  }
}  // namespace

/** @brief A daemon can accept Notify while silently ignoring actions or displaying literal markup. */
TEST(LinuxNotificationTest, RespectsServiceCapabilities) {
  PrivateBus session;
  if (!session.start()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }
  ASSERT_FALSE(session.address.isEmpty());
  auto server = QDBusConnection::connectToBus(session.address, "tray-test-server");
  const auto client = QDBusConnection::connectToBus(session.address, "tray-test-client");
  NotificationServer handler;
  handler.capabilities = QStringList {"body"};
  ASSERT_TRUE(server.registerVirtualObject(path, &handler));
  ASSERT_TRUE(server.registerService(service));

  auto backend = std::make_unique<tray_qt::Notification>(client);
  const auto settled = [native = backend.get()]() {
    return native->findChild<QDBusPendingCallWatcher *>() == nullptr;
  };
  tray_qt::NotificationCenter center(std::move(backend));
  tray_notification message {"Status", "Rock & Roll <demo>", nullptr, TRAY_NOTIFICATION_DEFAULT, nullptr, nullptr};
  const auto status = center.post(message);
  ASSERT_TRUE(waitFor(settled));
  ASSERT_EQ(center.nativeStatus(status), 1);
  EXPECT_EQ(handler.arguments.at(4).toString(), "Rock & Roll <demo>");

  tray_notification_id activated = 0;
  message.cb = [](tray_notification_id id, auto *context) {
    *static_cast<tray_notification_id *>(context) = id;
  };
  message.context = &activated;
  const auto clickable = center.post(message);
  ASSERT_TRUE(waitFor(settled));
  QCoreApplication::sendPostedEvents(&center, QEvent::MetaCall);
  EXPECT_EQ(handler.id, 1u);
  EXPECT_EQ(center.nativeStatus(clickable), -1);
  ASSERT_EQ(center.fallbackMessages().size(), 1);
  center.finish(center.fallbackMessages().firstKey(), true);
  EXPECT_EQ(activated, clickable);
  EXPECT_FALSE(center.close(clickable));

  // A cancelled request must not post a balloon when its capability reply arrives.
  handler.delayCapabilities = true;
  const auto cancelled = center.post(message);
  ASSERT_TRUE(waitFor([&handler]() {
    return !handler.pendingReplies.isEmpty();
  }));
  ASSERT_TRUE(center.close(cancelled));
  handler.releasePending(server);
  ASSERT_TRUE(waitFor(settled));
  EXPECT_TRUE(center.fallbackMessages().isEmpty());
  EXPECT_EQ(handler.id, 1u);

  // Keep best-effort native delivery for services that cannot report their capabilities.
  handler.delayCapabilities = false;
  handler.rejectCapabilities = true;
  const auto unknown = center.post(message);
  ASSERT_TRUE(waitFor(settled));
  ASSERT_EQ(center.nativeStatus(unknown), 1);
  EXPECT_EQ(handler.arguments.at(4).toString(), "Rock &amp; Roll &lt;demo&gt;");
  EXPECT_EQ(handler.arguments.at(5).toStringList().value(0), "default");
  center.shutdown();
}

/** @brief Closing a notification from an on-demand daemon must not dismiss a reused ID on its replacement. */
TEST(LinuxNotificationTest, ClosesOnDemandNotificationOnOriginalOwner) {
  PrivateBus session;
  if (!session.start()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }
  ASSERT_FALSE(session.address.isEmpty());
  auto server = QDBusConnection::connectToBus(session.address, "tray-test-server");
  auto replacement = QDBusConnection::connectToBus(session.address, "tray-test-replacement");
  const auto client = QDBusConnection::connectToBus(session.address, "tray-test-client");
  NotificationServer original;
  NotificationServer next;
  ASSERT_TRUE(server.registerVirtualObject(path, &original));
  ASSERT_TRUE(replacement.registerVirtualObject(path, &next));

  tray_qt::Notification notification(client);
  ASSERT_TRUE(notification.show(11, {"Pairing", "Click", {}, true, true}));

  // A blocking round trip orders the initial lookup before registration without pumping Qt.
  auto lookup = QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
  const auto reply = client.call(lookup << service, QDBus::Block, 2000);
  ASSERT_EQ(reply.errorName(), "org.freedesktop.DBus.Error.NameHasNoOwner");
  ASSERT_TRUE(server.registerService(service));
  ASSERT_TRUE(waitFor([&notification]() {
    return notification.delivered(11);
  }));
  ASSERT_EQ(original.id, 1u);

  // The new daemon reuses ID 1 before the tray processes the owner change.
  ASSERT_TRUE(server.unregisterService(service));
  ASSERT_TRUE(replacement.registerService(service));
  auto unrelated = QDBusMessage::createMethodCall(service, path, service, "Notify");
  unrelated << QStringLiteral("Other app") << 0u << QString() << QStringLiteral("Unrelated") << QStringLiteral("Status") << QStringList() << QVariantMap() << -1;
  ASSERT_TRUE(client.send(unrelated));
  notification.close(11);
  ASSERT_TRUE(waitFor([&original, &next]() {
    return next.id == 1 && (!original.withdrawn.isEmpty() || !next.withdrawn.isEmpty());
  }));
  EXPECT_EQ(original.withdrawn, QList<uint> {1u});
  EXPECT_TRUE(next.withdrawn.isEmpty());
}

/** @brief Keep unsent actions available without replaying submitted or cancelled messages. */
TEST(LinuxNotificationTest, FallsBackOnlyForUnsentMessagesOnServiceRestart) {
  PrivateBus session;
  if (!session.start()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }
  ASSERT_FALSE(session.address.isEmpty());
  auto server = QDBusConnection::connectToBus(session.address, "tray-test-server");
  auto replacement = QDBusConnection::connectToBus(session.address, "tray-test-replacement");
  const auto client = QDBusConnection::connectToBus(session.address, "tray-test-client");
  NotificationServer original;
  NotificationServer next;
  ASSERT_TRUE(server.registerVirtualObject(path, &original));
  ASSERT_TRUE(replacement.registerVirtualObject(path, &next));
  ASSERT_TRUE(server.registerService(service));

  auto backend = std::make_unique<tray_qt::Notification>(client);
  const auto settled = [native = backend.get()]() {
    return native->findChild<QDBusPendingCallWatcher *>() == nullptr;
  };
  QList<tray_notification_id> clicks;
  tray_qt::NotificationCenter center(std::move(backend));
  tray_notification message {"Pending", "Click", nullptr, TRAY_NOTIFICATION_PERSISTENT, [](tray_notification_id id, auto *context) {
                               static_cast<QList<tray_notification_id> *>(context)->append(id);
                             },
                             &clicks};

  // Hold one Notify reply, then two GetCapabilities replies from the same owner.
  const auto submitted = center.post(message);
  ASSERT_TRUE(waitFor([&original]() {
    return original.pending.size() == 1;
  }));
  original.delayCapabilities = true;
  message.title = "Pairing";
  const auto waiting = center.post(message);
  const auto cancelled = center.post(message);
  ASSERT_TRUE(waitFor([&original]() {
    return original.pendingReplies.size() == 3;
  }));
  ASSERT_TRUE(center.close(cancelled));

  ASSERT_TRUE(server.unregisterService(service));
  ASSERT_TRUE(replacement.registerService(service));
  original.releasePending(server);
  ASSERT_TRUE(waitFor(settled));
  QCoreApplication::sendPostedEvents(&center, QEvent::MetaCall);

  EXPECT_EQ(original.id, 1u);
  EXPECT_EQ(next.id, 0u);
  EXPECT_FALSE(center.close(submitted));
  EXPECT_TRUE(clicks.isEmpty());
  const auto fallback = center.fallbackMessages();
  ASSERT_EQ(fallback.size(), 1);
  EXPECT_EQ(fallback.first().title, "Pairing");
  center.finish(fallback.firstKey(), true);
  center.finish(fallback.firstKey(), true);
  EXPECT_EQ(clicks, QList<tray_notification_id> {waiting});
  EXPECT_TRUE(center.fallbackMessages().isEmpty());
}

TEST(LinuxNotificationTest, RoutesIndependentDefaultActionsOnAPrivateBus) {
  PrivateBus session;
  if (!session.start()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }
  ASSERT_FALSE(session.address.isEmpty());
  const auto &address = session.address;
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
  message.title = "Pending";
  ASSERT_TRUE(notification.show(14, message));
  ASSERT_TRUE(waitFor([&handler]() {
    return !handler.pending.isEmpty();
  }));
  notification.close(14);
  handler.releasePending(server);
  message.title = "Pairing";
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
  // The replacement accepts a post before Qt dispatches the old owner's departure.
  auto replacement = QDBusConnection::connectToBus(address, "tray-test-replacement");
  NotificationServer next;
  next.capabilities.removeOne("body-markup");
  ASSERT_TRUE(replacement.registerVirtualObject(path, &next));
  ASSERT_TRUE(server.unregisterService(service));
  ASSERT_TRUE(replacement.registerService(service));
  message.clickable = true;
  ASSERT_TRUE(notification.show(19, message));
  ASSERT_TRUE(waitFor([&dismissed]() {
    return dismissed.size() == 3;
  }));
  EXPECT_TRUE(dismissed.contains(17));
  EXPECT_TRUE(dismissed.contains(18));
  ASSERT_TRUE(waitFor(delivered));
  ASSERT_TRUE(notification.delivered(19));
  EXPECT_EQ(next.arguments.at(4).toString(), "One & two");
  auto action = QDBusMessage::createSignal(path, service, "ActionInvoked");
  ASSERT_TRUE(replacement.send(action << next.id << QStringLiteral("default")));
  EXPECT_TRUE(waitFor([&clicks]() {
    return clicks.contains(19);
  }));
  EXPECT_EQ(clicks.size(), 2);
}

namespace {
  // Avoid BaseTest here. Its screenshot initialization would clear the parent process's captures.
  class NotificationDesktopTest: public ::testing::Test {};

  void runTrayClient() {
    const auto request = [](const QString &method) {
      const auto call = QDBusMessage::createMethodCall(service, path, service, method);
      EXPECT_EQ(QDBusConnection::sessionBus().call(call, QDBus::Block, 2000).type(), QDBusMessage::ReplyMessage);
    };
    static int legacyClicks = 0;
    int clicks = 0;
    std::array<tray_menu, 1> menu {};
    tray data {"icon.png", "Tray Tests", nullptr, "Legacy", "Legacy", []() {
                 ++legacyClicks;
               },
               nullptr,
               menu.data(),
               0};
    ASSERT_EQ(tray_init(&data), 0);
    tray_notification message {"Independent", "Click", nullptr, TRAY_NOTIFICATION_PERSISTENT, [](tray_notification_id, auto *context) {
                                 ++*static_cast<int *>(context);
                               },
                               &clicks};
    const auto id = tray_notify(&message);
    ASSERT_NE(id, 0u);
    ASSERT_TRUE(waitFor([id]() {
      return tray_notification_native_status(id) == 1 && tray_notification_native_status(0) != 0;
    }));
    const bool legacyFallback = qEnvironmentVariable("XDG_CURRENT_DESKTOP") == "KDE";
    EXPECT_EQ(tray_notification_native_status(0), legacyFallback ? -1 : 1);
    request("ActivateUnrelated");
    request("ActivateIndependent");
    EXPECT_TRUE(waitFor([&clicks]() {
      return clicks == 1;
    }));
    QCoreApplication::processEvents();
    EXPECT_EQ(legacyClicks, 0);
    EXPECT_EQ(QApplication::activePopupWidget(), nullptr);
    if (legacyFallback) {
      // The fallback is still selectable explicitly from the tray menu.
      for (auto *widget : QApplication::topLevelWidgets()) {
        auto *submenu = qobject_cast<QMenu *>(widget);
        if (submenu && submenu->title() == "Notifications") {
          ASSERT_EQ(submenu->actions().size(), 1);
          submenu->actions().first()->trigger();
          break;
        }
      }
      EXPECT_EQ(legacyClicks, 1);
    }

    message.title = "Pending";
    const auto first = tray_notify(&message);
    const auto second = tray_notify(&message);
    // Stop after both requests reach the daemon, before it returns their IDs.
    ASSERT_TRUE(waitFor([]() {
      const auto call = QDBusMessage::createMethodCall(service, path, service, "CountPending");
      const QDBusReply<int> count = QDBusConnection::sessionBus().call(call, QDBus::Block, 2000);
      return count.isValid() && count.value() == 2;
    }));
    EXPECT_EQ(tray_notification_native_status(first), 0);
    EXPECT_EQ(tray_notification_native_status(second), 0);
    EXPECT_EQ(tray_notification_close(first), 0);
    // A post cancelled during owner lookup must never reach the daemon.
    EXPECT_EQ(tray_notification_close(tray_notify(&message)), 0);
    request("ReleasePending");
    tray_exit();
    EXPECT_EQ(tray_loop(0), -1);
    // A blocking round trip orders the closes before the client exits without pumping Qt.
    request("Sync");
    EXPECT_EQ(clicks, 1);
  }
}  // namespace

/** @brief Deliver a real desktop action alongside a legacy balloon, then stop with two replies outstanding. */
TEST_F(NotificationDesktopTest, IsolatesClicksAndWithdrawsPendingMessagesOnExit) {
  // Qt caches the platform tray when QApplication starts. Give the client its own process and bus.
  if (qEnvironmentVariableIsSet("TRAY_PRIVATE_TEST_CLIENT")) {
    runTrayClient();
    return;
  }

  PrivateBus session;
  if (!session.start()) {
    GTEST_SKIP() << "dbus-daemon is required for an isolated notification service";
  }
  ASSERT_FALSE(session.address.isEmpty());
  auto server = QDBusConnection::connectToBus(session.address, "tray-test-server");
  TrayHost host;
  NotificationServer handler;
  ASSERT_TRUE(server.registerVirtualObject(watcherPath, &host));
  ASSERT_TRUE(server.registerService(watcherService));
  ASSERT_TRUE(server.registerVirtualObject(path, &handler));
  ASSERT_TRUE(server.registerService(service));

  for (const bool rejectLegacy : {false, true}) {
    handler.rejectLegacy = rejectLegacy;
    handler.independent = 0;
    handler.withdrawn.clear();
    handler.pending.clear();
    QProcess client;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("DBUS_SESSION_BUS_ADDRESS", session.address);
    env.insert("TRAY_PRIVATE_TEST_CLIENT", "1");
    env.insert("XDG_CURRENT_DESKTOP", rejectLegacy ? "KDE" : "XFCE");
    env.insert("QT_QPA_PLATFORMTHEME", "generic");
    env.remove("GTEST_OUTPUT");
    client.setProcessEnvironment(env);
    client.setProcessChannelMode(QProcess::MergedChannels);
    const auto filter = QStringLiteral("--gtest_filter=NotificationDesktopTest.") + ::testing::UnitTest::GetInstance()->current_test_info()->name();
    client.start(QCoreApplication::applicationFilePath(), {filter});
    ASSERT_TRUE(client.waitForStarted());
    ASSERT_TRUE(waitFor([&client]() {
      return client.state() == QProcess::NotRunning;
    },
                        8000));
    EXPECT_EQ(client.exitStatus(), QProcess::NormalExit);
    EXPECT_EQ(client.exitCode(), 0) << client.readAll().constData();
    ASSERT_NE(handler.independent, 0u);
    EXPECT_EQ(handler.withdrawn.count(handler.independent), 1);
    ASSERT_EQ(handler.pending.size(), 2);
    for (auto id : handler.pending) {
      EXPECT_EQ(handler.withdrawn.count(id), 1);
    }
  }
}

TEST(LinuxNotificationTest, FallsBackImmediatelyWithoutABus) {
  tray_qt::Notification notification(QDBusConnection("tray-test-disconnected"));
  EXPECT_FALSE(notification.show(1, {"Title", "Body", {}}));
}
#endif
