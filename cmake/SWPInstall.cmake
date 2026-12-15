# SPDX-License-Identifier: MIT
#
# SWPInstall.cmake - install rules and CPack configuration for SWProgrammer.
#
# Included from the top-level CMakeLists.txt after add_subdirectory(src) and
# before include(CPack). The swprogrammer executable/bundle itself is installed
# by src/CMakeLists.txt; this file adds the desktop integration files,
# documentation and license, and configures CPack.
#
# Conventions:
#   * Every destination is relative, so `cmake --install --prefix <dir>` works
#     and no build-host path is baked into installed files or packages.
#   * Install rules for desktop integration only apply to desktop Unix builds;
#     Android, iOS, HarmonyOS and WebAssembly are packaged by their platform
#     tools (scripts/build-*.sh).
#   * CPack generators are only enabled when the required host tools exist, so
#     a configure on a minimal machine never produces a broken package target.
#     Override with -DSWP_CPACK_GENERATORS="TGZ;DEB" (semicolon-separated).

# ---------------------------------------------------------------------------
# Shared metadata (SWPPlatform.cmake sets these as cache variables when it is
# included; fall back to defaults so this file also works standalone).
# ---------------------------------------------------------------------------
set(_swp_app_name "${SWP_APP_NAME}")
if(NOT _swp_app_name)
    set(_swp_app_name "SWProgrammer")
endif()
set(_swp_app_id "${SWP_APP_ID}")
if(NOT _swp_app_id)
    set(_swp_app_id "io.swprogrammer.app")
endif()
set(_swp_vendor "${SWP_APP_VENDOR}")
if(NOT _swp_vendor)
    set(_swp_vendor "SWProgrammer contributors")
endif()
set(_swp_description "${SWP_APP_DESCRIPTION}")
if(NOT _swp_description)
    set(_swp_description "Firmware flashing utility for microcontrollers and bootloaders")
endif()
set(_swp_homepage "${PROJECT_HOMEPAGE_URL}")
if(NOT _swp_homepage)
    set(_swp_homepage "https://github.com/swprogrammer/swprogrammer")
endif()
set(_swp_contact "${SWP_PACKAGE_CONTACT}")
if(NOT _swp_contact)
    set(_swp_contact "SWProgrammer contributors <noreply@swprogrammer.invalid>")
endif()

# The Linux desktop integration below uses the reverse-DNS application ID as
# the desktop file, AppStream component and icon name. Keep the desktop-file
# name in sync with QGuiApplication::setDesktopFileName() in src/main.cpp.
set(SWP_LINUX_DESKTOP_ID "io.swprogrammer.SWProgrammer")

set(_swp_is_desktop FALSE)
if(NOT ANDROID AND NOT IOS AND NOT OHOS AND NOT EMSCRIPTEN)
    set(_swp_is_desktop TRUE)
endif()

