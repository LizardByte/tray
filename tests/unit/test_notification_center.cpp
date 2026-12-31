/**
 * @file tests/unit/test_notification_center.cpp
 * @brief Exercise delivery races without contacting the user's notification service.
 */
#include "src/NotificationCenter.h"
#include "tests/conftest.cpp"

#include <array>
#include <QCoreApplication>
#include <QEvent>

namespace {
  class TestBackend final: public tray_qt::NotificationBackend {
  public:
    bool show(quint64 token, const tray_qt::Message &message) override {
      deliveries.insert(token, message);
      return true;
    }

    void close(quint64 token) override {
      deliveries.remove(token);
    }

    bool delivered(quint64 token) const override {
      return token == acknowledged;
    }

    quint64 acknowledged = 0;
    QMap<quint64, tray_qt::Message> deliveries;
  };

  constexpr auto recordClick = [](tray_notification_id id, auto *context) {
    static_cast<std::vector<tray_notification_id> *>(context)->push_back(id);
  };
}  // namespace

/** @brief Retire old deliveries before calling user code, including queued duplicate activations. */
TEST(NotificationCenterTest, UpdatesRejectStaleActivationsAndKeepThePublicHandle) {
  auto backend = std::make_unique<TestBackend>();
  auto &native = *backend;
  tray_qt::NotificationCenter center(std::move(backend));
  std::vector<tray_notification_id> clicks;
  std::string text = "Original";
  tray_notification message {"Title", text.c_str(), nullptr, TRAY_NOTIFICATION_PERSISTENT, recordClick, &clicks};
  const auto first = center.post(message);
  const auto original = native.deliveries.firstKey();
  text[0] = 'X';
  EXPECT_EQ(center.nativeStatus(first), 0);
  native.acknowledged = original;
  EXPECT_EQ(center.nativeStatus(first), 1);
  EXPECT_EQ(native.deliveries.first().text, "Original");
  EXPECT_TRUE(native.deliveries.first().persistent);
  message.text = "Second";
  const auto second = center.post(message);
  const auto secondToken = native.deliveries.lastKey();
  EXPECT_NE(first, second);
  message.text = "Updated";
  ASSERT_TRUE(center.update(first, message));
  const auto updated = native.deliveries.lastKey();
  EXPECT_EQ(center.nativeStatus(first), 0);
  EXPECT_EQ(native.deliveries.size(), 2);
  EXPECT_EQ(native.deliveries.last().text, "Updated");
  center.finish(original, true);
  center.finish(updated, true);
  center.finish(updated, true);
  center.finish(secondToken, true);
  EXPECT_EQ(clicks, (std::vector<tray_notification_id> {first, second}));
  EXPECT_FALSE(center.update(first, message));
  EXPECT_FALSE(center.close(second));
  EXPECT_TRUE(native.deliveries.isEmpty());
}

/** @brief A failed request must not revive an old action or steal a newer callback. */
TEST(NotificationCenterTest, LateFailuresAndDismissalsAreScopedToOneDelivery) {
  int argc = 1;
  std::string name = "tray-test";
  std::array<char *, 2> argv {name.data(), nullptr};
  std::unique_ptr<QCoreApplication> app;
  if (!QCoreApplication::instance()) {
    app = std::make_unique<QCoreApplication>(argc, argv.data());
  }
  auto backend = std::make_unique<TestBackend>();
  auto &native = *backend;
  tray_qt::NotificationCenter center(std::move(backend));
  std::vector<tray_notification_id> clicks;
  const tray_notification message {nullptr, "Message", nullptr, TRAY_NOTIFICATION_DEFAULT, recordClick, &clicks};
  const auto first = center.post(message);
  emit native.events->failed(native.deliveries.lastKey());
  ASSERT_TRUE(center.close(first));
  const auto second = center.post(message);
  const auto secondToken = native.deliveries.lastKey();
  native.acknowledged = secondToken;
  EXPECT_EQ(center.nativeStatus(second), 1);
  emit native.events->failed(secondToken);
  emit native.events->finished(secondToken, true);
  const auto third = center.post(message);
  emit native.events->finished(native.deliveries.lastKey(), false);
  QCoreApplication::sendPostedEvents(&center, QEvent::MetaCall);
  EXPECT_TRUE(clicks.empty());
  EXPECT_EQ(center.nativeStatus(second), -1);
  EXPECT_EQ(center.nativeStatus(third), -1);
  EXPECT_FALSE(center.close(third));
  ASSERT_EQ(center.fallbackMessages().size(), 1);
  center.finish(center.fallbackMessages().firstKey(), true);
  EXPECT_EQ(clicks, std::vector<tray_notification_id> {second});
  EXPECT_TRUE(native.deliveries.isEmpty());
}

/** @brief Keep the legacy callback separate from independently closed fallback messages. */
TEST(NotificationCenterTest, IndependentCloseAllPreservesLegacyAndAllowsReentry) {
  tray_qt::NotificationCenter center(nullptr);
  int calls = 0;
  center.legacy({"Legacy", "Message", {}, false, true, true}, [&calls, &center]() {
    ++calls;
    center.activate(0);
  },
                false);
  const tray_notification message {nullptr, "Fallback", nullptr, TRAY_NOTIFICATION_DEFAULT, nullptr, nullptr};
  const auto first = center.post(message);
  const auto second = center.post(message);
  EXPECT_EQ(center.nativeStatus(first), -1);
  ASSERT_EQ(center.fallbackMessages().size(), 3);
  EXPECT_FALSE(center.close(0));
  EXPECT_TRUE(center.close(first));
  EXPECT_FALSE(center.close(first));
  EXPECT_EQ(center.fallbackMessages().size(), 2);
  center.closeAll();
  EXPECT_FALSE(center.close(second));
  EXPECT_EQ(center.fallbackMessages().size(), 1);
  center.activate(0);
  EXPECT_EQ(calls, 1);
  EXPECT_TRUE(center.fallbackMessages().isEmpty());
}
