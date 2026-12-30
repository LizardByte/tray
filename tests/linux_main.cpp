/**
 * @file tests/linux_main.cpp
 * @brief Share the desktop platform and icon theme across the D-Bus and tray tests.
 */
#include "src/tray_qt.h"

#include <gtest/gtest.h>
#include <QApplication>

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  tray_qt::configure_platform();
  // Qt platform plugins can retain state beyond a single test fixture.
  QApplication app(argc, argv);
  return RUN_ALL_TESTS();
}
