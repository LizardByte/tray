/**
 * @file src/tray.h
 * @brief Definition of the tray API.
 */
#ifndef TRAY_H
#define TRAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

  /**
   * @brief Tray menu item.
   */
  struct tray_menu;

  /**
   * @brief Tray icon.
   */
  struct tray {
    const char *icon;  ///< Icon to display.
    const char *tooltip;  ///< Tooltip to display.
    const char *notification_icon;  ///< Icon to display in the notification.
    const char *notification_text;  ///< Text to display in the notification.
    const char *notification_title;  ///< Title to display in the notification.
    void (*notification_cb)();  ///< Callback to invoke when the notification is clicked.
    void (*cb)(struct tray *);  ///< Callback for left click, leave null to just open menu
    struct tray_menu *menu;  ///< Menu items.
    const int iconPathCount;  ///< Number of icon paths.
    const char *allIconPaths[];  ///< Array of icon paths.
  };

  /**
   * @brief Tray menu item.
   */
  struct tray_menu {
    const char *text;  ///< Text to display.
    int disabled;  ///< Whether the item is disabled.
    int checked;  ///< Whether the item is checked.
    int checkbox;  ///< Whether the item is a checkbox.

    void (*cb)(struct tray_menu *);  ///< Callback to invoke when the item is clicked.
    void *context;  ///< Context to pass to the callback.

    struct tray_menu *submenu;  ///< Submenu items.
  };

  /**
   * @brief Create tray icon.
   * @param tray The tray to initialize.
   * @return 0 on success, -1 on error.
   */
  int tray_init(struct tray *tray);

  /**
   * @brief Optional rendering behavior for the tray icon.
   */
  enum tray_option {
    TRAY_OPTION_TEMPLATE_ICON = 1 << 0,  ///< Render file-backed macOS menu bar icons as template images.
  };

  /**
   * @brief Create a tray icon with the requested options.
   *
   * Options apply to the tray icon at initialization and on subsequent updates.
   * The template icon option applies only to the macOS menu bar.
   * @param tray The tray to initialize.
   * @param options Bitmask of tray_option values, or zero for default behavior.
   * @return 0 on success, -1 on error.
   */
  int tray_init_with_options(struct tray *tray, unsigned int options);

  /**
   * @brief Run one iteration of the UI loop.
   * @param blocking Whether to block the call or not.
   * @return 0 on success, -1 if tray_exit() was called.
   */
  int tray_loop(int blocking);

  /**
   * @brief Update the tray icon and menu.
   *
   * Updating labels, flags, callbacks or notifications preserves existing menu actions.
   * Changing the number or kind of items rebuilds the affected menu level.
   * @param tray The tray to update.
   */
  void tray_update(struct tray *tray);

  /** @brief Handle for an independent notification. Zero is invalid. */
  typedef uint64_t tray_notification_id;

  /** @brief Requested notification lifetime, subject to desktop policy. */
  enum tray_notification_lifetime {
    TRAY_NOTIFICATION_DEFAULT = 0,  ///< Let the desktop choose the banner duration and history policy.
    TRAY_NOTIFICATION_PERSISTENT = 1,  ///< Request a banner that remains until dismissed or closed.
  };

  /**
   * @brief Independent notification. Initialize unused fields to zero.
   *
   * Strings are copied during the call. The caller owns context and must keep it
   * valid until activation, replacement, close or tray shutdown. A callback runs
   * at most once, on the tray thread, after its handle has been retired.
   */
  struct tray_notification {
    const char *title;  ///< Optional UTF-8 title.
    const char *text;  ///< Required nonempty UTF-8 body.
    const char *icon;  ///< Optional image path or theme name.
    enum tray_notification_lifetime lifetime;  ///< Requested presentation.
    void (*cb)(tray_notification_id id, void *context);  ///< Optional click callback.
    void *context;  ///< Opaque argument passed to cb.
  };

  /**
   * @brief Post a notification independent of tray_update() and other notifications.
   * @param notification Message to deliver. Requires a running tray.
   * @return Nonzero handle on acceptance, zero on invalid input or inactive tray.
   * Delivery is asynchronous and subject to system notification settings.
   */
  tray_notification_id tray_notify(const struct tray_notification *notification);

  /**
   * @brief Replace one notification, preserving its handle.
   * @param id Handle returned by tray_notify().
   * @param notification New message and callback.
   * @return Zero on acceptance or -1 on invalid input or unknown handle.
   */
  int tray_notification_update(tray_notification_id id, const struct tray_notification *notification);

  /**
   * @brief Invalidate one callback and request removal from the desktop.
   * @param id Handle returned by tray_notify().
   * @return Zero on success or -1 on unknown handle.
   */
  int tray_notification_close(tray_notification_id id);

  /** @brief Close all independent notifications, leaving the legacy tray_update() message alone. */
  void tray_notification_close_all(void);

  /**
   * @brief Force show the tray menu (for testing purposes).
   */
  void tray_show_menu(void);

