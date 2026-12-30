/**
 * @file src/windows/Notification.cpp
 * @brief In-process Windows toast delivery for registered desktop applications.
 */
// Windows headers must precede Qt's signals and slots macros.
#include <Windows.h>
// Windows shell and runtime
#include <ShObjIdl.h>
#include <winrt/windows.data.xml.dom.h>
#include <winrt/windows.foundation.h>
#ifdef TRAY_ENABLE_TEST_HOOKS
  #include <winrt/windows.foundation.collections.h>
#endif
#include <winrt/windows.ui.notifications.h>

// standard includes
#include <map>
#include <utility>

// qt includes
#include <QCoreApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QUrl>
#include <QXmlStreamWriter>

// local includes
#include "NotificationCenter.h"
#include "NotificationImage.h"

namespace tray_qt {
  namespace {
    using namespace winrt::Windows::UI::Notifications;

    /** @brief Prefer the registered process identity, falling back to configured desktop metadata. */
    QString applicationId() {
      PWSTR name = nullptr;
      if (SUCCEEDED(GetCurrentProcessExplicitAppUserModelID(&name))) {
        const auto id = QString::fromWCharArray(name);
        CoTaskMemFree(name);
        return id;
      }
      const auto desktop = QGuiApplication::desktopFileName();
      // The default Linux desktop file name is not a registered Windows identifier.
      return desktop.endsWith(QStringLiteral(".desktop")) ? QString() : desktop;
    }

    /** @brief A first toast can precede creation of the app's notification settings entry. */
    bool notificationsEnabled(const ToastNotifier &notifier) {
      try {
        return notifier.Setting() == NotificationSetting::Enabled;
      } catch (const winrt::hresult_error &error) {
        if (error.code() != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) {
          throw;
        }
        return true;
      }
    }

    /** @brief Build escaped ToastGeneric XML. Windows requires a button on reminders. */
    QString toastXml(const Message &message, const QTemporaryFile *image) {
      QString xml;
      QXmlStreamWriter writer(&xml);
      writer.writeStartElement("toast");
      if (message.persistent) {
        writer.writeAttribute("scenario", "reminder");
      }
      writer.writeStartElement("visual");
      writer.writeStartElement("binding");
      writer.writeAttribute("template", "ToastGeneric");
      if (image) {
        writer.writeEmptyElement("image");
        writer.writeAttribute("placement", "appLogoOverride");
        writer.writeAttribute("src", QUrl::fromLocalFile(image->fileName()).toString(QUrl::FullyEncoded));
      }
      if (!message.title.isEmpty()) {
        writer.writeTextElement("text", message.title);
      }
      writer.writeTextElement("text", message.text);
      writer.writeEndElement();
      writer.writeEndElement();
      if (message.persistent) {
        writer.writeStartElement("actions");
        writer.writeEmptyElement("action");
        writer.writeAttribute("activationType", "system");
        writer.writeAttribute("arguments", "dismiss");
        writer.writeAttribute("content", "");
        writer.writeEndElement();
      }
      writer.writeEndElement();
      return xml;
    }

    /** @brief Keep each WinRT object alive while its notification is in history. */
    struct Toast {
      winrt::hstring appId;
      ToastNotification notification;
      std::unique_ptr<QTemporaryFile> image;
    };

    class WindowsNotifications final: public NotificationBackend {
    public:
      bool show(quint64 token, const Message &message) override {
        const auto id = applicationId();
        if (id.isEmpty()) {
          return false;
        }
        try {
          const winrt::hstring appId(id.toStdWString());
          const auto notifier = ToastNotificationManager::CreateToastNotifier(appId);
          if (!notificationsEnabled(notifier)) {
            return false;
          }
          auto image = notificationImage(message.icon, trayIcon);
          winrt::Windows::Data::Xml::Dom::XmlDocument document;
          document.LoadXml(toastXml(message, image.get()).toStdWString());
          ToastNotification notification(document);
          notification.Tag(QString::number(token, 16).toStdWString());
          notification.Group(QString::number(QCoreApplication::applicationPid(), 16).toStdWString());
          const std::weak_ptr<NotificationEvents> receiver = events;
          notification.Activated([receiver, token](const auto &, const auto &) {
            if (auto target = receiver.lock()) {
              emit target->finished(token, true);
            }
          });
          notification.Dismissed([receiver, token](const auto &, const ToastDismissedEventArgs &args) {
            // A timed-out banner can still be clicked in Notification Center.
            if (args.Reason() == ToastDismissalReason::UserCanceled) {
              if (auto target = receiver.lock()) {
                emit target->finished(token, false);
              }
            }
          });
          notification.Failed([receiver, token](const auto &, const auto &) {
            if (auto target = receiver.lock()) {
              emit target->failed(token);
            }
          });
          notifier.Show(notification);
          active.try_emplace(token, Toast {appId, notification, std::move(image)});
          return true;
        } catch (const winrt::hresult_error &error) {
          qWarning() << "Cannot send Windows toast" << error.code().value;
          return false;
        }
      }

#ifdef TRAY_ENABLE_TEST_HOOKS
      bool delivered(quint64 token) const override {
        const auto it = active.find(token);
        if (it == active.end()) {
          return false;
        }
        const auto &toast = it->second;
        try {
          // Show() can return successfully even when Windows rejects the toast later.
          for (const auto &item : ToastNotificationManager::History().GetHistory(toast.appId)) {
            if (item.Tag() == toast.notification.Tag() && item.Group() == toast.notification.Group()) {
              return true;
            }
          }
        } catch (const winrt::hresult_error &error) {
          qWarning() << "Cannot query Windows toast history" << error.code().value;
        }
        return false;
      }
#endif

      void close(quint64 token) override {
        auto entry = active.extract(token);
        if (entry.empty()) {
          return;
        }
        const auto &toast = entry.mapped();
        try {
          ToastNotificationManager::History().Remove(toast.notification.Tag(), toast.notification.Group(), toast.appId);
        } catch (const winrt::hresult_error &error) {
          qWarning() << "Cannot remove Windows toast" << error.code().value;
        }
      }

    private:
      std::map<quint64, Toast> active;
    };
  }  // namespace

  std::unique_ptr<NotificationBackend> createNotificationBackend() {
    return std::make_unique<WindowsNotifications>();
  }
}  // namespace tray_qt
