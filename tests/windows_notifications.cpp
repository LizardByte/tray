/**
 * @file tests/windows_notifications.cpp
 * @brief Register an unpackaged Windows identity only for the native test process.
 */
#include <Windows.h>
// Windows shell and runtime
#include <filesystem>
#include <gtest/gtest.h>
#include <roapi.h>
#include <ShObjIdl.h>
#include <string>

namespace {
  /** @brief Provide a temporary AppUserModelID before Qt creates any windows. */
  class ToastEnvironment final: public ::testing::Environment {
  public:
    void SetUp() override {
      ASSERT_HRESULT_SUCCEEDED(RoInitialize(RO_INIT_SINGLETHREADED));
      initialized = true;
      const auto id = L"LizardByte.Tray.Tests." + std::to_wstring(GetCurrentProcessId());
      const auto path = L"Software\\Classes\\AppUserModelId\\" + id;
      DWORD disposition = 0;
      ASSERT_EQ(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_SET_VALUE, nullptr, &key, &disposition), ERROR_SUCCESS);
      ASSERT_EQ(disposition, REG_CREATED_NEW_KEY);
      registration = path;
      constexpr wchar_t name[] = L"Tray Tests";
      ASSERT_EQ(RegSetValueExW(key, L"DisplayName", 0, REG_SZ, reinterpret_cast<const BYTE *>(name), sizeof(name)), ERROR_SUCCESS);
      // WinRT uses the registered app icon in the header, separate from the toast artwork.
      const auto icon = std::filesystem::absolute(L"icon.png");
      ASSERT_TRUE(std::filesystem::is_regular_file(icon));
      const auto bytes = static_cast<DWORD>((icon.native().size() + 1) * sizeof(wchar_t));
      ASSERT_EQ(RegSetValueExW(key, L"IconUri", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE *>(icon.c_str()), bytes), ERROR_SUCCESS);
      ASSERT_HRESULT_SUCCEEDED(SetCurrentProcessExplicitAppUserModelID(id.c_str()));
    }

    void TearDown() override {
      if (key) {
        RegCloseKey(key);
      }
      if (!registration.empty()) {
        EXPECT_EQ(RegDeleteKeyW(HKEY_CURRENT_USER, registration.c_str()), ERROR_SUCCESS);
      }
      if (initialized) {
        RoUninitialize();
      }
    }

  private:
    bool initialized = false;
    HKEY key = nullptr;
    std::wstring registration;
  };

  const auto *const environment = ::testing::AddGlobalTestEnvironment(new ToastEnvironment);
}  // namespace
