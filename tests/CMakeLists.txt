# Tests are auto-discovered so independently developed test files do not need
# to edit a shared source list. Each file is tst_<name>.cpp and uses Qt Test.
file(GLOB SWP_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp")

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

