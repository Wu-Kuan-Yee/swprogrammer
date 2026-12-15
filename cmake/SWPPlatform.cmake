# SPDX-License-Identifier: MIT
#
# SWPPlatform.cmake - platform packaging hooks for SWProgrammer.
#
# Included by src/CMakeLists.txt after the `swprogrammer` target (and its QML
# module/resources) has been created, and before qt_finalize_executable().
# Everything here therefore lands before Qt's per-platform target finalizers
# read properties such as QT_ANDROID_*, QT_HARMONYOS_*, MACOSX_BUNDLE_* or the
# WebAssembly options.
#
# Design rules:
#   * Every platform branch is guarded; an ordinary desktop configure must not
#     change behaviour or fail because a platform asset is missing.
#   * Prefer documented Qt 6.8+/6.12 target properties over editing Qt's
#     generated projects or copying template files.
#   * No host paths are hard-coded; files are resolved from PROJECT_SOURCE_DIR
#     or the current binary directory.
#   * The platform toolchains (Android SD knob, HarmonyOS SDK, Emscripten) are
#     located by Qt's own toolchain files. Only SWP_*-prefixed cache variables
#     influence packaging here.
#
# Values may be overridden from the command line, for example:
#   -DSWP_APP_ID=io.example.swprogrammer
#   -DSWP_APP_NAME=SWProgrammer
#   -DSWP_ANDROID_MIN_SDK_VERSION=28
#   -DSWP_MACOS_DEPLOYMENT_TARGET=14.4

if(NOT TARGET swprogrammer)
    message(FATAL_ERROR
        "cmake/SWPPlatform.cmake must be included after the swprogrammer target has been "
        "created (see src/CMakeLists.txt).")
endif()

# ---------------------------------------------------------------------------
# Shared application metadata
# ---------------------------------------------------------------------------
set(SWP_APP_ID "io.swprogrammer.app" CACHE STRING
    "Application identifier (Android package, Apple bundle ID, HarmonyOS bundle name)")
set(SWP_APP_NAME "SWProgrammer" CACHE STRING "User-visible application name")
set(SWP_APP_VENDOR "SWProgrammer contributors" CACHE STRING "Vendor/publisher displayed by package metadata")
set(SWP_APP_DESCRIPTION "Firmware flashing utility for microcontrollers and bootloaders"
    CACHE STRING "Short application description used in package metadata")
set(SWP_APP_COPYRIGHT "Copyright (c) 2026 SWProgrammer contributors"
    CACHE STRING "Copyright notice embedded in platform package metadata")

set(SWP_PACKAGING_DIR "${PROJECT_SOURCE_DIR}/packaging")
set(SWP_ICON_DIR "${PROJECT_SOURCE_DIR}/resources/icons")

# Numeric version derived from the project version (e.g. 0.1.0 -> 100). Used as
# the default Android versionCode and HarmonyOS versionCode.
set(_swp_version_major "${PROJECT_VERSION_MAJOR}")
set(_swp_version_minor "${PROJECT_VERSION_MINOR}")
set(_swp_version_patch "${PROJECT_VERSION_PATCH}")
if(_swp_version_minor STREQUAL "")
    set(_swp_version_minor 0)
endif()
if(_swp_version_patch STREQUAL "")
    set(_swp_version_patch 0)
endif()
math(EXPR SWP_NUMERIC_VERSION
    "${_swp_version_major} * 10000 + ${_swp_version_minor} * 100 + ${_swp_version_patch}")

set(_swp_qt_version "${Qt6Core_VERSION}")
if(NOT _swp_qt_version)
    set(_swp_qt_version "${Qt6_VERSION}")
endif()

message(STATUS "SWProgrammer packaging: id=${SWP_APP_ID} version=${PROJECT_VERSION} "
               "(Qt ${_swp_qt_version}, platform=${CMAKE_SYSTEM_NAME})")

