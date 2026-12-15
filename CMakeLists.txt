cmake_minimum_required(VERSION 3.22...4.0)

project(SWProgrammer
    VERSION 0.1.0
    DESCRIPTION "Cross-platform firmware flashing utility built with Qt and QML"
    HOMEPAGE_URL "https://github.com/swprogrammer/swprogrammer"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(GNUInstallDirs)

option(SWP_BUILD_TESTS "Build the unit and integration test suite" ON)
option(SWP_ENABLE_SERIAL_PORT "Enable serial bootloader support when Qt SerialPort is available" ON)
option(SWP_ENABLE_TRANSLATIONS "Embed compiled translations when Qt LinguistTools is available" ON)

# Qt 6.8 LTS is the minimum supported release. Newer Qt versions (including
# Qt 6.12 for HarmonyOS NEXT and recent Android/iOS/Web toolchains) are
# supported. SerialPort and LinguistTools are optional so that builds work on
# platforms where those modules are not shipped.
find_package(Qt6 6.8 REQUIRED COMPONENTS
    Core
    Gui
    Qml
    Quick
    QuickControls2
    QuickLayouts
    QuickDialogs2
    QuickShapes
    Concurrent
)
find_package(Qt6 6.8 QUIET COMPONENTS SerialPort LinguistTools Test)

if(SWP_ENABLE_SERIAL_PORT AND NOT Qt6SerialPort_FOUND)
    message(STATUS "Qt SerialPort not found: serial bootloader transports disabled")
endif()
if(SWP_ENABLE_TRANSLATIONS AND NOT Qt6LinguistTools_FOUND)
    message(STATUS "Qt LinguistTools package not found: lrelease will be resolved from host tools/PATH")
endif()

qt_standard_project_setup(REQUIRES 6.8)

add_subdirectory(src)

if(SWP_BUILD_TESTS AND Qt6Test_FOUND)
    enable_testing()
    add_subdirectory(tests)
elseif(SWP_BUILD_TESTS)
    message(STATUS "Qt Test not found: tests disabled")
endif()

include(cmake/SWPInstall.cmake OPTIONAL)
include(CPack)
