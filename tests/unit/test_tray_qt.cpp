// test includes
#include "tests/conftest.cpp"
#include "tests/notification_utils.h"

// standard includes
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <new>
#include <optional>
#include <thread>
#include <vector>

// qt includes
#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QPointer>
#include <QVariant>

// local includes
#include "src/QtTrayMenu.h"
#include "src/tray.h"
#include "src/tray_qt.h"

#if defined(_WIN32)
  // local includes
  #include "src/WindowsAppearance.h"
#endif

namespace {
  int &menu_callback_count() {
    static int count = 0;
    return count;
  }

  int &notification_callback_count() {
    static int count = 0;
    return count;
  }

  int &log_callback_count() {
    static int count = 0;
    return count;
  }

  void menu_item_cb([[maybe_unused]] struct tray_menu *item) {
    menu_callback_count()++;
  }

  void notification_cb() {
    notification_callback_count()++;
  }

  void log_cb([[maybe_unused]] int level, [[maybe_unused]] const char *msg) {
    log_callback_count()++;
  }
}  // namespace

TEST(TrayQtPlatformTest, PreservesExplicitPlatformSelection) {
  EXPECT_EQ(
    tray_qt::select_platform_plugins("offscreen", "wayland", "wayland-0", ":0"),
    "offscreen"
  );
}

TEST(TrayQtPlatformTest, UsesMinimalPlatformWithoutDesktopEnvironment) {
  EXPECT_EQ(
    tray_qt::select_platform_plugins({}, {}, {}, {}),
    "minimal"
  );
}

TEST(TrayQtPlatformTest, AddsMinimalFallbackForSingleDisplayProtocol) {
  EXPECT_EQ(
    tray_qt::select_platform_plugins({}, "wayland", "wayland-0", {}),
    "wayland;minimal"
  );
  EXPECT_EQ(
    tray_qt::select_platform_plugins({}, "x11", {}, ":0"),
    "xcb;minimal"
  );
}

TEST(TrayQtPlatformTest, PrefersSessionProtocolBeforeHeadlessFallback) {
  EXPECT_EQ(
    tray_qt::select_platform_plugins({}, "wayland", "wayland-0", ":0"),
    "wayland;xcb;minimal"
  );
  EXPECT_EQ(
    tray_qt::select_platform_plugins({}, "X11", "wayland-0", ":0"),
    "xcb;wayland;minimal"
  );
}

class TrayQtCoverageTest: public BaseTest {
private:
  bool trayRunning_ {false};
  std::array<struct tray_menu, 6> menuItems_ {};
  std::array<struct tray_menu, 2> submenuItems_ {};
  std::vector<std::byte> trayDataStorage_ {};
  struct tray *trayData_ = nullptr;

protected:
  bool &trayRunning = trayRunning_;
  std::array<struct tray_menu, 6> &menuItems = menuItems_;
  std::array<struct tray_menu, 2> &submenuItems = submenuItems_;
  std::vector<std::byte> &trayDataStorage = trayDataStorage_;
  struct tray *&trayData = trayData_;

  void SetUp() override {
    BaseTest::SetUp();

    tray_set_log_callback(nullptr);
    tray_set_app_info(nullptr, nullptr, nullptr);

    menu_callback_count() = 0;
    notification_callback_count() = 0;
    log_callback_count() = 0;

    submenuItems = {{{.text = "Nested", .cb = menu_item_cb}, {.text = nullptr}}};

    menuItems = {{{.text = "Clickable", .cb = menu_item_cb}, {.text = "-"}, {.text = "Submenu", .submenu = submenuItems.data()}, {.text = "Disabled", .disabled = 1, .cb = menu_item_cb}, {.text = "Second Clickable", .cb = menu_item_cb}, {.text = nullptr}}};

    trayDataStorage.assign(sizeof(struct tray), std::byte {0});
    trayData = ::new (static_cast<void *>(trayDataStorage.data())) tray {
      .icon = "icon.png",
      .tooltip = "Qt Tray Coverage",
      .notification_icon = nullptr,
      .notification_text = nullptr,
      .notification_title = nullptr,
      .notification_cb = nullptr,
      .cb = nullptr,
      .menu = menuItems.data(),
      .iconPathCount = 0,
    };
  }

