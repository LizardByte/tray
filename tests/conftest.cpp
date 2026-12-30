// standard includes
#include <filesystem>
#include <mutex>

// lib includes
#define LIZARDBYTE_COMMON_TESTING_KEEP_GTEST_TEST
#define LIZARDBYTE_COMMON_TESTING_NO_GLOBAL_ALIASES
#include <lizardbyte/common/testing.h>

// test includes
#include "tests/screenshot_utils.h"

// Undefine the original TEST macro
#undef TEST  // NOSONAR(cpp:S959): Tray tests extend the shared fixture with screenshot support.

// Redefine TEST to use our BaseTest class, to automatically use our BaseTest fixture
#define TEST(test_case_name, test_name) \
  GTEST_TEST_(test_case_name, test_name, ::BaseTest, ::testing::internal::GetTypeId<::BaseTest>())

/**
 * @brief Base class for tests.
 *
 * This class provides a base test fixture for all tests and adds tray-specific helpers.
 */
class BaseTest: public ::lizardbyte::common::testing::BaseTest {
protected:
  BaseTest() = default;

  ~BaseTest() override = default;

  void SetUp() override {
    ::lizardbyte::common::testing::BaseTest::SetUp();

#ifdef TRAY_TEST_WORK_DIR
    // The macOS test executable lives inside a signed bundle.
    testBinaryDir_ = TRAY_TEST_WORK_DIR;
#else
    testBinaryDir_ = std::filesystem::path(getArgs().front()).parent_path();
    if (testBinaryDir_.empty() || testBinaryDir_ == ".") {
      testBinaryDir_ = std::filesystem::current_path();
    }
#endif

    initializeScreenshotsOnce();
  }

  bool ensureScreenshotReady() {
    if (screenshotsReady_) {
      return true;
    }
    if (std::string reason; !screenshot::is_available(&reason)) {
      screenshotUnavailableReason_ = reason;
      return false;
    }
    if (const auto root = screenshot::output_root(); root.empty()) {
      screenshotUnavailableReason_ = "Screenshot output directory not initialized";
      return false;
    }
    screenshotsReady_ = true;
    return true;
  }

  bool captureScreenshot(const std::string &name) const {
    if (!screenshotsReady_) {
      return false;
    }
    bool ok = screenshot::capture(name);
    if (!ok) {
      std::cout << "Failed to capture screenshot: " << name << std::endl;
    }
    return ok;
  }

  std::filesystem::path screenshotsRoot() const {
    return screenshot::output_root();
  }

  [[nodiscard]] const std::filesystem::path &testBinaryDir() const {
    return testBinaryDir_;
  }

  [[nodiscard]] const std::string &screenshotUnavailableReason() const {
    return screenshotUnavailableReason_;
  }

private:
  void initializeScreenshotsOnce() const {
    static std::once_flag screenshotInitFlag;
    std::call_once(screenshotInitFlag, [this]() {
      auto root = testBinaryDir_;
      if (!root.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(root / "screenshots", ec);
      }
      screenshot::initialize(root);
    });
  }

  std::filesystem::path testBinaryDir_;  // Directory for test fixtures and screenshots.
  bool screenshotsReady_ {false};
  std::string screenshotUnavailableReason_;
};

using LinuxTest = ::lizardbyte::common::testing::LinuxTest;
using MacOSTest = ::lizardbyte::common::testing::MacOSTest;
using WindowsTest = ::lizardbyte::common::testing::WindowsTest;