# ---------------------------------------------------------------------------
# Desktop install rules
# ---------------------------------------------------------------------------
if(_swp_is_desktop)
    if(APPLE)
        # Files live inside the application bundle rather than beside it, so a
        # DragNDrop DMG contains only SWProgrammer.app.
        set(_swp_docdir "swprogrammer.app/Contents/Resources/doc")
    else()
        set(_swp_docdir "${CMAKE_INSTALL_DOCDIR}")
    endif()

    # Documentation, license and README are installed on every desktop target.
    install(FILES
        "${PROJECT_SOURCE_DIR}/README.md"
        "${PROJECT_SOURCE_DIR}/LICENSE"
        DESTINATION "${_swp_docdir}")
    file(GLOB _swp_doc_files "${PROJECT_SOURCE_DIR}/docs/*.md")
    if(_swp_doc_files)
        install(FILES ${_swp_doc_files} DESTINATION "${_swp_docdir}")
    endif()
    if(EXISTS "${PROJECT_SOURCE_DIR}/examples/firmware")
        install(DIRECTORY "${PROJECT_SOURCE_DIR}/examples/firmware/"
            DESTINATION "${_swp_docdir}/examples/firmware")
    endif()

    # Freedesktop desktop entry, AppStream metainfo and hicolor icons apply to
    # Linux, the BSDs and Solaris/illumos; macOS uses its bundle and Windows the
    # executable resources + Start Menu shortcut.
    if(UNIX AND NOT APPLE)
        set(_swp_desktop_file
            "${PROJECT_SOURCE_DIR}/packaging/linux/${SWP_LINUX_DESKTOP_ID}.desktop")
        set(_swp_metainfo_file
            "${PROJECT_SOURCE_DIR}/packaging/linux/${SWP_LINUX_DESKTOP_ID}.metainfo.xml")

        if(EXISTS "${_swp_desktop_file}")
            install(FILES "${_swp_desktop_file}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
        else()
            message(WARNING "Desktop entry '${_swp_desktop_file}' not found")
        endif()

        if(EXISTS "${_swp_metainfo_file}")
            install(FILES "${_swp_metainfo_file}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
        else()
            message(WARNING "AppStream metainfo '${_swp_metainfo_file}' not found")
        endif()

        # hicolor icons. Branding generates PNGs for the common sizes and a
        # scalable SVG master; the installed icon name matches the desktop ID so
        # launchers and software centres resolve it without a theme lookup hint.
        set(_swp_icon_sizes 16 24 32 48 64 128 256 512)
        foreach(_size IN LISTS _swp_icon_sizes)
            set(_icon "${PROJECT_SOURCE_DIR}/resources/icons/linux/swprogrammer-${_size}.png")
            if(EXISTS "${_icon}")
                install(FILES "${_icon}"
                    DESTINATION
                        "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}x${_size}/apps"
                    RENAME "${SWP_LINUX_DESKTOP_ID}.png")
            endif()
        endforeach()
        set(_swp_scalable_icon "${PROJECT_SOURCE_DIR}/resources/icons/appicon.svg")
        if(EXISTS "${_swp_scalable_icon}")
            install(FILES "${_swp_scalable_icon}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
                RENAME "${SWP_LINUX_DESKTOP_ID}.svg")
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# CPack configuration
# ---------------------------------------------------------------------------
# CPack reads these variables from the CPackConfig.cmake generated by the
# include(CPack) call in the top-level CMakeLists.txt.

set(CPACK_PACKAGE_NAME "SWProgrammer")
set(CPACK_PACKAGE_VENDOR "${_swp_vendor}")
set(CPACK_PACKAGE_CONTACT "${_swp_contact}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${_swp_description}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(CPACK_PACKAGE_HOMEPAGE_URL "${_swp_homepage}")
set(CPACK_PACKAGE_DESCRIPTION_FILE "${PROJECT_SOURCE_DIR}/README.md")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${PROJECT_SOURCE_DIR}/README.md")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "SWProgrammer")
set(CPACK_PACKAGE_EXECUTABLES "swprogrammer" "SWProgrammer")
set(CPACK_VERBATIM_VARIABLES YES)

# Platform-qualified archive/DMG names, e.g. SWProgrammer-0.1.0-Linux-x86_64.
string(TOLOWER "${CMAKE_SYSTEM_NAME}" _swp_sys_lower)
if(_swp_sys_lower STREQUAL "darwin")
    set(_swp_platform_name "macOS")
elseif(_swp_sys_lower STREQUAL "windows")
    set(_swp_platform_name "Windows")
elseif(_swp_sys_lower STREQUAL "linux")
    set(_swp_platform_name "Linux")
else()
    set(_swp_platform_name "${CMAKE_SYSTEM_NAME}")
endif()
set(_swp_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(NOT _swp_arch)
    set(_swp_arch "unknown")
endif()
set(CPACK_PACKAGE_FILE_NAME
    "SWProgrammer-${PROJECT_VERSION}-${_swp_platform_name}-${_swp_arch}")

# Generator selection. DEB/RPM are only added when the packaging tools are
# present, and NSIS only when makensis is available; TGZ/ZIP/DragNDrop cover
# the rest. Note that on Windows the Qt runtime is deployed by windeployqt in
# scripts/package-windows.ps1, so the CPack ZIP is a convenience archive of the
# install tree and the script-produced ZIP/NSIS installer is the supported
# release artifact.
set(SWP_CPACK_GENERATORS "" CACHE STRING
    "Optional semicolon-separated CPack generator list overriding auto-detection")

if(SWP_CPACK_GENERATORS)
    set(CPACK_GENERATOR "${SWP_CPACK_GENERATORS}")
    message(STATUS "SWProgrammer CPack generators (override): ${CPACK_GENERATOR}")
elseif(APPLE AND NOT IOS)
    find_program(_swp_hdiutil hdiutil)
    if(_swp_hdiutil)
        set(CPACK_GENERATOR "DragNDrop;TGZ;ZIP")
        set(CPACK_DMG_VOLUME_NAME "SWProgrammer ${PROJECT_VERSION}")
        set(CPACK_DMG_FORMAT "UDZO")
    else()
        set(CPACK_GENERATOR "TGZ;ZIP")
    endif()
elseif(WIN32)
    set(CPACK_GENERATOR "ZIP")
elseif(UNIX)
    set(_swp_generators "TGZ")
    find_program(_swp_dpkg_deb dpkg-deb)
    find_program(_swp_rpmbuild rpmbuild)
    if(_swp_dpkg_deb)
        list(APPEND _swp_generators "DEB")
    endif()
    if(_swp_rpmbuild)
        list(APPEND _swp_generators "RPM")
    endif()
    set(CPACK_GENERATOR "${_swp_generators}")
else()
    set(CPACK_GENERATOR "TGZ")
endif()
message(STATUS "SWProgrammer CPack generators: ${CPACK_GENERATOR}")

# --- Debian ---------------------------------------------------------------
# Package names are lowercase by Debian convention. Dependencies on Qt shared
# libraries are computed by dpkg-shlibdeps (CPACK_DEBIAN_PACKAGE_SHLIBDEPS);
# QML runtime modules cannot be discovered that way, so distro-specific QML
# package names can be added with -DSWP_DEB_DEPENDS="qml6-module-qtquick, ...".
# See packaging/linux/README.md for the recommended list on Debian/Ubuntu.
set(SWP_DEB_DEPENDS "" CACHE STRING
    "Extra Debian 'Depends' entries (comma or semicolon separated), e.g. qml6-module-qtquick")
set(SWP_DEB_RECOMMENDS "" CACHE STRING
    "Optional Debian 'Recommends' entries")
set(SWP_RPM_REQUIRES "" CACHE STRING
    "Extra RPM 'Requires' entries, e.g. qt6-qtdeclarative")

set(CPACK_DEBIAN_PACKAGE_NAME "swprogrammer")
set(CPACK_DEBIAN_PACKAGE_SECTION "devel")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${_swp_contact}")
set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
    "${_swp_description}\n SWProgrammer inspects raw, Intel HEX, Motorola S-record, UF2 and ELF\n firmware images and writes them over serial UART bootloaders, UF2\n bootloader volumes and OpenOCD debug probes, with a built-in virtual\n target for practising the workflow without hardware.")
if(SWP_DEB_DEPENDS)
    string(REPLACE ";" ", " _swp_deb_depends "${SWP_DEB_DEPENDS}")
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "${_swp_deb_depends}")
else()
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "")
endif()
if(SWP_DEB_RECOMMENDS)
    string(REPLACE ";" ", " _swp_deb_recommends "${SWP_DEB_RECOMMENDS}")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "${_swp_deb_recommends}")