  void TearDown() override {
    if (trayRunning) {
      tray_exit();
      tray_loop(0);
      trayRunning = false;
    }

    tray_restore_mouse_position();
    tray_set_log_callback(nullptr);
    BaseTest::TearDown();
  }

  /**
   * @brief Start the tray, optionally requesting non-default rendering behavior.
   * @param options Options passed to the tray API.
   */
  void InitTray(const unsigned int options = 0) {
    const int initResult = options == 0 ? tray_init(trayData) : tray_init_with_options(trayData, options);
    trayRunning = (initResult == 0);
    ASSERT_EQ(initResult, 0);
  }

  /**
   * @brief Find this fixture's top-level menu without exposing Qt through the C API.
   * @return A guarded reference that becomes null if the menu is replaced.
   */
  QPointer<QMenu> FindMenu() const {
    const auto widgets = QApplication::topLevelWidgets();
    for (auto *widget : widgets) {
      auto *menu = qobject_cast<QMenu *>(widget);
      if (!menu || menu->actions().isEmpty()) {
        continue;
      }
      // KDE can copy the labels into a second menu. Only the original points to this fixture's items.
      const auto *first = menu->actions().first();
      if (first->property("tray_menu_item").value<void *>() == menuItems.data()) {
        return menu;
      }
    }
    return {};
  }

  void PumpEvents(int iterations = 20) const {
    for (int i = 0; i < iterations; i++) {
      tray_loop(0);
    }
  }
};

/**
 * @brief Verify that the default tray API preserves regular artwork.
 */
TEST_F(TrayQtCoverageTest, TrayIconUsesRegularRenderingByDefault) {
  EXPECT_EQ(tray_icon_is_template(), -1);
  InitTray();
  EXPECT_EQ(tray_icon_is_template(), 0);
}

/**
 * @brief Verify that the template rendering request follows tray icon updates on macOS.
 */
TEST_F(TrayQtCoverageTest, TrayIconTemplateOptionAppliesToInitialAndUpdatedIcons) {
  InitTray(TRAY_OPTION_TEMPLATE_ICON);
#ifdef __APPLE__
  constexpr int expected_template = 1;
#else
  constexpr int expected_template = 0;
#endif
  EXPECT_EQ(tray_icon_is_template(), expected_template);

  trayData->icon = "icon2.png";
  tray_update(trayData);
  EXPECT_EQ(tray_icon_is_template(), expected_template);
}

#if defined(_WIN32)
TEST(WindowsAppearanceTest, AppsUseLightThemeMapsToColorScheme) {
  using tray_qt::windows::color_scheme_e;
  using tray_qt::windows::color_scheme_from_apps_use_light_theme;

  EXPECT_EQ(color_scheme_from_apps_use_light_theme(std::nullopt), color_scheme_e::unknown);
  EXPECT_EQ(color_scheme_from_apps_use_light_theme(std::uint32_t {0}), color_scheme_e::dark);
  EXPECT_EQ(color_scheme_from_apps_use_light_theme(std::uint32_t {1}), color_scheme_e::light);
  EXPECT_EQ(color_scheme_from_apps_use_light_theme(std::uint32_t {2}), color_scheme_e::light);
}

TEST_F(TrayQtCoverageTest, MirrorsInteractiveUserWindowsAppearance) {
  const auto expected_color_scheme = tray_qt::windows::interactive_user_color_scheme();
  InitTray();

  if (expected_color_scheme != tray_qt::windows::color_scheme_e::unknown) {
    EXPECT_EQ(tray_qt::windows::current_color_scheme(), expected_color_scheme);
  }
  if (tray_qt::windows::should_use_windows_11_style()) {
    EXPECT_TRUE(tray_qt::windows::windows_11_style_is_active());
  }
}
#endif

TEST_F(TrayQtCoverageTest, SimulateMenuClickSkipsNonTriggerableActions) {
  InitTray();

  tray_simulate_menu_item_click(-1);
  tray_simulate_menu_item_click(99);
  tray_simulate_menu_item_click(1);
  tray_simulate_menu_item_click(2);
  tray_simulate_menu_item_click(3);
  PumpEvents();

  EXPECT_EQ(menu_callback_count(), 0);

  tray_simulate_menu_item_click(0);
  tray_simulate_menu_item_click(4);
  PumpEvents();

  EXPECT_EQ(menu_callback_count(), 2);
}

