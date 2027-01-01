/**
 * @file src/QtTrayMenu.cpp
 * @brief Definitions for Qt tray menu implemenation
 */
// standard includes
#include <cstring>
#include <filesystem>
#include <utility>

// qt includes
#include <QApplication>
#include <QDebug>
#include <QMetaObject>
#include <QMouseEvent>
#include <QSemaphore>
#include <QStyle>
#include <QtAlgorithms>

// conditional includes
#ifdef TRAY_ENABLE_TEST_HOOKS
  // standard
  #include <chrono>
  #include <thread>

  // qt
  #include <QCursor>
  #include <QScreen>
#endif

// local includes
#include "NotificationImage.h"
#include "QtTrayMenu.h"

#if defined(_WIN32)
  #include "WindowsAppearance.h"
#endif

namespace {
  /**
   * @brief Check the number and kinds of actions at this level. Each submenu checks its own layout.
   * @param actions Current Qt actions in display order.
   * @param items New menu description.
   * @return True when all actions can be updated in place.
   */
  bool matchesLayout(const QList<QAction *> &actions, const tray_menu *items) {
    for (const auto *action : actions) {
      if (!items || !items->text) {
        return false;
      }
      if (action->isSeparator() != (std::strcmp(items->text, "-") == 0)) {
        return false;
      }
      if (!action->isSeparator() && (action->menu() != nullptr) != (items->submenu != nullptr)) {
        return false;
      }
      ++items;
    }
    return !items || !items->text;
  }

  /**
   * @brief Clear one level without deleting the notification menu or a pending deferred deletion.
   * @param menu Menu to rebuild.
   * @param actions Application actions at this level.
   */
  void clearApplicationMenu(QMenu &menu, const QList<QAction *> &actions) {
    // clear() removes actions, but submenus created by addMenu() belong to the parent menu.
    QList<QMenu *> submenus;
    for (const auto *action : actions) {
      if (auto *submenu = action->menu()) {
        submenus.append(submenu);
      }
    }
    menu.clear();
    qDeleteAll(submenus);
  }

#ifdef TRAY_ENABLE_TEST_HOOKS
  constexpr int DEFAULT_PANEL_THICKNESS = 24;
  constexpr int CURSOR_POSITION_POLL_INTERVAL_MS = 10;
  constexpr int CURSOR_POSITION_TIMEOUT_MS = 500;
  constexpr int CURSOR_POSITION_TOLERANCE = 2;

  bool positionsAreClose(const QPoint &first, const QPoint &second) {
    return (first - second).manhattanLength() <= CURSOR_POSITION_TOLERANCE;
  }

  bool waitForCursorPosition(const QPoint &targetPosition, const QRect &targetGeometry = {}) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(CURSOR_POSITION_TIMEOUT_MS);
    do {
      if (const QPoint currentPosition = QCursor::pos(); targetGeometry.isValid() ? targetGeometry.contains(currentPosition) : positionsAreClose(currentPosition, targetPosition)) {
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(CURSOR_POSITION_POLL_INTERVAL_MS));
    } while (std::chrono::steady_clock::now() < deadline);

    const QPoint currentPosition = QCursor::pos();
    return targetGeometry.isValid() ? targetGeometry.contains(currentPosition) : positionsAreClose(currentPosition, targetPosition);
  }

  bool fallbackTrayIconPosition(QPoint *position) {
    const QScreen *screen = QGuiApplication::primaryScreen();
    if (screen == nullptr) {
      return false;
    }

    const QRect screenGeometry = screen->geometry();
    const QRect availableGeometry = screen->availableGeometry();
    const int topInset = availableGeometry.top() - screenGeometry.top();
    const int bottomInset = screenGeometry.bottom() - availableGeometry.bottom();
    const int rightInset = screenGeometry.right() - availableGeometry.right();
    const int leftInset = availableGeometry.left() - screenGeometry.left();

    if (topInset > 0) {
      *position = QPoint(screenGeometry.right() - (topInset / 2), screenGeometry.top() + (topInset / 2));
    } else if (bottomInset > 0) {
  #if defined(__linux__)
      // Plasma's default bottom panel places the system tray three quarters across the screen.
      // Its far-right control is Peek at Desktop, rather than a tray icon.
      *position = QPoint(screenGeometry.left() + ((screenGeometry.width() * 3) / 4), screenGeometry.bottom() - (bottomInset / 2));
  #else
      *position = QPoint(screenGeometry.right() - (bottomInset / 2), screenGeometry.bottom() - (bottomInset / 2));
  #endif
    } else if (rightInset > 0) {
      *position = QPoint(screenGeometry.right() - (rightInset / 2), screenGeometry.bottom() - (rightInset / 2));
    } else if (leftInset > 0) {
      *position = QPoint(screenGeometry.left() + (leftInset / 2), screenGeometry.bottom() - (leftInset / 2));
    } else {
  #if defined(_WIN32)
      *position = QPoint(screenGeometry.right() - (DEFAULT_PANEL_THICKNESS / 2), screenGeometry.bottom() - (DEFAULT_PANEL_THICKNESS / 2));
  #else
      *position = QPoint(screenGeometry.right() - (DEFAULT_PANEL_THICKNESS / 2), screenGeometry.top() + (DEFAULT_PANEL_THICKNESS / 2));
  #endif
    }
    return true;
  }
