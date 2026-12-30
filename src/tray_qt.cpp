/**
 * @file src/tray_qt.cpp
 * @brief System tray implementation using Qt.
 */
// standard includes
#include <memory>
#include <string>
#include <string_view>

// qt includes
#include <QByteArray>
#include <QDebug>
#include <QMessageLogContext>
#include <QMetaObject>
#include <QString>
#include <QThread>

// local includes
#include "QtTrayMenu.h"
#include "tray.h"
#include "tray_qt.h"

namespace tray_qt {
  /**
   * @brief Process-wide state backing the C tray API.
   */
  struct State {
    std::unique_ptr<QtTrayMenu> trayMenu;  ///< Active tray menu instance.
    void (*logCallback)(int, const char *) = nullptr;  ///< Registered C logging callback.
    bool appInfoConfigured = false;  ///< Whether application metadata was explicitly configured.
    QString appName;  ///< Configured application name.
    QString appDisplayName;  ///< Configured application display name.
    QString desktopName;  ///< Configured desktop file name.
  };

  /**
   * @brief Access the process-wide tray API state.
   * @return Mutable tray API state.
   */
  State &state() {
    static State instance;
    return instance;
  }

  /**
   * @brief Run a synchronous C API operation while the caller still owns its input.
   * @param operation Work to run on the tray thread.
   */
  template<typename Operation>
  void on_tray_thread(Operation operation) {
    auto *const menu = state().trayMenu.get();
    // A stopped tray thread can no longer service a blocking queued call.
    if (!menu || !menu->notifications()) {
      return;
    }
    const auto invoke = [menu, operation]() {
      if (auto *center = menu->notifications()) {
        operation(*menu, *center);
      }
    };
    if (QThread::currentThread() == menu->thread()) {
      invoke();
    } else {
      (void) QMetaObject::invokeMethod(menu, invoke, Qt::BlockingQueuedConnection);
    }
  }

  /**
   * @brief Reject empty bodies and unknown lifetime values before replacing a live message.
   * @param notification Caller-provided notification or nullptr.
   * @return True if the request can be submitted.
   */
  bool valid(const tray_notification *notification) {
    return notification && notification->text && notification->text[0] &&
           (notification->lifetime == TRAY_NOTIFICATION_DEFAULT || notification->lifetime == TRAY_NOTIFICATION_PERSISTENT);
  }

  /**
   * @brief Apply configured Qt application metadata to the active Qt tray menu.
   * @param allow_defaults Whether empty app info values should apply fallback defaults.
   */
  void apply_app_info(const bool allow_defaults = true) {
    const auto &current_state = state();
    if (!current_state.appInfoConfigured || current_state.trayMenu == nullptr) {
      return;
    }
    if (!allow_defaults && current_state.appName.isEmpty() && current_state.appDisplayName.isEmpty()) {
      return;
    }

    current_state.trayMenu->configureAppMetadata(current_state.appName, current_state.appDisplayName, current_state.desktopName);
  }

  std::string select_platform_plugins(
    const std::string_view requested_platform,
    const std::string_view session_type,
    const std::string_view wayland_display,
    const std::string_view x11_display
  ) {
    if (!requested_platform.empty()) {
      return std::string {requested_platform};
    }

    std::string platforms;
    const auto append_platform = [&platforms](const std::string_view platform) {
      if (!platforms.empty()) {
        platforms.push_back(';');
      }
      platforms.append(platform);
    };
    const bool prefer_x11 = session_type == "x11" || session_type == "X11";

    if (prefer_x11 && !x11_display.empty()) {
      append_platform("xcb");
    }
    if (!wayland_display.empty()) {
      append_platform("wayland");
    }
    if (!prefer_x11 && !x11_display.empty()) {
      append_platform("xcb");
    }
    append_platform("minimal");
    return platforms;
  }

  /**
   * @brief Configure Linux Qt platform candidates with a headless fallback.
   */
  void configure_platform() {
#if defined(__linux__)
    const auto requested_platform = qgetenv("QT_QPA_PLATFORM");
    const auto platforms = select_platform_plugins(
      requested_platform.toStdString(),
      qgetenv("XDG_SESSION_TYPE").toStdString(),
      qgetenv("WAYLAND_DISPLAY").toStdString(),
      qgetenv("DISPLAY").toStdString()
    );
    if (requested_platform.isEmpty()) {
      const auto qt_platforms = QByteArray::fromStdString(platforms);
      qputenv("QT_QPA_PLATFORM", qt_platforms);
      qDebug() << "QtTrayMenu: configured platform fallback chain:" << qt_platforms;
    }
#endif
  }

  /**
   * @brief Qt message handler that forwards to the registered log callback.
   * @param type The Qt message type.
   * @param msg The message string.
   */
  void qt_message_handler(QtMsgType type, const QMessageLogContext &, const QString &msg) {
    if (state().logCallback == nullptr) {
      return;
    }
    int level;
    switch (type) {
      case QtDebugMsg:
        level = 0;
        break;
      case QtInfoMsg:
        level = 1;
        break;
      case QtWarningMsg:
        level = 2;
        break;
      default:
        level = 3;
        break;
    }
    state().logCallback(level, msg.toUtf8().constData());
  }
}  // namespace tray_qt

