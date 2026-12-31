<div align="center">
  <img
    src="tray.svg"
    alt="tray icon"
    width="256"
  />
  <h1 align="center">tray</h1>
  <h4 align="center">Cross-platform implementation of a system tray icon with a popup menu and notifications.</h4>
</div>

<div align="center">
  <a href="https://github.com/LizardByte/tray"><img src="https://img.shields.io/github/stars/lizardbyte/tray.svg?logo=github&style=for-the-badge" alt="GitHub stars"></a>
  <a href="https://github.com/LizardByte/tray/actions/workflows/ci.yml?query=branch%3Amaster"><img src="https://img.shields.io/github/actions/workflow/status/lizardbyte/tray/ci.yml.svg?branch=master&label=CI%20build&logo=github&style=for-the-badge" alt="GitHub Workflow Status (CI)"></a>
  <a href="https://codecov.io/gh/LizardByte/tray"><img src="https://img.shields.io/endpoint.svg?url=https%3A%2F%2Fapp.lizardbyte.dev%2Fdashboard%2Fshields%2Fcodecov%2Ftray.json&style=for-the-badge&logo=codecov" alt="Codecov"></a>
  <a href="https://sonarcloud.io/project/overview?id=LizardByte_tray"><img src="https://img.shields.io/sonar/quality_gate/LizardByte_tray.svg?server=https%3A%2F%2Fsonarcloud.io&style=for-the-badge&logo=sonarqubecloud&label=sonarcloud" alt="SonarCloud"></a>
</div>

# Overview

## ℹ️ About

Cross-platform C++17 Qt-backed system tray icon with a popup menu and notifications.