#endif
}  // namespace

QtTrayMenu::QtTrayMenu(QObject *parent, const bool debug):
    QtTrayMenu(-1, nullptr, parent, debug) {
    };

QtTrayMenu::QtTrayMenu(int argc, char **argv, QObject *parent, const bool debug):
    QObject(parent) {
  if (QApplication::instance()) {
    app = dynamic_cast<QApplication *>(QApplication::instance());
    if (!app) {
      qDebug() << "QCoreApplication is not a QApplication, please contact support.";
    }
  } else {
    // Note: The following is ugly but QApplication requires an argv containing the application name.
    // We might not have access to the real argc/argv here due to being called/pulled as a dependency.
    if (argc < 0 && argv == nullptr) {
      app = new QApplication(defaultArgc, defaultArgv.data());  // NOSONAR(cpp:S5025): QApplication must remain alive through process teardown
    } else {
      app = new QApplication(argc, argv);  // NOSONAR(cpp:S5025): QApplication must remain alive through process teardown
    }
  }
#if defined(_WIN32)
  tray_qt::windows::configure_appearance(app);
#endif
  if (debug) {
    app->installEventFilter(this);
  }
}

QtTrayMenu::~QtTrayMenu() = default;

int QtTrayMenu::init(struct tray *tray, const bool notification, [[maybe_unused]] const unsigned int options) {
  if (trayIcon) {
    // Running tray is initialized again. Fail with error.
    return -1;
  }
  if (!QSystemTrayIcon::isSystemTrayAvailable()) {
    // Qt does not support system tray. Fail with error.
    return -1;
  }

  this->trayStruct = tray;

  if (QApplication::applicationName().isEmpty() || QApplication::applicationName() == "TrayMenuApp") {
    QApplication::setApplicationName(tray->tooltip);
  }

#ifdef __APPLE__
  useTemplateIcon = (options & TRAY_OPTION_TEMPLATE_ICON) != 0;
#endif
  trayIcon = std::make_unique<QSystemTrayIcon>(lookupIcon(tray->icon, useTemplateIcon));
  trayIcon->setToolTip(QString::fromUtf8(tray->tooltip));

  connect(trayIcon.get(), &QSystemTrayIcon::activated, this, &QtTrayMenu::onTrayActivated);
  // Qt's D-Bus tray also emits this signal for unrelated notifications.
#ifndef TRAY_HAS_DBUS
  connect(trayIcon.get(), &QSystemTrayIcon::messageClicked, this, &QtTrayMenu::onMessageClicked);
#endif
  if (!center) {
    center = std::make_unique<tray_qt::NotificationCenter>(tray_qt::createNotificationBackend());
    connect(center.get(), &tray_qt::NotificationCenter::showFallback, this, &QtTrayMenu::showFallback);
    connect(center.get(), &tray_qt::NotificationCenter::fallbackChanged, this, &QtTrayMenu::refreshNotifications);
  }
  center->setTrayIcon(trayIcon->icon());
  connect(this, &QtTrayMenu::update, this, &QtTrayMenu::onUpdate, Qt::UniqueConnection);
  connect(this, &QtTrayMenu::exit, this, &QtTrayMenu::onExitRequested, Qt::UniqueConnection);
  connect(this, &QtTrayMenu::showMenu, this, &QtTrayMenu::onShowMenu, Qt::UniqueConnection);

  trayTopMenu = std::make_unique<QMenu>();
#if defined(_WIN32)
  connect(trayTopMenu.get(), &QMenu::aboutToShow, this, []() {
    tray_qt::windows::sync_color_scheme();
  });
#endif
  updateMenu(*trayTopMenu, tray->menu);

  trayIcon->setContextMenu(trayTopMenu.get());
  trayIcon->show();
  {
    std::lock_guard lock(workerMutex);
    running = true;
  }

  if (notification) {
    createNotification();
  }

  return 0;
}