extern "C" {
  void tray_set_app_info(const char *app_name, const char *app_display_name, const char *desktop_name) {
    auto &state = tray_qt::state();
    state.appInfoConfigured = true;
    state.appName = app_name != nullptr ? QString::fromUtf8(app_name) : QString();
    state.appDisplayName = app_display_name != nullptr ? QString::fromUtf8(app_display_name) : QString();
    state.desktopName = desktop_name != nullptr ? QString::fromUtf8(desktop_name) : QString();

    tray_qt::apply_app_info();
  }

  int tray_init(struct tray *tray) {
    return tray_init_with_options(tray, 0);
  }

  int tray_init_with_options(struct tray *tray, const unsigned int options) {
    auto &state = tray_qt::state();
    if (state.trayMenu == nullptr) {
      tray_qt::configure_platform();
      // Create a new unique pointer to QtTrayMenu instance
      state.trayMenu = std::make_unique<QtTrayMenu>();
      tray_qt::apply_app_info(false);
    }

    if (const auto result = state.trayMenu->init(tray, false, options); result < 0) {
      // Tray init failed. Clean up and return error.
      tray_exit();
      return result;
    }
    tray_qt::apply_app_info();

    if (!QtTrayMenu::supportsMessages() && !state.trayMenu->notifications()->hasBackend()) {
      // Notification support is unavailable. Clean up and return error.
      tray_exit();
      return -1;
    }

    // Fire notification if there is one
    state.trayMenu->createNotification();
    return 0;
  }

  int tray_loop(int blocking) {
    if (tray_qt::state().trayMenu == nullptr) {
      return -1;
    }
    return tray_qt::state().trayMenu->loop(blocking);
  }

  void tray_update(struct tray *tray) {  // NOSONAR(cpp:S995): C API requires this exact mutable-pointer signature
    tray_qt::on_tray_thread([tray](QtTrayMenu &menu, auto &) {
      menu.update(tray);
    });
  }

  tray_notification_id tray_notify(const struct tray_notification *notification) {
    tray_notification_id id = 0;
    if (tray_qt::valid(notification)) {
      tray_qt::on_tray_thread([&id, notification](auto &, auto &center) {
        id = center.post(*notification);
      });
    }
    return id;
  }

  int tray_notification_update(tray_notification_id id, const struct tray_notification *notification) {
    bool updated = false;
    if (id && tray_qt::valid(notification)) {
      tray_qt::on_tray_thread([&updated, id, notification](auto &, auto &center) {
        updated = center.update(id, *notification);
      });
    }
    return updated ? 0 : -1;
  }

  int tray_notification_close(tray_notification_id id) {
    bool closed = false;
    tray_qt::on_tray_thread([&closed, id](auto &, auto &center) {
      closed = center.close(id);
    });
    return closed ? 0 : -1;
  }

  void tray_notification_close_all(void) {
    tray_qt::on_tray_thread([](auto &, auto &center) {
      center.closeAll();
    });
  }

  void tray_exit(void) {
    if (tray_qt::state().trayMenu == nullptr) {
      return;
    }
    tray_qt::state().trayMenu->exit();
  }

  void tray_set_log_callback(void (*cb)(int level, const char *msg)) {  // NOSONAR(cpp:S5205): C API requires a plain function pointer callback type
    tray_qt::state().logCallback = cb;
    if (cb != nullptr) {
      qInstallMessageHandler(tray_qt::qt_message_handler);
    } else {
      qInstallMessageHandler(nullptr);
    }
  }

  void tray_show_menu(void) {
    if (tray_qt::state().trayMenu == nullptr) {
      return;
    }
    tray_qt::state().trayMenu->showMenu();
  }

#ifdef TRAY_ENABLE_TEST_HOOKS
  int tray_notification_native_status(tray_notification_id id) {
    int status = -1;
    tray_qt::on_tray_thread([&status, id](auto &, auto &center) {
      status = center.nativeStatus(id);
    });
    return status;
  }

  void tray_simulate_notification_click_by_id(tray_notification_id id) {
    if (id) {
      tray_qt::on_tray_thread([id](auto &, auto &center) {
        center.activate(id);
      });
    }
  }

  int tray_icon_is_template(void) {
    const auto &tray_menu = tray_qt::state().trayMenu;
    return tray_menu != nullptr ? tray_menu->iconIsTemplate() : -1;
  }

  int tray_position_mouse_over_icon(void) {
    if (tray_qt::state().trayMenu == nullptr) {
      return -1;
    }
    return tray_qt::state().trayMenu->positionMouseOverIcon() ? 0 : -1;
  }

  int tray_restore_mouse_position(void) {
    if (tray_qt::state().trayMenu == nullptr) {
      return -1;
    }
    return tray_qt::state().trayMenu->restoreMousePosition() ? 0 : -1;
  }
#endif

  void tray_simulate_menu_item_click(int index) {
    if (tray_qt::state().trayMenu == nullptr) {
      return;
    }
    tray_qt::state().trayMenu->clickMenuItem(index);
  }

  void tray_simulate_notification_click(void) {
    tray_qt::on_tray_thread([](auto &, auto &center) {
      center.activate(0);
    });
  }

}  // extern "C"
