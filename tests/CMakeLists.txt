# Tests are auto-discovered so independently developed test files do not need
# to edit a shared source list. Each file is tst_<name>.cpp and uses Qt Test.
file(GLOB SWP_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp")
# UI tests need the QML module and Qt Quick, so they are wired up separately
# below instead of using the headless unit-test target pattern.
list(FILTER SWP_TEST_SOURCES EXCLUDE REGEX "tst_ui_.*\\.cpp$")

if(NOT SWP_TEST_SOURCES)
    message(STATUS "No test sources found")
    return()
endif()

foreach(test_source IN LISTS SWP_TEST_SOURCES)
    get_filename_component(test_name "${test_source}" NAME_WE)
    add_executable(${test_name} ${test_source})
    target_link_libraries(${test_name}
        PRIVATE
            SWProgrammer::App
            SWProgrammer::Core
            Qt6::Test
            Qt6::Gui
            Qt6::Qml
    )
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
        TIMEOUT 120
    )
endforeach()

# UI shell tests: load the real Main.qml module and exercise scrolling,
# dialogs, and focus behaviour through a real QQuickWindow.
file(GLOB SWP_UI_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_ui_*.cpp")
foreach(qml_file IN LISTS SWP_QML_FILES)
    file(RELATIVE_PATH qml_relative "${PROJECT_SOURCE_DIR}/src/qml" "${qml_file}")
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_relative}")
endforeach()
foreach(test_source IN LISTS SWP_UI_TEST_SOURCES)
    get_filename_component(test_name "${test_source}" NAME_WE)
    qt_add_executable(${test_name} ${test_source})
    qt_add_qml_module(${test_name}
        URI SWProgrammerUiTest
        VERSION 1.0
        QML_FILES
            ${SWP_QML_FILES}
    )
    target_link_libraries(${test_name}
        PRIVATE
            SWProgrammer::App
            SWProgrammer::Core
            Qt6::Test
            Qt6::Gui
            Qt6::Qml
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::QuickLayouts
            Qt6::QuickDialogs2
            Qt6::QuickShapes
    )
    target_compile_definitions(${test_name} PRIVATE
        SWP_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    )
    file(GLOB SWP_UI_TS_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/i18n/*.ts")
    if(SWP_UI_TS_FILES AND COMMAND swp_add_translations)
        swp_add_translations(${test_name} ${SWP_UI_TS_FILES})
    endif()
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
        TIMEOUT 120
    )
endforeach()