void QtTrayMenu::onUpdate(struct tray *tray, const bool notify) {
  if (!trayIcon) {
    return;
  }
  this->trayStruct = tray;
  if (const auto newIcon = lookupIcon(trayStruct->icon, useTemplateIcon); !newIcon.isNull()) {
    trayIcon->setIcon(newIcon);
    center->setTrayIcon(newIcon);
  }
  trayIcon->setToolTip(QString::fromUtf8(trayStruct->tooltip));

  updateMenu(*trayTopMenu, trayStruct->menu);
  if (notify) {
    createNotification();
  }
}

int QtTrayMenu::loop(int blocking) {
  if (!running) {
    return -1;
  }
  if (!app || QApplication::closingDown()) {
    qDebug() << "Application is not in a valid state or is closing down.";
    return -1;
  }
  if (blocking) {
    blockingEventLoop = true;
    QApplication::exec();
    return -1;
  } else {
    blockingEventLoop = false;
    QApplication::processEvents();
    return 0;
  }
}

void QtTrayMenu::invokeFromWorker(std::function<void()> operation) {
  auto done = std::make_shared<QSemaphore>();
  const auto call = [operation = std::move(operation), done]() {
    operation();
    done->release();
  };
  {
    std::lock_guard lock(workerMutex);
    if (!running || !QMetaObject::invokeMethod(&workerCalls, call, Qt::QueuedConnection)) {
      return;
    }
  }
  // Never hold the submission lock while waiting for the tray thread.
  done->acquire();
}

void QtTrayMenu::onExitRequested() {
  {
    std::lock_guard lock(workerMutex);
    running = false;
  }
  // The queued wrappers recheck notifications() and only release their waiters.
  QCoreApplication::sendPostedEvents(&workerCalls, QEvent::MetaCall);
  useFallbackMenu = false;
  fallbackMenu = nullptr;
  center->shutdown();
  // Remove tray menu references
  if (trayTopMenu) {
    trayTopMenu->hide();
    if (trayIcon) {
      trayIcon->setContextMenu(nullptr);
    }
    trayTopMenu.reset();
  }
  // Remove tray icon references;
  if (trayIcon) {
    trayIcon->hide();
    trayIcon.reset();
  }
  // Unset tray structure
  trayStruct = nullptr;

  // If we run in a blocking event loop break said loop by quitting the QApplication
  if (blockingEventLoop) {
    QApplication::quit();
  }
}

void QtTrayMenu::updateMenu(QMenu &menu, struct tray_menu *items) {
  // A D-Bus menu client may keep sending clicks to the IDs exported at startup.
  // Keep the root menu registered and only rebuild levels whose structure changed.
  auto actions = menu.actions();
  // Notifications are appended by the tray itself, outside the application's menu array.
  const bool hasFallback = fallbackMenu && actions.removeOne(fallbackMenu->menuAction());
  const bool reuse = matchesLayout(actions, items);
  if (!reuse) {
    clearApplicationMenu(menu, actions);
  }

  int index = 0;
  for (auto *item = items; item && item->text; ++item, ++index) {
    if (std::strcmp(item->text, "-") == 0) {
      if (!reuse) {
        menu.addSeparator();
      }
      continue;
    }

    const auto text = QString::fromUtf8(item->text);
    QAction *action = nullptr;
    if (reuse) {
      action = actions.at(index);
      action->setText(text);
    } else {
      action = item->submenu ? menu.addMenu(text)->menuAction() : menu.addAction(text);
      connect(action, &QAction::triggered, this, &QtTrayMenu::onMenuItemTriggered);
    }
    action->setDisabled(item->disabled == 1);
    action->setCheckable(item->checkbox == 1);
    action->setChecked(item->checked == 1);
    action->setProperty("tray_menu_item", QVariant::fromValue(static_cast<void *>(item)));
    if (item->submenu) {
      updateMenu(*action->menu(), item->submenu);
    }
  }
  if (!reuse && hasFallback) {
    menu.addMenu(fallbackMenu);
  }
}

