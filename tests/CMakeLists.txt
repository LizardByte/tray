cmake_minimum_required(VERSION 3.13)
# https://github.com/google/oss-policies-info/blob/main/foundational-cxx-support-matrix.md#foundational-c-support

project(test_tray)

option(TRAY_TEST_NATIVE_NOTIFICATIONS "Require native desktop delivery and capture notification screenshots" OFF)

# Add GoogleTest directory to the project
set(GTEST_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third-party/lizardbyte-common/third-party/googletest")

# For Windows: prevent overriding parent compiler/linker runtime settings.
if(WIN32)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # cmake-lint: disable=C0103
endif()

set(INSTALL_GTEST OFF)
set(INSTALL_GMOCK OFF)
add_subdirectory("${GTEST_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/googletest")
include_directories("${GTEST_SOURCE_DIR}/googletest/include" "${GTEST_SOURCE_DIR}")

set(LIZARDBYTE_COMMON_BUILD_TEST_SUPPORT ON CACHE BOOL "Build lizardbyte-common GoogleTest support helpers" FORCE)
if(NOT TARGET lizardbyte::common)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../third-party/lizardbyte-common"
                     "${CMAKE_CURRENT_BINARY_DIR}/lizardbyte-common")
elseif(NOT TARGET lizardbyte::test_support)
    message(FATAL_ERROR "tray tests require lizardbyte::test_support")
endif()
# extra libraries for tests
if (APPLE)
    set(TEST_LIBS "-framework Cocoa")
elseif (WIN32)
    set(TEST_LIBS gdi32 gdiplus)
endif()

file(GLOB_RECURSE TEST_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/conftest.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/notification_utils.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/screenshot_utils.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/unit/test_*.cpp"
)

add_executable(${PROJECT_NAME}
        ${TEST_SOURCES}
)
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD 17)
target_include_directories(${PROJECT_NAME}
        PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(${PROJECT_NAME}
        Qt${TRAY_QT_VERSION}::Core
        Qt${TRAY_QT_VERSION}::Gui
        ${TEST_LIBS}
        tray::tray
        lizardbyte::test_support
        gtest
)
target_compile_definitions(${PROJECT_NAME} PRIVATE TRAY_ENABLE_TEST_HOOKS)
target_compile_definitions(${PROJECT_NAME} PUBLIC ${TEST_DEFINITIONS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(${PROJECT_NAME} PRIVATE linux_main.cpp)
    target_link_libraries(${PROJECT_NAME} Qt${TRAY_QT_VERSION}::Widgets)
    if(TARGET Qt${TRAY_QT_VERSION}::DBus)
        target_link_libraries(${PROJECT_NAME} Qt${TRAY_QT_VERSION}::DBus)
        target_compile_definitions(${PROJECT_NAME} PRIVATE TRAY_HAS_DBUS)
    endif()
else()
    target_link_libraries(${PROJECT_NAME} gtest_main)
endif()
if(TRAY_TEST_NATIVE_NOTIFICATIONS)
    target_compile_definitions(${PROJECT_NAME} PRIVATE TRAY_TEST_NATIVE_NOTIFICATIONS)
    if(WIN32 AND TRAY_HAS_WINRT)
        target_sources(${PROJECT_NAME} PRIVATE windows_notifications.cpp)
        target_link_libraries(${PROJECT_NAME} advapi32 shell32 runtimeobject)
    elseif(APPLE)
        set_target_properties(${PROJECT_NAME} PROPERTIES
                MACOSX_BUNDLE TRUE
                MACOSX_BUNDLE_GUI_IDENTIFIER dev.lizardbyte.tray.tests
                MACOSX_BUNDLE_BUNDLE_NAME "Tray Tests")
        target_sources(${PROJECT_NAME} PRIVATE macos_notifications.mm)
        set_source_files_properties(macos_notifications.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(${PROJECT_NAME}
                "-framework CoreGraphics"
                "-framework CoreServices"
                "-framework UserNotifications")
    elseif(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET Qt${TRAY_QT_VERSION}::DBus))
        message(FATAL_ERROR "Native notification tests require a platform backend (Qt DBus or C++/WinRT)")
    endif()
endif()
target_link_options(${PROJECT_NAME} PRIVATE)

if(APPLE AND TRAY_TEST_NATIVE_NOTIFICATIONS)
    # Keep the fixtures and generated screenshots beside the signed app.
    target_compile_definitions(${PROJECT_NAME} PRIVATE TRAY_TEST_WORK_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    foreach(icon_file IN LISTS TRAY_ICON_FILES)
        configure_file("${icon_file}" "${CMAKE_CURRENT_BINARY_DIR}" COPYONLY)
    endforeach()
else()
    tray_copy_default_icons(${PROJECT_NAME})
endif()

add_test(NAME ${PROJECT_NAME} COMMAND ${PROJECT_NAME})