# ---------------------------------------------------------------------------
# Android
# ---------------------------------------------------------------------------
if(ANDROID)
    # Qt 6.12 and current AGP take the package name from QT_ANDROID_PACKAGE_NAME;
    # the manifest overlay keeps Qt's placeholder package attribute so that
    # androiddeployqt rewrites it to the same value.
    set(SWP_ANDROID_MIN_SDK_VERSION "" CACHE STRING
        "Android minSdkVersion (empty: Qt default, currently API 28)")
    set(SWP_ANDROID_TARGET_SDK_VERSION "" CACHE STRING
        "Android targetSdkVersion (empty: Qt default for this Qt release)")
    set(SWP_ANDROID_COMPILE_SDK_VERSION "" CACHE STRING
        "Android compileSdkVersion (empty: newest platform installed in the Android SDK)")
    set(SWP_ANDROID_VERSION_CODE "${SWP_NUMERIC_VERSION}" CACHE STRING
        "Android versionCode (integer)")
    set(SWP_ANDROID_ABIS "" CACHE STRING
        "Optional semicolon-separated Android ABIs for this target; empty uses the Qt kit's ABI")
    set(SWP_ANDROID_PACKAGE_SOURCE_DIR "${SWP_PACKAGING_DIR}/android" CACHE PATH
        "Android package source overlay (AndroidManifest.xml and res/)")

    set_target_properties(swprogrammer PROPERTIES
        QT_ANDROID_PACKAGE_NAME "${SWP_APP_ID}"
        QT_ANDROID_APP_NAME "${SWP_APP_NAME}"
        QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE "${SWP_ANDROID_VERSION_CODE}"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${SWP_ANDROID_PACKAGE_SOURCE_DIR}"
    )

    if(SWP_ANDROID_MIN_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_ANDROID_MIN_SDK_VERSION "${SWP_ANDROID_MIN_SDK_VERSION}")
    endif()
    if(SWP_ANDROID_TARGET_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_ANDROID_TARGET_SDK_VERSION "${SWP_ANDROID_TARGET_SDK_VERSION}")
    endif()
    if(SWP_ANDROID_COMPILE_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_ANDROID_COMPILE_SDK_VERSION "${SWP_ANDROID_COMPILE_SDK_VERSION}")
    endif()
    if(SWP_ANDROID_ABIS)
        # The target property overrides the Qt-kit ABI for this executable; see
        # https://doc.qt.io/qt-6/cmake-target-property-qt-android-abis.html
        set_target_properties(swprogrammer PROPERTIES
            QT_ANDROID_ABIS "${SWP_ANDROID_ABIS}")
    endif()

    if(NOT EXISTS "${SWP_ANDROID_PACKAGE_SOURCE_DIR}/AndroidManifest.xml")
        message(WARNING
            "Android package source directory '${SWP_ANDROID_PACKAGE_SOURCE_DIR}' has no "
            "AndroidManifest.xml; Qt's default manifest will be used.")
    endif()
    message(STATUS "SWProgrammer Android packaging: package=${SWP_APP_ID}, "
                   "manifest overlay=${SWP_ANDROID_PACKAGE_SOURCE_DIR}")

