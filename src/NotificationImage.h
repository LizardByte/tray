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
   * @brief Keep a raster copy of a file or theme icon alive for native delivery.
   * @param name Icon file path or theme name.
   * @return Temporary PNG file, or nullptr when artwork is unavailable.
   */
  inline std::unique_ptr<QTemporaryFile> notificationImage(const QString &name) {
    if (name.isEmpty()) {
      return {};
    }
    const QIcon icon = QFileInfo(name).isFile() ? QIcon(name) : QIcon::fromTheme(name);
    auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/tray-XXXXXX.png"));
    if (icon.isNull() || !file->open() || !icon.pixmap(128, 128).save(file.get(), "PNG")) {
      return {};
    }
    file->close();
    return file;
  }
}  // namespace tray_qt