endif()

# --- RPM ------------------------------------------------------------------
set(CPACK_RPM_PACKAGE_NAME "swprogrammer")
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_RPM_PACKAGE_GROUP "Development/Tools")
set(CPACK_RPM_PACKAGE_SUMMARY "${_swp_description}")
set(CPACK_RPM_PACKAGE_DESCRIPTION "${_swp_description}")
set(CPACK_RPM_FILE_NAME "RPM-DEFAULT")
set(CPACK_RPM_PACKAGE_AUTOREQ "yes")
if(SWP_RPM_REQUIRES)
    set(CPACK_RPM_PACKAGE_REQUIRES "${SWP_RPM_REQUIRES}")
endif()

# --- NSIS (optional; package-windows.ps1 uses packaging/windows/installer.nsi
#     after windeployqt so the Qt runtime is included) ----------------------
set(CPACK_NSIS_DISPLAY_NAME "SWProgrammer ${PROJECT_VERSION}")
set(CPACK_NSIS_PACKAGE_NAME "SWProgrammer ${PROJECT_VERSION}")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
set(CPACK_NSIS_MODIFY_PATH ON)
set(CPACK_NSIS_EXECUTABLES_DIRECTORY "bin")
set(CPACK_NSIS_MENU_LINKS "bin/swprogrammer.exe" "SWProgrammer")
if(EXISTS "${PROJECT_SOURCE_DIR}/resources/icons/appicon.ico")
    set(CPACK_NSIS_MUI_ICON "${PROJECT_SOURCE_DIR}/resources/icons/appicon.ico")
    set(CPACK_NSIS_MUI_UNIICON "${PROJECT_SOURCE_DIR}/resources/icons/appicon.ico")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\swprogrammer.exe")
endif()

# --- DragNDrop / archives -------------------------------------------------
set(CPACK_ARCHIVE_THREADS 0)
set(CPACK_DMG_DISABLE_APPLICATIONS_SYMLINK OFF)