This is a fork of
[dmikushin/tray](https://github.com/dmikushin/tray) and is intended to add additional features required for our own
[Sunshine](https://github.com/LizardByte/Sunshine) project.

This fork adds the following features:

- system tray notifications
- unit tests
- code coverage
- refactored code, e.g., moved source code into the `src` directory
- doxygen documentation and readthedocs configuration
- all platforms use QT-based implementation

## 🖼️ Screenshots

<div class="dockle-tabs">

<details open>
<summary>Linux</summary>

![Linux tray menu](docs/images/tray_menu_left_click_linux.png)
![Linux notification](docs/images/tray_notification_svg_icon_linux.png)

</details>

<details>
<summary>macOS</summary>

![macOS tray menu](docs/images/tray_menu_left_click_macos.png)

</details>

<details>
<summary>Windows</summary>

![Windows tray menu](docs/images/tray_menu_left_click_windows.png)
![Windows notification](docs/images/tray_notification_svg_icon_windows.png)

</details>

</div>

## 🖥️ Supported platforms

* Linux
* macOS
* Windows

## 📋 Prerequisites

* CMake
* [Ninja](https://ninja-build.org/), to have the same build commands on all platforms.
* C++17 compiler
* Qt5 or Qt6 Widgets and Svg modules
* Optional Qt DBus module for native Linux notifications
* Optional C++/WinRT headers for native Windows notifications

### Platform Dependencies

Install either Qt6 _or_ Qt5.

<div class="dockle-tabs">

<details open>
<summary>Arch</summary>

```bash
# Qt6
sudo pacman -S qt6-base qt6-svg

# Qt5
sudo pacman -S qt5-base qt5-svg
```

</details>

<details>
<summary>Debian/Ubuntu</summary>

```bash
# Qt6
sudo apt install qt6-base-dev qt6-svg-dev

# Qt5
sudo apt install qtbase5-dev libqt5svg5-dev
```

</details>

<details>
<summary>Fedora</summary>

```bash
# Qt6
sudo dnf install qt6-qtbase-devel qt6-qtsvg-devel

# Qt5
sudo dnf install qt5-qtbase-devel qt5-qtsvg-devel
```

</details>

<details>
<summary>macOS</summary>

```bash
brew install cmake ninja qtbase qtsvg
```

</details>

<details>
<summary>Windows (MSYS2 UCRT64)</summary>

```bash
pacman -S mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-cppwinrt \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-qt6-svg
```

</details>

</div>

## 🛠️ Building

```bash
mkdir -p build
cmake -G Ninja -B build -S .
ninja -C build
```

## ⚙️ Python Tooling

Install [uv](https://docs.astral.sh/uv/) and initialize the shared tooling submodule:

```bash
git submodule update --init --recursive third-party/lizardbyte-common
uv run --project third-party/lizardbyte-common --locked --only-group lint-c \
  python third-party/lizardbyte-common/scripts/update_clang_format.py
```

## ▶️ Demo

Execute the `tray_example` application:

```bash
./build/tray_example
```

## ✅ Tests

Execute the `tests` application:

```bash
./build/tests/test_tray
```

### Native notification tests

CI configures CMake with `-DTRAY_TEST_NATIVE_NOTIFICATIONS=ON`. These desktop tests require
delivery through the platform service. A missing backend, Qt fallback or timeout fails the run.
Alongside the `tray_update()` screenshots, CI captures PNG, ICO, Qt theme and SVG icons by
updating one native notification. On Linux, the test requests persistence to keep the banner
visible throughout capture. If Plasma acknowledges a live notification but the banner area stays
unchanged, CI refreshes the handle once and records the refresh in the test XML. Both deliveries
must be native. Separate tests verify default delivery.

Both suites use the installed `mail-message-new` icon, so the artwork varies by platform and theme.
For PNG, ICO and SVG files, CI checks that each native screenshot shows the icon's background
color at notification size. The check scans the entire saved image so other cards can appear
above the test notification on macOS. Linux and Windows also check the legacy screenshots.
Inspect the themed icons visually. Simulated clicks test callback routing separately.

Use an interactive desktop with a session bus and notification service on Linux. On Windows the
test process registers a temporary AppUserModelID for the current user and removes it at teardown.
On macOS, use a desktop session with screen recording and input control permissions.
Run the bundled test from the directory containing the app.
This keeps the icon fixtures and test results outside the bundle. CI uses an ad hoc signature
if the bundle doesn't already verify. No signing certificate is needed. After Qt starts, the
native delivery tests register the app with Launch Services and request provisional permission.
The screenshot test opens Notification Center with Fn-N or the menu bar clock. It saves
a diagnostic image with a `_failed.png` suffix if the notification area stays unchanged.

```bash
cd build/tests
codesign --verify --strict test_tray.app || codesign --force --sign - test_tray.app
./test_tray.app/Contents/MacOS/test_tray
codesign --verify --strict test_tray.app
```

## 📘 Icon formats

The `tray.icon`, `tray.notification_icon` and `tray_notification.icon` fields accept a path to an image file
or an icon theme name. Relative file paths are resolved from the process working directory, so applications
should copy or install icon files where the running process can find them.

SVG, ICO, PNG, and Qt theme icon names are supported.

For the most predictable cross-platform behavior, use SVG or PNG files. Pass Qt theme icons by name,
such as `mail-message-new`. If Qt cannot find a requested theme icon, notifications use the current tray
icon. Leaving the notification icon unset keeps the platform default. The native screenshot test requires
the installed theme icon to resolve so that a missing icon cannot pass as a successful theme test.

## Notifications

Use `tray_notify()` after initializing the tray to keep more than one notification active.
The returned handle identifies one message, even after a menu update. For example, a pairing
request can remain clickable while stream status changes.

```c
static void open_pairing(tray_notification_id id, void *context) {
  // Open the pairing UI. The handle has already been retired.
}

static void show_messages(void) {
  struct tray_notification request = {
    .title = "Pairing request",
    .text = "Click to enter a PIN.",
    .lifetime = TRAY_NOTIFICATION_PERSISTENT,
    .cb = open_pairing,
  };
  tray_notification_id pairing = tray_notify(&request);

  struct tray_notification status = {.title = "Stream", .text = "Started"};
  tray_notification_id stream = tray_notify(&status);
  // Later, when the stream pauses
  status.text = "Paused";
  tray_notification_update(stream, &status);
  // When the pairing request expires
  tray_notification_close(pairing);
}
```

A zero handle means the input was invalid or the tray was inactive. Delivery is asynchronous.
Strings are copied before the call returns. The caller owns `context` and must keep it alive until
the message is activated, replaced, closed or the tray exits. Callbacks run at most once on the
tray thread. Updating or closing an unknown handle returns `-1`. Use `tray_notification_close_all()`
to withdraw all independent messages. Close obsolete messages explicitly, since some systems
do not report dismissal from history. Tray shutdown invalidates all handles and requests removal.
Callbacks only work while the application is running.

When a worker calls `tray_update()` or a notification API, it waits for the tray thread to process
the call. Keep `tray_loop()` running while workers need the tray. Shutdown cancels queued calls
and releases their callers before the loop stops. A cancelled `tray_notify()` returns zero.

### Desktop behavior

`TRAY_NOTIFICATION_DEFAULT` lets the desktop choose when the banner fades. The entry may remain
in notification history. `TRAY_NOTIFICATION_PERSISTENT` requests that the banner stay visible
until dismissed. User settings control visibility, grouping, history and the number of banners on screen.

* **Linux** uses the freedesktop notification service through Qt DBus. If the service reports
  no action support, clickable messages fall back to the **Notifications** submenu. Other messages
  still use native delivery. A persistent message requests a zero expiration timeout.
* **Windows** uses WinRT toast notifications with a separate tag per delivery. Persistent messages
  use the reminder scenario with a Dismiss button. Register an AppUserModelID for the desktop app
  and set the process AppUserModelID or supply the registered ID as the third argument to
  `tray_set_app_info()`. The small header icon comes from the app registration (for example, the
  `IconUri` value for an unpackaged app). The larger icon comes from `tray_notification.icon`.
  Tray does not install shortcuts or change registry settings. Run notification
  delivery in the signed-in user's unelevated process. Service hosts need a user-session process.
* **macOS** uses UserNotifications in a bundled application. The application must request alert
  permission. Choose the persistent alert style in System Settings to keep banners visible.
  Tray leaves an existing notification center delegate in place and uses the Qt fallback in that case.

If the native backend is unavailable or rejects delivery, tray uses Qt's regular balloon and adds
independent entries to a **Notifications** submenu. Qt does not identify the clicked balloon.
On Linux builds with Qt DBus, open the list from the tray menu. Qt can report clicks on unrelated
notifications, so a balloon click cannot open the list there. On other builds, clicking a fallback
balloon opens the list.
Selecting an entry removes it and invokes its callback if provided. Qt controls balloon expiry
and cannot withdraw individual balloons.

### Existing callers

The fields on `struct tray` still describe one message. A new `tray_update()` replaces its callback,
and clearing `notification_text` cancels it. Neither operation affects independent handles.
On Linux with Qt DBus, legacy messages with a callback use the notification service so clicks can
be matched to the correct message. KDE Plasma also uses this path for custom icons. If the service
rejects a clickable message or lacks action support, select it from the **Notifications** submenu.
Other legacy messages continue to use Qt's regular tray API.

## 📚 API

Tray structure defines an icon and a menu.
Menu is a NULL-terminated array of items.
Menu item defines menu text, menu checked and disabled (grayed) flags and a
callback with some optional context pointer.

```c
struct tray {
  char *icon;
  struct tray_menu *menu;
};

struct tray_menu {
  char *text;
  int disabled;
  int checked;

  void (*cb)(struct tray_menu *);
  void *context;

  struct tray_menu *submenu;
};
```

* `int tray_init(struct tray *)` - creates tray icon. Returns -1 if tray icon/menu can't be created.
* `void tray_update(struct tray *)` - updates tray icon and menu.
* `int tray_loop(int blocking)` - runs one iteration of the UI loop. Returns -1 if `tray_exit()` has been called.
* `void tray_exit()` - terminates UI loop.

All functions are meant to be called from the UI thread only.

Menu arrays must be terminated with a NULL item, e.g. the last item in the
array must have text field set to NULL.

## 📄 License

This software is distributed under [MIT license](http://www.opensource.org/licenses/mit-license.php),
so feel free to integrate it in your commercial products.
