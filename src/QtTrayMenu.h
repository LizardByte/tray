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
#include "tray.h"

#ifdef TRAY_HAS_DBUS
  #include "linux/Notification.h"
#endif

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
   * @brief Show tray message popup
   * @param title popup title
   * @param msg popup message
   * @param callback tray message callback function
   * @param icon popup icon
   * @param msecs popup display duration
   */
  void showMessage(const QString &title, const QString &msg, std::function<void()> callback = nullptr, QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information, int msecs = 10000);

  /**
   * @brief Show tray message popup
   * @param title popup title
   * @param msg popup message
   * @param callback tray message callback function
   * @param iconPath popup icon file path
   * @param msecs popup display duration
   */
  void showMessage(const QString &title, const QString &msg, const QString &iconPath, std::function<void()> callback = nullptr, int msecs = 10000);

  /**
   * @brief Simulate click on menu item
   * @param index Menu item index to simulate click on
   */
  void clickMenuItem(int index) const;

  /**
   * @brief Simulate click on popup message
   */
  void clickMessage() const;

  /**
   * @brief Clear the stored popup message callback
   */
  void clearMessageCallback() const;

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
  void createMenu(struct tray_menu *items, QMenu *menu);
  void createNotification();
  void updateMenu(struct tray_menu *items);
  /**
   * @brief Find artwork for the tray or a notification.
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
  bool running = false;
  bool blockingEventLoop = false;
  bool useTemplateIcon = false;  ///< Whether the macOS menu bar icon uses template rendering.
  struct tray_menu *getTrayMenuItem(const QAction *action);
  /**
   * @brief Associate a callback with the current message and select its delivery backend.
   * @param title Notification summary.
   * @param body Notification text.
   * @param iconPath File or theme name, or a null string to use the Qt message icon.
   * @param icon Qt message icon.
   * @param msecs Requested display duration in milliseconds.
   * @param callback Action to run when the message is clicked.
   */
  void sendMessage(const QString &title, const QString &body, const QString &iconPath, QSystemTrayIcon::MessageIcon icon, int msecs, std::function<void()> callback);
#ifdef TRAY_HAS_DBUS
  std::unique_ptr<tray_qt::Notification> notification;
#endif
  mutable std::function<void()> notificationCallback = nullptr;
#ifdef TRAY_ENABLE_TEST_HOOKS
  QPoint savedMousePosition;
  bool mousePositionSaved = false;
#endif

private slots:
  void onExitRequested();
  void onMessageClicked() const;
  void onMenuItemTriggered();
  void onTrayActivated(QSystemTrayIcon::ActivationReason reason);
  void onShowMenu() const;
  void onUpdate(struct tray *tray, bool notify);
};
#endif  // TRAYMENU_H