tray_qt::NotificationCenter *QtTrayMenu::notifications() {
  return running ? center.get() : nullptr;
}

void QtTrayMenu::createNotification() {
  if (!trayStruct || !trayStruct->notification_text || !trayStruct->notification_text[0]) {
    center->clearLegacy();
    return;
  }
  const tray_qt::Message message {
    QString::fromUtf8(trayStruct->notification_title),
    QString::fromUtf8(trayStruct->notification_text),
    QString::fromUtf8(trayStruct->notification_icon),
    false,
    trayStruct->notification_cb != nullptr,
    true,
  };
  // Route Linux actions by ID. Plasma also needs direct delivery for custom artwork.
  bool native = false;
#ifdef TRAY_HAS_DBUS
  native = message.clickable || (!message.icon.isEmpty() && qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE", Qt::CaseInsensitive));
#endif
  center->legacy(message, trayStruct->notification_cb, native);
}

QIcon QtTrayMenu::lookupIcon(QString icon, const bool useTemplate) const {
  // Find icon for tray
  if (std::filesystem::exists(icon.toStdString())) {
    if (auto result = QIcon(icon); !result.isNull()) {
      if (useTemplate) {
        result.setIsMask(true);
      }
      return result;
    }
  }
  if (auto result = QIcon::fromTheme(icon); !result.isNull()) {
    return result;
  }
  return QApplication::style()->standardIcon(QStyle::SP_ComputerIcon);
}

bool QtTrayMenu::eventFilter(QObject *watched, QEvent *event) {
  qDebug() << "Event Type:" << event->type();
  return QObject::eventFilter(watched, event);
}

void QtTrayMenu::onTrayActivated(QSystemTrayIcon::ActivationReason reason) {
  if (reason != QSystemTrayIcon::Trigger) {
    return;
  }
  if (trayStruct && trayStruct->cb) {
    trayStruct->cb(trayStruct);
  } else {
    showMenu();
  }
}

void QtTrayMenu::onMenuItemTriggered() {
  const auto *action = qobject_cast<const QAction *>(sender());
  struct tray_menu *menuItem = getTrayMenuItem(action);

  if (menuItem && menuItem->cb) {
    menuItem->cb(menuItem);
  }
}

struct tray_menu *QtTrayMenu::getTrayMenuItem(const QAction *action) {
  return static_cast<struct tray_menu *>(action->property("tray_menu_item").value<void *>());
}

void QtTrayMenu::onMessageClicked() {
  if (useFallbackMenu) {
    // Qt does not supply a notification ID. Never guess which callback was meant.
    if (fallbackMenu) {
      fallbackMenu->popup(QCursor::pos());
    }
  } else if (!center->fallbackMessages().isEmpty()) {
    center->activate(0);
  }
}

void QtTrayMenu::configureAppMetadata(const QString &appName, const QString &appDisplayName, const QString &desktopName) const {
  const QString effective_name = !appName.isEmpty() ? appName : QStringLiteral("tray");
  if (!appName.isEmpty() || QApplication::applicationName().isEmpty() || QApplication::applicationName() == QStringLiteral("TrayMenuApp")) {
    QApplication::setApplicationName(effective_name);
  }

  if (!appDisplayName.isEmpty()) {
    QApplication::setApplicationDisplayName(appDisplayName);
  } else if (QApplication::applicationDisplayName().isEmpty()) {
    const QString display_name =
      (trayStruct && trayStruct->tooltip) ? QString::fromUtf8(trayStruct->tooltip) : effective_name;
    QApplication::setApplicationDisplayName(display_name);
  }

  if (!desktopName.isEmpty()) {
    QApplication::setDesktopFileName(desktopName);
    return;
  }

  if (!QApplication::desktopFileName().isEmpty()) {
    return;
  }

  QString desktop_name = QApplication::applicationName();
  if (!desktop_name.endsWith(QStringLiteral(".desktop"))) {
    desktop_name += QStringLiteral(".desktop");
  }
  QApplication::setDesktopFileName(desktop_name);
}

void QtTrayMenu::onShowMenu() const {
  if (!trayIcon) {
    return;
  }
  if (QMenu *menu = trayIcon->contextMenu(); menu != nullptr) {
    // Due to QTBUG-139921 this is currently not working on Linux/Wayland
    // with Qt-6.9+ unless menu has a transient parent (which we do not have here).
    menu->popup(QCursor::pos());
  }
}

bool QtTrayMenu::supportsMessages() {
  return QSystemTrayIcon::supportsMessages();
}

void QtTrayMenu::showFallback(const tray_qt::Message &message) {
  if (!message.legacy) {
    useFallbackMenu = true;
  }
#ifdef TRAY_HAS_DBUS
  // Legacy actions also need a menu entry when the daemon cannot handle clicks.
  if (message.clickable) {
    useFallbackMenu = true;
  }
#endif
  refreshNotifications();
  if (!supportsMessages()) {
    return;
  }
  const int timeout = message.persistent ? 0 : 10000;
  if (message.icon.isEmpty()) {
    trayIcon->showMessage(message.title, message.text, QSystemTrayIcon::Information, timeout);
  } else {
    trayIcon->showMessage(message.title, message.text, tray_qt::notificationIcon(message.icon, trayIcon->icon()), timeout);
  }
}

void QtTrayMenu::refreshNotifications() {
  if (!useFallbackMenu || !trayTopMenu) {
    return;
  }
  if (fallbackMenu) {
    trayTopMenu->removeAction(fallbackMenu->menuAction());
    fallbackMenu->deleteLater();
    fallbackMenu = nullptr;
  }
  const auto messages = center->fallbackMessages();
  if (messages.isEmpty()) {
    return;
  }
  fallbackMenu = trayTopMenu->addMenu(tr("Notifications"));
  for (auto it = messages.cbegin(); it != messages.cend(); ++it) {
    auto label = it->title.isEmpty() ? it->text : it->title + QStringLiteral(" — ") + it->text;
    const auto *action = fallbackMenu->addAction(label.replace("&", "&&"));
    connect(action, &QAction::triggered, this, [this, token = it.key()]() {
      center->finish(token, true);
    });
  }
}

void QtTrayMenu::clickMenuItem(int index) const {
  if (!trayIcon) {
    return;
  }
  const QMenu *menu = trayIcon->contextMenu();
  if (!menu) {
    return;
  }
  const QList<QAction *> actions = menu->actions();
  if (index < 0 || index >= actions.size()) {
    return;
  }
  QAction *action = actions.at(index);
  if (!action || action->isSeparator() || action->menu() != nullptr || !action->isEnabled()) {
    return;
  }
  emit action->trigger();
}

#ifdef TRAY_ENABLE_TEST_HOOKS
int QtTrayMenu::iconIsTemplate() const {
  return trayIcon ? static_cast<int>(trayIcon->icon().isMask()) : -1;
}

bool QtTrayMenu::positionMouseOverIcon() {
  if (!trayIcon) {
    return false;
  }

  const QRect iconGeometry = trayIcon->geometry();
  QPoint targetPosition;
  if (iconGeometry.isValid()) {
    targetPosition = iconGeometry.center();
  } else if (!fallbackTrayIconPosition(&targetPosition)) {
    qWarning("QtTrayMenu: tray icon geometry and screen-edge fallback are unavailable");
    return false;
  } else {
    qWarning("QtTrayMenu: tray icon geometry is unavailable; using the system panel edge");
  }

  if (!mousePositionSaved) {
    savedMousePosition = QCursor::pos();
    mousePositionSaved = true;
  }
  QCursor::setPos(targetPosition);
  const bool positioned = waitForCursorPosition(targetPosition, iconGeometry);
  if (!positioned) {
    qWarning("QtTrayMenu: could not position the mouse over the tray icon");
  }
  return positioned;
}

bool QtTrayMenu::restoreMousePosition() {
  if (!mousePositionSaved) {
    return false;
  }

  QCursor::setPos(savedMousePosition);
  const bool restored = waitForCursorPosition(savedMousePosition);
  mousePositionSaved = false;
  if (!restored) {
    qWarning("QtTrayMenu: could not restore the saved mouse position");
  }
  return restored;
}
#endif