# ---------------------------------------------------------------------------
# HarmonyOS NEXT (Qt 6.12 technology preview)
# ---------------------------------------------------------------------------
elseif(OHOS)
    # Qt 6.12 expects the built-in HarmonyOS project template (installed with
    # Qt) and customises it from these target properties. A custom package
    # source directory, if supplied, must be a complete copy of that template:
    # harmonydeployqt replaces the template rather than overlaying it.
    set(SWP_HARMONYOS_TARGET_ARCHS "" CACHE STRING
        "HarmonyOS target ABI(s), e.g. arm64-v8a (device) or x86_64 (emulator); empty uses the Qt toolchain's OHOS_ARCH")
    set(SWP_HARMONYOS_VERSION_CODE "${SWP_NUMERIC_VERSION}" CACHE STRING
        "HarmonyOS app versionCode (integer)")
    set(SWP_HARMONYOS_ABILITY_ORIENTATION "auto_rotation" CACHE STRING
        "HarmonyOS ability orientation (unspecified, auto_rotation, portrait, landscape, ...)")
    set(SWP_HARMONYOS_MODULE_DEVICE_TYPES "phone;tablet;2in1" CACHE STRING
        "HarmonyOS device types written to module.json5")
    set(SWP_HARMONYOS_APP_ICON "${SWP_ICON_DIR}/harmony/icon.png" CACHE PATH
        "HarmonyOS application icon (PNG; copied into the HAP resources by harmonydeployqt)")
    set(SWP_HARMONYOS_PACKAGE_SOURCE_DIR "" CACHE PATH
        "Optional complete HarmonyOS package template; empty uses Qt's installed template")
    set(SWP_HARMONYOS_COMPATIBLE_SDK_VERSION "" CACHE STRING
        "HarmonyOS compatibleSdkVersion, e.g. 6.1.0(23); empty keeps Qt's template default")
    set(SWP_HARMONYOS_TARGET_SDK_VERSION "" CACHE STRING
        "HarmonyOS targetSdkVersion; empty keeps Qt's template default")
    set(SWP_HARMONYOS_COMPILE_SDK_VERSION "" CACHE STRING
        "HarmonyOS compileSdkVersion; empty keeps Qt's template default")

    set_target_properties(swprogrammer PROPERTIES
        QT_HARMONYOS_APP_NAME "${SWP_APP_NAME}"
        QT_HARMONYOS_APP_BUNDLE_NAME "${SWP_APP_ID}"
        QT_HARMONYOS_APP_LABEL "${SWP_APP_NAME}"
        QT_HARMONYOS_APP_VENDOR "${SWP_APP_VENDOR}"
        QT_HARMONYOS_APP_VERSION_NAME "${PROJECT_VERSION}"
        QT_HARMONYOS_APP_VERSION_CODE "${SWP_HARMONYOS_VERSION_CODE}"
        QT_HARMONYOS_MODULE_DESCRIPTION "${SWP_APP_DESCRIPTION}"
        QT_HARMONYOS_MODULE_DEVICE_TYPES "${SWP_HARMONYOS_MODULE_DEVICE_TYPES}"
        QT_HARMONYOS_ABILITY_ORIENTATION "${SWP_HARMONYOS_ABILITY_ORIENTATION}"
    )

    if(SWP_HARMONYOS_TARGET_ARCHS)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_TARGET_ARCHS "${SWP_HARMONYOS_TARGET_ARCHS}")
    elseif(OHOS_ARCH)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_TARGET_ARCHS "${OHOS_ARCH}")
    endif()

    if(EXISTS "${SWP_HARMONYOS_APP_ICON}")
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_APP_ICON "${SWP_HARMONYOS_APP_ICON}")
    else()
        message(WARNING
            "HarmonyOS icon '${SWP_HARMONYOS_APP_ICON}' not found; the HAP keeps Qt's "
            "default template icon.")
    endif()

    if(SWP_HARMONYOS_PACKAGE_SOURCE_DIR)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_PACKAGE_SOURCE_DIR "${SWP_HARMONYOS_PACKAGE_SOURCE_DIR}")
    endif()
    if(SWP_HARMONYOS_COMPATIBLE_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_COMPATIBLE_SDK_VERSION "${SWP_HARMONYOS_COMPATIBLE_SDK_VERSION}")
    endif()
    if(SWP_HARMONYOS_TARGET_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_TARGET_SDK_VERSION "${SWP_HARMONYOS_TARGET_SDK_VERSION}")
    endif()
    if(SWP_HARMONYOS_COMPILE_SDK_VERSION)
        set_target_properties(swprogrammer PROPERTIES
            QT_HARMONYOS_COMPILE_SDK_VERSION "${SWP_HARMONYOS_COMPILE_SDK_VERSION}")
    endif()

    message(STATUS "SWProgrammer HarmonyOS packaging: bundle=${SWP_APP_ID}, "
                   "target arch=${SWP_HARMONYOS_TARGET_ARCHS} ('' = OHOS_ARCH), "
                   "HAP target=swprogrammer_make_hap")

    # Signing uses QT_HARMONYOS_SIGNING_* environment variables consumed by
    # harmonydeployqt at build time; never embed credentials in CMake files.
    # The HAP output path and signing workflow are documented in
    # packaging/harmony/README.md and docs/packaging.md.

