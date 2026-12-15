# ---------------------------------------------------------------------------
# Core library: firmware parsing, protocols, device discovery, flash engine.
# ---------------------------------------------------------------------------
add_library(swp_core STATIC
    core/backends/backendkind.cpp
    core/backends/flashbackend.cpp
    core/backends/backendregistry.cpp
    core/backends/openocdbackend.cpp
    core/backends/simulatorbackend.cpp
    core/backends/stk500backend.cpp
    core/backends/stm32serialbackend.cpp
    core/backends/uf2backend.cpp
    core/checksum/checksum.cpp
    core/devices/devicediscovery.cpp
    core/flash/flashengine.cpp
    core/firmware/firmwareimage.cpp
    core/firmware/firmwareloader.cpp
    core/transport/serialtransport.cpp
)

add_library(SWProgrammer::Core ALIAS swp_core)

target_include_directories(swp_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(swp_core
    PUBLIC
        Qt6::Core
)
if(SWP_ENABLE_SERIAL_PORT AND Qt6SerialPort_FOUND)
    target_link_libraries(swp_core PRIVATE Qt6::SerialPort)
    target_compile_definitions(swp_core PUBLIC SWP_HAS_SERIALPORT=1)
endif()

# ---------------------------------------------------------------------------
# Application layer: UI state, persistence, themes, localization, history.
# ---------------------------------------------------------------------------
add_library(swp_app STATIC
    app/appcontroller.cpp
    app/historystore.cpp
    app/languagemanager.cpp
    app/logmodel.cpp
    app/settings.cpp
    app/thememanager.cpp
)

add_library(SWProgrammer::App ALIAS swp_app)

target_include_directories(swp_app
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(swp_app
    PUBLIC
        SWProgrammer::Core
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
    PRIVATE
        Qt6::Concurrent
)
target_compile_definitions(swp_app PRIVATE SWP_VERSION="${PROJECT_VERSION}")

# ---------------------------------------------------------------------------
# QML module and executable.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SWP_QML_ABSOLUTE_FILES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml
)
set(SWP_QML_FILES "")
foreach(qml_file IN LISTS SWP_QML_ABSOLUTE_FILES)
    file(RELATIVE_PATH qml_relative "${CMAKE_CURRENT_SOURCE_DIR}/qml" "${qml_file}")
    # Preserve the qml/ directory structure inside the QML module so relative
    # imports such as "pages" resolve in source and in the resource bundle.
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_relative}")
    list(APPEND SWP_QML_FILES "${qml_file}")
endforeach()
if(NOT SWP_QML_FILES)
    message(FATAL_ERROR "No QML files found under src/qml")
endif()

qt_add_executable(swprogrammer MANUAL_FINALIZATION
    main.cpp
)

qt_add_qml_module(swprogrammer
    URI SWProgrammer
    VERSION 1.0
    QML_FILES
        ${SWP_QML_FILES}
)

target_link_libraries(swprogrammer
    PRIVATE
        SWProgrammer::App
        SWProgrammer::Core
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickLayouts
        Qt6::QuickDialogs2
        Qt6::QuickShapes
)
target_compile_definitions(swprogrammer PRIVATE SWP_VERSION="${PROJECT_VERSION}")

# Application resources (icons, embedded metadata).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/appicon.png)
    qt_add_resources(swprogrammer "swp_assets"
        PREFIX "/assets"
        BASE ${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons
        FILES
            ${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/appicon.png
    )
endif()

# Localization catalogs: compiled Qt translation files are embedded under
# qrc:/i18n/. Without LinguistTools the source strings remain available.
if(SWP_ENABLE_TRANSLATIONS AND Qt6LinguistTools_FOUND)
    file(GLOB SWP_TS_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../i18n/*.ts)
    if(SWP_TS_FILES)
        qt_add_translations(swprogrammer
            TS_FILES ${SWP_TS_FILES}
            RESOURCE_PREFIX "/i18n"
        )
    endif()
endif()

if(WIN32)
    set_target_properties(swprogrammer PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
if(APPLE AND NOT IOS AND NOT HARMONYOS)
    set_target_properties(swprogrammer PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "SWProgrammer"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.swprogrammer.app"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 SWProgrammer contributors"
    )
endif()

# Platform packaging hooks (Android/iOS/HarmonyOS/Web properties, icons, etc.).
include(${PROJECT_SOURCE_DIR}/cmake/SWPPlatform.cmake OPTIONAL)

qt_finalize_executable(swprogrammer)

install(TARGETS swprogrammer
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# ---------------------------------------------------------------------------
# Development-only screenshot capture harness. Built only alongside tests;
# never installed or shipped. See tools/capture.cpp.
# ---------------------------------------------------------------------------
if(SWP_BUILD_TESTS)
    qt_add_executable(swprogrammer-capture MANUAL_FINALIZATION
        ${PROJECT_SOURCE_DIR}/tools/capture.cpp
    )
    qt_add_qml_module(swprogrammer-capture
        URI SWProgrammerPreview
        VERSION 1.0
        QML_FILES
            ${SWP_QML_FILES}
    )
    target_link_libraries(swprogrammer-capture
        PRIVATE
            SWProgrammer::App
            SWProgrammer::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Qml
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::QuickLayouts
            Qt6::QuickDialogs2
            Qt6::QuickShapes
    )
    target_compile_definitions(swprogrammer-capture PRIVATE
        SWP_VERSION="${PROJECT_VERSION}"
        SWP_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    )
    if(SWP_ENABLE_TRANSLATIONS AND Qt6LinguistTools_FOUND)
        file(GLOB SWP_CAPTURE_TS_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../i18n/*.ts)
        if(SWP_CAPTURE_TS_FILES)
            # The capture harness loads the same catalogs as the real app so
            # localized screenshots are rendered from actual translations.
            qt_add_translations(swprogrammer-capture
                TS_FILES ${SWP_CAPTURE_TS_FILES}
                RESOURCE_PREFIX "/i18n"
            )
        endif()
    endif()
    qt_finalize_executable(swprogrammer-capture)
endif()