#ifdef TRAY_ENABLE_TEST_HOOKS
  /**
   * @brief Check native delivery of a notification in tests.
   * @param id Independent notification handle, or zero for the legacy message.
   * @return One if delivered, zero if pending, or -1 on fallback or an inactive handle.
   */
  int tray_notification_native_status(tray_notification_id id);

  /**
   * @brief Simulate a specific independent notification click.
   * @param id Handle returned by tray_notify().
   */
  void tray_simulate_notification_click_by_id(tray_notification_id id);

  /**
   * @brief Check whether the active tray icon is marked as a template image (for testing purposes).
   * @return 1 for a template icon, 0 for a regular icon, or -1 when no icon is active.
   */
  int tray_icon_is_template(void);

  /**
   * @brief Position the mouse over the tray icon (for testing purposes).
   * @return 0 on success, -1 if the tray icon geometry is unavailable.
   */
  int tray_position_mouse_over_icon(void);

  /**
   * @brief Restore the mouse position saved by tray_position_mouse_over_icon().
   * @return 0 on success, -1 if no saved position exists or the cursor could not be restored.
   */
  int tray_restore_mouse_position(void);
#endif

  /**
   * @brief Simulate a notification click, invoking the notification callback (for testing purposes).
   *
   * Triggers the stored notification callback as if the user clicked the notification.
   */
  void tray_simulate_notification_click(void);

  /**
   * @brief Simulate clicking a top-level menu item by index (for testing purposes).
   *
   * Triggers the QAction associated with the given top-level menu index
   * (separators and submenus are ignored).
   *
   * @param index Zero-based index in the top-level tray menu.
   */
  void tray_simulate_menu_item_click(int index);

  /**
   * @brief Terminate UI loop.
   */
  void tray_exit(void);

  /**
   * @brief Set a callback for log messages produced by the tray library.
   *
   * The callback is installed as a Qt message handler so all Qt diagnostic
   * output is routed through it.
   *
   * @param cb Callback invoked with level (0=debug, 1=info, 2=warning, 3=error)
   *   and the message string. Pass NULL to restore the default logging behaviour.
   */
  void tray_set_log_callback(void (*cb)(int level, const char *msg));

  /**
   * @brief Set application metadata used by the tray library.
   *
   * Must be called before tray_init(). Sets the Qt application name, display
   * name, and desktop file name.
   *
   * @param app_name Application name used as a technical identifier (e.g., for
   *   D-Bus registration). Converted to lowercase automatically. NULL uses the
   *   default ("tray").
   * @param app_display_name Human-readable name shown in notifications and UI.
   *   NULL derives from the tray tooltip or falls back to app_name.
   * @param desktop_name Desktop file name for D-Bus. NULL appends ".desktop"
   *   to app_name.
   */
  void tray_set_app_info(const char *app_name, const char *app_display_name, const char *desktop_name);

#ifdef __cplusplus
}  // extern "C"
#endif

#endif /* TRAY_H */