# ---------------------------------------------------------------------------
# iOS / iPadOS
# ---------------------------------------------------------------------------
elseif(IOS)
    set(SWP_IOS_DEVICE_FAMILY "1,2" CACHE STRING
        "iOS TARGETED_DEVICE_FAMILY: 1=iPhone, 2=iPad, 1,2=universal")
    set(SWP_IOS_ASSETS_DIR "${SWP_PACKAGING_DIR}/ios/Assets.xcassets" CACHE PATH
        "Asset catalog containing AppIcon.appiconset")
    set(SWP_IOS_APP_ICON_NAME "AppIcon" CACHE STRING
        "Asset catalog app icon set name")

    # The deployment target deliberately follows Qt's toolchain default unless
    # the user sets CMAKE_OSX_DEPLOYMENT_TARGET (Qt 6.8 defaults to iOS 16,
    # Qt 6.12 to iOS 18). See docs/platform-support.md.
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        message(STATUS
            "SWProgrammer: retaining Qt's default iOS deployment target "
            "(set CMAKE_OSX_DEPLOYMENT_TARGET to raise it)")
    endif()

    set_target_properties(swprogrammer PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "${SWP_APP_NAME}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${SWP_APP_ID}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "${SWP_APP_COPYRIGHT}"
        MACOSX_BUNDLE_INFO_PLIST "${SWP_PACKAGING_DIR}/ios/Info.plist"
        QT_IOS_LAUNCH_SCREEN "${SWP_PACKAGING_DIR}/ios/LaunchScreen.storyboard"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${SWP_IOS_DEVICE_FAMILY}"
    )

    # Asset catalogs are compiled by Xcode's actool. Qt's documentation adds
    # the .xcassets directory as a target source with a Resources package
    # location and selects the icon set through ASSETCATALOG_COMPILER_APPICON_NAME.
    if(EXISTS "${SWP_IOS_ASSETS_DIR}")
        target_sources(swprogrammer PRIVATE "${SWP_IOS_ASSETS_DIR}")
        set_source_files_properties("${SWP_IOS_ASSETS_DIR}"
            TARGET_DIRECTORY swprogrammer
            PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(swprogrammer PROPERTIES
            XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "${SWP_IOS_APP_ICON_NAME}")
    else()
        message(WARNING
            "iOS asset catalog '${SWP_IOS_ASSETS_DIR}' not found; the bundle will have no "
            "AppIcon and Xcode may warn during archive.")
    endif()

    if(NOT EXISTS "${SWP_PACKAGING_DIR}/ios/LaunchScreen.storyboard")
        message(WARNING
            "iOS launch screen '${SWP_PACKAGING_DIR}/ios/LaunchScreen.storyboard' not found; "
            "Qt requires QT_IOS_LAUNCH_SCREEN to point to an existing storyboard.")
    endif()

    message(STATUS "SWProgrammer iOS packaging: bundle=${SWP_APP_ID}, "
                   "device family=${SWP_IOS_DEVICE_FAMILY}, export via scripts/build-ios.sh")

# ---------------------------------------------------------------------------
# macOS
# ---------------------------------------------------------------------------
elseif(APPLE)
    set(SWP_MACOS_DEPLOYMENT_TARGET "" CACHE STRING
        "Minimum macOS version; empty auto-detects (Qt minimum, raised to the minimum of linked Qt binaries)")
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        if(SWP_MACOS_DEPLOYMENT_TARGET)
            set(_swp_macos_min "${SWP_MACOS_DEPLOYMENT_TARGET}")
        elseif(_swp_qt_version VERSION_GREATER_EQUAL "6.12")
            set(_swp_macos_min "14.4")
        else()
            set(_swp_macos_min "12.0")
        endif()
        # Qt's documented minimum is the floor. Some Qt binary distributions
        # (notably package-manager builds) compile individual modules for a
        # newer deployment target than the Qt minimum; linking against those
        # with a lower target yields linker warnings and an app that cannot
        # actually run on the claimed minimum. Raise the default to the highest
        # minimum recorded in the linked Qt binaries so the bundle metadata is
        # truthful and the build stays warning-free. Official Qt builds all
        # report the documented minimum, so they keep the floor value.
        if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND EXISTS "/usr/bin/otool")
            set(_swp_qt_targets
                Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2
                Qt6::QuickLayouts Qt6::QuickDialogs2 Qt6::QuickShapes)
            if(TARGET Qt6::SerialPort)
                list(APPEND _swp_qt_targets Qt6::SerialPort)
            endif()
            foreach(_swp_qt_target IN LISTS _swp_qt_targets)
                if(NOT TARGET ${_swp_qt_target})
                    continue()
                endif()
                get_target_property(_swp_loc ${_swp_qt_target} IMPORTED_LOCATION)
                if(NOT _swp_loc)
                    get_target_property(_swp_loc ${_swp_qt_target} IMPORTED_LOCATION_RELEASE)
                endif()
                if(NOT _swp_loc OR NOT EXISTS "${_swp_loc}")
                    continue()
                endif()
                execute_process(
                    COMMAND /usr/bin/otool -l "${_swp_loc}"
                    OUTPUT_VARIABLE _swp_otool_out
                    ERROR_QUIET
                    RESULT_VARIABLE _swp_otool_rc)
                if(_swp_otool_rc EQUAL 0
                        AND _swp_otool_out MATCHES "minos[ \t]+([0-9]+(\\.[0-9]+)*)")
                    if(CMAKE_MATCH_1 VERSION_GREATER _swp_macos_min)
                        set(_swp_macos_min "${CMAKE_MATCH_1}")
                    endif()
                endif()
            endforeach()
            unset(_swp_loc)
            unset(_swp_otool_out)
            unset(_swp_otool_rc)
        endif()
        set(CMAKE_OSX_DEPLOYMENT_TARGET "${_swp_macos_min}" CACHE STRING
            "Minimum macOS version" FORCE)
        message(STATUS
            "SWProgrammer: defaulting CMAKE_OSX_DEPLOYMENT_TARGET to ${_swp_macos_min} "
            "(Qt ${_swp_qt_version}); override with -DCMAKE_OSX_DEPLOYMENT_TARGET=<version>")
    endif()

    # Qt's macOS finalizer reads MACOSX_BUNDLE_* after this file is included.
    # The bundle identifier, name, version and copyright are already set in
    # src/CMakeLists.txt; they are repeated here so a standalone include of
    # this file (or a future refactor of src/CMakeLists.txt) keeps them.
    set_target_properties(swprogrammer PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "${SWP_APP_NAME}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${SWP_APP_ID}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "${SWP_APP_COPYRIGHT}"
        MACOSX_BUNDLE_INFO_PLIST "${SWP_PACKAGING_DIR}/macos/Info.plist"
    )

    if(EXISTS "${SWP_ICON_DIR}/appicon.icns")
        set_target_properties(swprogrammer PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "appicon.icns")
        target_sources(swprogrammer PRIVATE "${SWP_ICON_DIR}/appicon.icns")
        set_source_files_properties("${SWP_ICON_DIR}/appicon.icns"
            TARGET_DIRECTORY swprogrammer
            PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    else()
        message(WARNING
            "macOS icon '${SWP_ICON_DIR}/appicon.icns' not found; the application bundle "
            "will use the generic system icon.")
    endif()

    # App Sandbox is intentionally not enabled by default: sandboxing would
    # require serial-device and user-selected-file entitlements. Teams that
    # ship through the Mac App Store can opt in to a signing entitlement file
    # and use it from scripts/package-macos.sh (SWP_MACOS_ENTITLEMENTS).
    set(SWP_MACOS_ENTITLEMENTS "" CACHE FILEPATH
        "Optional macOS entitlements plist for codesign (empty: unsigned/ad-hoc, no sandbox)")
    if(SWP_MACOS_ENTITLEMENTS)
        if(EXISTS "${SWP_MACOS_ENTITLEMENTS}")
            set_target_properties(swprogrammer PROPERTIES
                XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${SWP_MACOS_ENTITLEMENTS}")
        else()
            message(WARNING
                "SWP_MACOS_ENTITLEMENTS='${SWP_MACOS_ENTITLEMENTS}' does not exist; ignoring.")
        endif()
    endif()

    message(STATUS "SWProgrammer macOS packaging: bundle=${SWP_APP_ID}, "
                   "deployment target=${CMAKE_OSX_DEPLOYMENT_TARGET}, "
                   "icon=${SWP_ICON_DIR}/appicon.icns")

# ---------------------------------------------------------------------------
# WebAssembly
# ---------------------------------------------------------------------------
elseif(EMSCRIPTEN)
    # Qt's wasm finalizer (called by qt_finalize_executable) generates
    # swprogrammer.js, swprogrammer.wasm, swprogrammer.html, qtloader.js and
    # qtlogo.svg. The default exported entry function is swprogrammer_entry;
    # packaging/web/index.html relies on that name. Keep memory settings at
    # Qt's defaults unless explicitly overridden by the caller.
    set(SWP_WASM_MULTITHREADED FALSE CACHE BOOL
        "Hint: Qt wasm kit is the multi-threaded build (requires COOP/COEP headers)")
    set(SWP_WASM_INITIAL_MEMORY "" CACHE STRING
        "Override QT_WASM_INITIAL_MEMORY (e.g. 64MB); empty uses Qt's default")
    set(SWP_WASM_MAXIMUM_MEMORY "" CACHE STRING
        "Override QT_WASM_MAXIMUM_MEMORY (e.g. 2GB); empty uses Qt's default")

    if(SWP_WASM_INITIAL_MEMORY)
        set_target_properties(swprogrammer PROPERTIES
            QT_WASM_INITIAL_MEMORY "${SWP_WASM_INITIAL_MEMORY}")
    endif()
    if(SWP_WASM_MAXIMUM_MEMORY)
        set_target_properties(swprogrammer PROPERTIES
            QT_WASM_MAXIMUM_MEMORY "${SWP_WASM_MAXIMUM_MEMORY}")
    endif()

    if(SWP_WASM_MULTITHREADED)
        message(STATUS
            "SWProgrammer WebAssembly: multi-threaded build hint set; serve with "
            "COOP/COEP headers (packaging/web/serve.py --threads or equivalent).")
    endif()
    message(STATUS "SWProgrammer WebAssembly packaging: output prefix swprogrammer.*, "
                   "entry=swprogrammer_entry; package with scripts/build-web.sh")

# ---------------------------------------------------------------------------
# Windows
# ---------------------------------------------------------------------------
elseif(WIN32)
    set_target_properties(swprogrammer PROPERTIES WIN32_EXECUTABLE TRUE)

    # A small generated header keeps the Windows version resource in sync with
    # the project version without duplicating it in the .rc file.
    set(_swp_version_header "${CMAKE_CURRENT_BINARY_DIR}/swp_version.h")
    file(WRITE "${_swp_version_header}"
        "/* Generated by cmake/SWPPlatform.cmake from PROJECT_VERSION. Do not edit. */\n"
        "#ifndef SWP_GENERATED_VERSION_H\n"
        "#define SWP_GENERATED_VERSION_H\n"
        "#define SWP_VERSION_MAJOR ${_swp_version_major}\n"
        "#define SWP_VERSION_MINOR ${_swp_version_minor}\n"
        "#define SWP_VERSION_PATCH ${_swp_version_patch}\n"
        "#define SWP_VERSION_STRING \"${PROJECT_VERSION}\"\n"
        "#endif\n")

    if(EXISTS "${SWP_ICON_DIR}/appicon.ico")
        target_sources(swprogrammer PRIVATE
            "${SWP_PACKAGING_DIR}/windows/swprogrammer.rc")
        target_include_directories(swprogrammer PRIVATE
            "${PROJECT_SOURCE_DIR}"
            "${SWP_PACKAGING_DIR}/windows"
            "${CMAKE_CURRENT_BINARY_DIR}")
    else()
        message(WARNING
            "Windows icon '${SWP_ICON_DIR}/appicon.ico' not found; skipping the icon, "
            "version and manifest resource (packaging/windows/swprogrammer.rc).")
    endif()

    message(STATUS "SWProgrammer Windows packaging: GUI subsystem executable, "
                   "icon/version resource=packaging/windows/swprogrammer.rc, "
                   "manifest=packaging/windows/swprogrammer.exe.manifest")

# ---------------------------------------------------------------------------
# Linux, BSD, Solaris/illumos (desktop Unix)
# ---------------------------------------------------------------------------
elseif(UNIX)
    # Desktop integration and CPack rules live in cmake/SWPInstall.cmake. No
    # target properties are needed here; the default UNIX rpath/Qt plugin
    # discovery works for locally installed Qt builds.
    message(STATUS
        "SWProgrammer desktop packaging: install rules and CPack configuration "
        "are defined in cmake/SWPInstall.cmake")
else()
    message(STATUS "SWProgrammer packaging: no platform-specific hooks for ${CMAKE_SYSTEM_NAME}")
endif()