TEST_F(TrayQtCoverageTest, ApiCallsAreNoOpsBeforeInit) {
  tray_update(trayData);
  tray_show_menu();
  EXPECT_EQ(tray_position_mouse_over_icon(), -1);
  EXPECT_EQ(tray_restore_mouse_position(), -1);
  tray_simulate_menu_item_click(0);
  tray_simulate_notification_click();
  PumpEvents();

  EXPECT_EQ(menu_callback_count(), 0);
  EXPECT_EQ(notification_callback_count(), 0);
}

TEST_F(TrayQtCoverageTest, UpdateFromWorkerThreadWaitsForApplicationThread) {
  InitTray();

  std::array<struct tray_menu, 2> workerMenu = {{{.text = "Worker item", .cb = menu_item_cb}, {.text = nullptr}}};
  std::array<struct tray_menu, 1> emptyMenu = {{{.text = nullptr}}};
  trayData->menu = workerMenu.data();

  std::atomic workerStarted {false};
  std::atomic updateReturned {false};
  std::thread worker([this, &emptyMenu, &updateReturned, &workerStarted]() {
    workerStarted.store(true);
    tray_update(trayData);
    trayData->menu = emptyMenu.data();
    updateReturned.store(true);
  });

  while (!workerStarted.load()) {
    std::this_thread::yield();
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  EXPECT_FALSE(updateReturned.load());

  while (!updateReturned.load()) {
    PumpEvents(1);
  }
  worker.join();

  // Process any asynchronously queued update before checking the resulting menu.
  PumpEvents();
  tray_simulate_menu_item_click(0);
  PumpEvents();
  EXPECT_EQ(menu_callback_count(), 1);
}

TEST_F(TrayQtCoverageTest, SimulateMenuClickWithNullMenuDoesNothing) {
  trayData->menu = nullptr;
  InitTray();

  tray_simulate_menu_item_click(0);
  PumpEvents();

  EXPECT_EQ(menu_callback_count(), 0);
}

TEST_F(TrayQtCoverageTest, SetAppInfoAppliesExplicitMetadata) {
  tray_set_app_info("tray-qt-tests", "Tray Qt Tests", "tray-qt-tests.desktop");
  InitTray();

  // Trigger an update to exercise metadata-dependent tray code paths.
  trayData->tooltip = "Explicit metadata update";
  tray_update(trayData);
  PumpEvents();
}

TEST_F(TrayQtCoverageTest, SetAppInfoDefaultsUseFallbackValues) {
  tray_set_app_info(nullptr, nullptr, nullptr);
  trayData->tooltip = "Tooltip Display Name";
  InitTray();

  trayData->tooltip = "Fallback metadata update";
  tray_update(trayData);
  PumpEvents();
}

TEST_F(TrayQtCoverageTest, LogCallbackCanBeSetAndReset) {
  InitTray();
  tray_set_log_callback(log_cb);

  // The callback is currently installed; this update path should remain stable.
  trayData->tooltip = "Log callback installed";
  tray_update(trayData);
  PumpEvents();

  EXPECT_EQ(log_callback_count(), 0);

  tray_set_log_callback(nullptr);

  trayData->tooltip = "Log callback removed";
  tray_update(trayData);
  PumpEvents();

  EXPECT_EQ(log_callback_count(), 0);
}

TEST_F(TrayQtCoverageTest, TrayExitCausesLoopToReturnExitCode) {
  InitTray();

  tray_exit();
  const int loopResult = tray_loop(0);
  trayRunning = false;

  EXPECT_EQ(loopResult, -1);
}

TEST_F(TrayQtCoverageTest, UpdateMenuStateWithSameLayoutKeepsCallbacksWorking) {
  InitTray();

  menuItems[0].text = "Clickable Renamed";
  menuItems[0].disabled = 1;
  tray_update(trayData);
  PumpEvents();

  tray_simulate_menu_item_click(0);
  PumpEvents();
  EXPECT_EQ(menu_callback_count(), 0);

  menuItems[0].disabled = 0;
  tray_update(trayData);
  PumpEvents();

  tray_simulate_menu_item_click(0);
  PumpEvents();
  EXPECT_EQ(menu_callback_count(), 1);
}

/**
 * @brief A tray host can retain action IDs across both updates of a pairing notification.
 */
TEST_F(TrayQtCoverageTest, StatusUpdatesPreserveMenuAndActionIdentity) {
  InitTray();
  const auto menu = FindMenu();
  ASSERT_TRUE(menu);
  const auto actions = menu->actions();
  ASSERT_EQ(actions.size(), 5);
  const QPointer<QAction> open = actions.first();
  const QPointer<QMenu> submenu = actions.at(2)->menu();
  ASSERT_TRUE(submenu);
  const QPointer<QAction> nested = submenu->actions().first();

  trayData->icon = "icon2.png";
  tray_update(trayData);
  trayData->tooltip = "Pairing";
  trayData->notification_title = "Incoming Pairing Request";
  trayData->notification_text = "Enter the PIN";
  tray_update(trayData);
  PumpEvents();

  ASSERT_TRUE(menu);
  ASSERT_TRUE(open);
  ASSERT_TRUE(submenu);
  ASSERT_TRUE(nested);
  EXPECT_EQ(menu->actions(), actions);
  EXPECT_EQ(submenu->actions().first(), nested.data());
  open->trigger();
  nested->trigger();
  EXPECT_EQ(menu_callback_count(), 2);
}

#ifdef TRAY_HAS_DBUS
/** @brief A fallback notification is independent of the application menu and its cached actions. */
TEST_F(TrayQtCoverageTest, KeepsFallbackNotificationAcrossMenuUpdates) {
  QtTrayMenu controller;
  QMenu platformCopy;
  platformCopy.addAction(QStringLiteral("Clickable"));
  EXPECT_FALSE(FindMenu());

  ASSERT_EQ(controller.init(trayData, false), 0);
  const auto menu = FindMenu();
  ASSERT_TRUE(menu);
  const QPointer<QAction> first = menu->actions().first();
  // Force the Qt fallback even when the desktop supports native delivery.
  controller.notifications()->legacy({QStringLiteral("Pairing"), QStringLiteral("Enter PIN"), {}, false, true, true}, notification_cb, false);
  ASSERT_EQ(menu->actions().size(), 6);
  const QPointer<QMenu> notifications = menu->actions().last()->menu();
  ASSERT_TRUE(notifications);
  ASSERT_EQ(notifications->actions().size(), 1);
  const QPointer<QAction> pairing = notifications->actions().first();

  controller.update(trayData, false);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(first);
  EXPECT_EQ(menu->actions().first(), first.data());
  first->trigger();
  EXPECT_EQ(menu_callback_count(), 1);

  trayData->menu = nullptr;
  controller.update(trayData, false);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(notifications);
  ASSERT_EQ(menu->actions().size(), 1);
  EXPECT_EQ(menu->actions().first()->menu(), notifications.data());
  ASSERT_TRUE(pairing);
  pairing->trigger();
  EXPECT_EQ(notification_callback_count(), 1);
  EXPECT_TRUE(menu->actions().isEmpty());
  controller.exit();
}
#endif

/**
 * @brief Reused actions must reflect the latest menu array, including nested items.
 */
TEST_F(TrayQtCoverageTest, RefreshesStateAndCallbackTargetsInPlace) {
  InitTray();
  const auto menu = FindMenu();
  ASSERT_TRUE(menu);
  const QPointer<QAction> first = menu->actions().first();
  const QPointer<QAction> nested = menu->actions().at(2)->menu()->actions().first();
  auto replacement = menuItems;
  replacement[0].text = "Renamed";
  replacement[0].checkbox = 1;
  replacement[0].checked = 1;
  replacement[0].cb = [](struct tray_menu *item) {
    ++*static_cast<int *>(item->context);
  };
  int clicks = 0;
  replacement[0].context = &clicks;
  submenuItems[0].disabled = 1;
  trayData->menu = replacement.data();
  tray_update(trayData);

  ASSERT_TRUE(first);
  ASSERT_TRUE(nested);
  EXPECT_EQ(first->text(), QStringLiteral("Renamed"));
  EXPECT_TRUE(first->isCheckable());
  EXPECT_TRUE(first->isChecked());
  EXPECT_FALSE(nested->isEnabled());
  first->trigger();
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(menu_callback_count(), 0);

  trayData->menu = menuItems.data();
  tray_update(trayData);
  ASSERT_TRUE(first);
  EXPECT_FALSE(first->isCheckable());
  first->trigger();
  EXPECT_EQ(menu_callback_count(), 1);
}

/**
 * @brief Structural changes are visible without replacing the exported root menu.
 */
TEST_F(TrayQtCoverageTest, HandlesChangedSubmenusSeparatorsAndEmptyMenus) {
  InitTray();
  const auto menu = FindMenu();
  ASSERT_TRUE(menu);
  const QPointer<QMenu> oldSubmenu = menu->actions().at(2)->menu();
  ASSERT_TRUE(oldSubmenu);
  menuItems[2].submenu = nullptr;
  tray_update(trayData);
  ASSERT_TRUE(menu);
  EXPECT_TRUE(oldSubmenu.isNull());
  EXPECT_EQ(menu->actions().at(2)->menu(), nullptr);

  menuItems[1].text = "New item";
  menuItems[1].cb = menu_item_cb;
  tray_update(trayData);
  ASSERT_TRUE(menu);
  ASSERT_EQ(menu->actions().size(), 5);
  EXPECT_FALSE(menu->actions().at(1)->isSeparator());
  tray_simulate_menu_item_click(1);
  EXPECT_EQ(menu_callback_count(), 1);

  trayData->menu = nullptr;
  tray_update(trayData);
  ASSERT_TRUE(menu);
  EXPECT_TRUE(menu->actions().isEmpty());
  trayData->menu = menuItems.data();
  tray_update(trayData);
  ASSERT_TRUE(menu);
  EXPECT_EQ(menu->actions().size(), 5);
}

TEST_F(TrayQtCoverageTest, ResolveTrayIconFromIconPathArray) {
  // Build a tray struct with iconPathCount/allIconPaths to exercise fallback icon resolution.
  const size_t iconCount = 2;
  const size_t bufSize = sizeof(struct tray) + iconCount * sizeof(const char *);
  std::vector<std::byte> buf(bufSize, std::byte {0});
  const auto countVal = static_cast<int>(iconCount);
  auto *iconPathTray = ::new (static_cast<void *>(buf.data())) tray {
    .icon = "missing-icon-name",
    .tooltip = "Icon path fallback",
    .notification_icon = nullptr,
    .notification_text = nullptr,
    .notification_title = nullptr,
    .notification_cb = nullptr,
    .cb = nullptr,
    .menu = menuItems.data(),
    .iconPathCount = countVal,
  };
  const char *badIcon = "missing-icon-name";
  const char *goodIcon = "icon.png";
  iconPathTray->allIconPaths[0] = badIcon;
  iconPathTray->allIconPaths[1] = goodIcon;

  const int initResult = tray_init(iconPathTray);
  trayRunning = (initResult == 0);
  ASSERT_EQ(initResult, 0);

  tray_update(iconPathTray);
  PumpEvents();
}

/** @brief A tray update cannot replace an independent notification or redirect its click. */
TEST_F(TrayQtCoverageTest, IndependentNotificationsSurviveTrayUpdates) {
  ASSERT_NO_FATAL_FAILURE(InitTray());
#if defined(__APPLE__) && defined(TRAY_TEST_NATIVE_NOTIFICATIONS)
  ASSERT_NO_FATAL_FAILURE(authorizeTestNotifications());
#endif
  std::vector<tray_notification_id> clicks;
  tray_notification message {
    "Test notification",
    "First message",
    "icon.png",
    TRAY_NOTIFICATION_PERSISTENT,
    [](tray_notification_id id, auto *context) {
      static_cast<std::vector<tray_notification_id> *>(context)->push_back(id);
    },
    &clicks,
  };
  const auto first = tray_notify(&message);
  ASSERT_TRUE(verifyNotificationDelivery(first));
  message.lifetime = TRAY_NOTIFICATION_DEFAULT;
  message.text = "Second message";
  const auto second = tray_notify(&message);
  ASSERT_TRUE(verifyNotificationDelivery(second));
  ASSERT_NE(second, first);
  tray_update(trayData);
  message.text = "Updated second message";
  ASSERT_EQ(tray_notification_update(second, &message), 0);
  ASSERT_TRUE(verifyNotificationDelivery(second));
  message.text = "";
  EXPECT_EQ(tray_notification_update(first, &message), -1);
  EXPECT_EQ(tray_notify(&message), 0u);
  EXPECT_EQ(tray_notify(nullptr), 0u);
  EXPECT_EQ(tray_notification_close(0), -1);
  tray_simulate_notification_click_by_id(first);
  tray_simulate_notification_click_by_id(first);
  EXPECT_EQ(tray_notification_close(second), 0);
  tray_simulate_notification_click_by_id(second);
  EXPECT_EQ(clicks, std::vector<tray_notification_id> {first});
  tray_notification_close_all();
}

/** @brief A queued notification must release its worker before shutdown and stay out of the next session. */
TEST_F(TrayQtCoverageTest, ShutdownCancelsQueuedPostsBeforeRestart) {
  InitTray();
  std::promise<void> started;
  auto ready = started.get_future();
  std::promise<tray_notification_id> result;
  auto posted = result.get_future();
  std::thread worker([&started, &result]() {
    const tray_notification message {nullptr, "Old session", nullptr, TRAY_NOTIFICATION_DEFAULT, nullptr, nullptr};
    started.set_value();
    result.set_value(tray_notify(&message));
  });

  // Hold the tray thread until the worker is waiting for its synchronous call.
  ready.wait();
  EXPECT_EQ(posted.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
  tray_exit();
  trayRunning = false;
  EXPECT_EQ(posted.wait_for(std::chrono::seconds(1)), std::future_status::ready);

  // Pump the next session before joining so a stale call fails the test instead of hanging it.
  InitTray();
  PumpEvents();
  worker.join();
  EXPECT_EQ(posted.get(), 0u);
}

/** @brief Outstanding handles are invalidated by shutdown, including after reinitialization. */
TEST_F(TrayQtCoverageTest, NotificationHandlesDoNotOutliveTheTray) {
  ASSERT_NO_FATAL_FAILURE(InitTray());
#if defined(__APPLE__) && defined(TRAY_TEST_NATIVE_NOTIFICATIONS)
  ASSERT_NO_FATAL_FAILURE(authorizeTestNotifications());
#endif
  tray_notification message {nullptr, "Before restart", nullptr, TRAY_NOTIFICATION_DEFAULT, nullptr, nullptr};
  const auto id = tray_notify(&message);
  ASSERT_TRUE(verifyNotificationDelivery(id));
  tray_exit();
  trayRunning = false;
  EXPECT_EQ(tray_notify(&message), 0u);
  EXPECT_EQ(tray_notification_close(id), -1);
  // The previous event loop is no longer being pumped. A worker must be able
  // to retire its state without waiting for the tray thread to respond.
  std::thread worker([id]() {
    EXPECT_EQ(tray_notification_close(id), -1);
  });
  worker.join();
  InitTray();
  EXPECT_EQ(tray_notification_update(id, &message), -1);
  // Plasma can reject identical notifications sent less than a second apart.
  message.text = "After restart";
  const auto next = tray_notify(&message);
  ASSERT_TRUE(verifyNotificationDelivery(next));
  EXPECT_NE(next, id);
  tray_notification_close_all();
  EXPECT_EQ(tray_notification_close(next), -1);
}

TEST_F(TrayQtCoverageTest, NotificationWithoutCallbackDoesNotInvokeOnSimulation) {
  InitTray();

  trayData->notification_title = "No callback notification";
  trayData->notification_text = "Should not invoke callback";
  trayData->notification_icon = "icon.png";
  trayData->notification_cb = nullptr;

  tray_update(trayData);
  PumpEvents();

  tray_simulate_notification_click();
  PumpEvents();

  EXPECT_EQ(notification_callback_count(), 0);

  trayData->notification_title = nullptr;
  trayData->notification_text = nullptr;
  trayData->notification_icon = nullptr;
  tray_update(trayData);
  PumpEvents();
  waitForNativeNotificationTimeout();
}

TEST_F(TrayQtCoverageTest, ClearingNotificationDisablesSimulatedClickCallback) {
  InitTray();

  trayData->notification_title = "Qt Notification";
  trayData->notification_text = "Notification body";
  trayData->notification_icon = "mail-message-new";
  trayData->notification_cb = notification_cb;

  tray_update(trayData);
  PumpEvents();

  tray_simulate_notification_click();
  PumpEvents();
  EXPECT_EQ(notification_callback_count(), 1);

  trayData->notification_title = nullptr;
  trayData->notification_text = nullptr;
  trayData->notification_icon = nullptr;
  trayData->notification_cb = nullptr;

  tray_update(trayData);
  PumpEvents();

  tray_simulate_notification_click();
  PumpEvents();
  EXPECT_EQ(notification_callback_count(), 1);

  waitForNativeNotificationTimeout();
}
