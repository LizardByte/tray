/**
 * @file src/NotificationImage.h
 * @brief Render tray artwork for native APIs that require a file URL.
 */
#pragma once

#include <memory>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QPixmap>
#include <QTemporaryFile>

namespace tray_qt {
  /**
   * @brief Use the current tray artwork if a requested theme icon is unavailable.
   * @param name Icon file path or theme name.
   * @param trayIcon Current tray artwork.
   * @return A notification icon, or an empty icon when none was requested.
   */
  inline QIcon notificationIcon(const QString &name, const QIcon &trayIcon) {
    if (name.isEmpty()) {
      return {};
    }
    return QFileInfo(name).isFile() ? QIcon(name) : QIcon::fromTheme(name, trayIcon);
  }

  /**
   * @brief Keep a raster copy of a file or theme icon alive for native delivery.
   * @param name Icon file path or theme name.
   * @param trayIcon Current tray artwork.
   * @return Temporary PNG file, or nullptr when artwork is unavailable.
   */
  inline std::unique_ptr<QTemporaryFile> notificationImage(const QString &name, const QIcon &trayIcon) {
    const auto icon = notificationIcon(name, trayIcon);
    if (icon.isNull()) {
      return {};
    }
    auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/tray-XXXXXX.png"));
    if (!file->open() || !icon.pixmap(128, 128).save(file.get(), "PNG")) {
      return {};
    }
    file->close();
    return file;
  }
}  // namespace tray_qt
