/**
 * @file src/QtTrayMenu.h
 * @brief Declarations for Qt tray menu implemenation
 */
#ifndef TRAYMENU_H
#define TRAYMENU_H

// standard includes
#include <array>
#include <functional>
#include <memory>
#include <mutex>

// qt includes
#include <QMenu>
#include <QObject>
#include <QString>
#include <QSystemTrayIcon>

// conditional includes
#ifdef TRAY_ENABLE_TEST_HOOKS
  #include <QPoint>
#endif

// local includes
#include "NotificationCenter.h"
#include "tray.h"

/**
 * @brief Wrapper class for platfrom-independent Qt-based tray menu.
 */
class QtTrayMenu: public QObject {
  Q_OBJECT

public:
  /**
   * @brief Create a QtTrayMenu instance
   * @param parent optional parent Qt object
   * @param debug if true isntall eventFilter for debug logging
   */
  explicit QtTrayMenu(QObject *parent = nullptr, bool debug = false);

  /**
   * @brief Create a QtTrayMenu instance
   * @param argc argument count for QApplication (if that needs to be created)
   * @param argv argument list for QApplication (if that needs to be created)
   * @param parent optional parent Qt object
   * @param debug if true isntall eventFilter for debug logging
   */
  explicit QtTrayMenu(int argc, char **argv, QObject *parent = nullptr, bool debug = false);

  ~QtTrayMenu() override;
  /**
   * @brief QObject override to filter events on watched object
   * @param watched object watched for event
   * @param event event on object
   * @return true if event should be filtered out and not be processed further
   * @see https://doc.qt.io/qt-6/qobject.html#eventFilter
   */
  bool eventFilter(QObject *watched, QEvent *event) override;

  /**
   * @brief Initialize tray with given structure
   * @param tray struct containing tray configuration
   * @param notification fire tray notification if true
   * @param options Rendering options for the tray icon
   * @return 0 on success
   */
  int init(struct tray *tray, bool notification = true, unsigned int options = 0);

  /**
   * @brief Process tray loop events
   * @param blocking if true the function call will block until QtTrayMenu exits
   * @return 0 on successful processing if non-blocking, -1 otherwise
   */
  int loop(int blocking);

  /**
   * @brief Configure metadata for QApplication
   * @param appName the applications name
   * @param appDisplayName the applications display name
   * @param desktopName the applications desktop file name
   */
  void configureAppMetadata(const QString &appName, const QString &appDisplayName, const QString &desktopName) const;

  /**
   * @brief Return the notification center while this tray is running.
   * @return The active center or nullptr after shutdown.
   */
  tray_qt::NotificationCenter *notifications();

  /**
   * @brief Wait for the tray thread to handle a worker call or cancel it during shutdown.
   * @param operation Wrapper that checks notifications() before accessing the active session.
   */
  void invokeFromWorker(std::function<void()> operation);

  /** @brief Deliver or clear the legacy message from the current tray structure. */
  void createNotification();

  /**
   * @brief Simulate click on menu item
   * @param index Menu item index to simulate click on
   */
  void clickMenuItem(int index) const;

#ifdef TRAY_ENABLE_TEST_HOOKS
  /**
   * @brief Check whether the active tray icon is marked as a template image.
   * @return 1 for a template icon, 0 for a regular icon, or -1 when no icon is active.
   */
  int iconIsTemplate() const;

  /**
   * @brief Move the mouse cursor to the center of the tray icon.
   * @return true if the tray icon has valid screen geometry and the cursor was moved
   */
  bool positionMouseOverIcon();

  /**
   * @brief Restore the mouse cursor position saved by positionMouseOverIcon().
   * @return true if a saved position existed and the cursor was restored
   */
  bool restoreMousePosition();
#endif

  /**
   * @brief Check if QtTrayMenu supports messages
   * @return true if messages can be shown
   */
  static bool supportsMessages();

signals:
  /**
   * @brief Exit tray and cleanup resources
   */
  void exit();

  /**
   * @brief Update tray configuration
   * @param tray struct containing tray configuration
   * @param notify fire tray notification if true
   */
  void update(struct tray *tray, bool notify = true);

  /**
   * @brief Show tray context menu
   */
  void showMenu() const;

private:
  void refreshNotifications();
  void showFallback(const tray_qt::Message &message);
  /**
   * @brief Synchronize one menu level while preserving actions cached by the tray host.
   * @param menu Existing root menu or submenu.
   * @param items Null-terminated array of items, or null for an empty menu.
   */
  void updateMenu(QMenu &menu, struct tray_menu *items);
  /**
   * @brief Find artwork for the tray.
   * @param icon Icon path or theme name.
   * @param useTemplate Whether to mark file-backed artwork as a template image.
   * @return The requested icon or a fallback icon.
   */
  QIcon lookupIcon(QString icon, bool useTemplate = false) const;
  int defaultArgc = 1;
  std::array<char, 12> defaultArgv0 {'T', 'r', 'a', 'y', 'M', 'e', 'n', 'u', 'A', 'p', 'p', '\0'};
  std::array<char *, 2> defaultArgv {defaultArgv0.data(), nullptr};
  QApplication *app = nullptr;
  std::unique_ptr<QSystemTrayIcon> trayIcon;
  std::unique_ptr<QMenu> trayTopMenu;
  struct tray *trayStruct = nullptr;
  std::mutex workerMutex;  ///< Serialize worker submissions with changes to running.
  QObject workerCalls;  ///< Dedicated receiver so shutdown can drain only synchronous worker calls.
  bool running = false;
  bool blockingEventLoop = false;
  bool useTemplateIcon = false;  ///< Whether the macOS menu bar icon uses template rendering.
  struct tray_menu *getTrayMenuItem(const QAction *action);
  std::unique_ptr<tray_qt::NotificationCenter> center;
  QMenu *fallbackMenu = nullptr;  ///< Owned by the current tray menu.
  bool useFallbackMenu = false;  ///< Qt balloon clicks do not identify the clicked message.
#ifdef TRAY_ENABLE_TEST_HOOKS
  QPoint savedMousePosition;
  bool mousePositionSaved = false;
#endif

private slots:
  void onExitRequested();
  void onMessageClicked();
  void onMenuItemTriggered();
  void onTrayActivated(QSystemTrayIcon::ActivationReason reason);
  void onShowMenu() const;
  void onUpdate(struct tray *tray, bool notify);
};
#endif  // TRAYMENU_H
