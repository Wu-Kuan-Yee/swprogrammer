# SPDX-License-Identifier: MIT
#
# Cross-platform translation embedding for SWProgrammer.
#
# Qt's qt_add_translations() relies on the Qt6LinguistTools package, which is a
# host tool package and is not shipped in every cross-compilation Qt kit
# (Android, iOS, WebAssembly, HarmonyOS). This helper locates lrelease from the
# Qt host tools (Qt6::lrelease target, QT_HOST_PATH, or PATH), compiles each
# .ts catalog to .qm, and embeds the results under qrc:/i18n/.
#
# Usage:
#   swp_add_translations(<target> <catalog.ts> [<catalog2.ts> ...])

function(swp_add_translations target)
    if(NOT SWP_ENABLE_TRANSLATIONS)
        return()
    endif()

    set(ts_files ${ARGN})
    if(NOT ts_files)
        return()
    endif()

    set(lrelease_executable "")
    if(TARGET Qt6::lrelease)
        get_target_property(_swp_lrelease_location Qt6::lrelease IMPORTED_LOCATION)
        if(_swp_lrelease_location AND EXISTS "${_swp_lrelease_location}")
            set(lrelease_executable "${_swp_lrelease_location}")
        endif()
    endif()

    if(NOT lrelease_executable)
        find_program(SWP_LRELEASE_EXECUTABLE
            NAMES lrelease lrelease6 lrelease-qt6
            HINTS
                "${QT_HOST_PATH}/bin"
                "$ENV{QT_HOST_PATH}/bin"
                "${Qt6_DIR}/../../../bin"
                "$ENV{QTDIR}/bin"
                "$ENV{QT_ROOT}/bin"
        )
        if(SWP_LRELEASE_EXECUTABLE)
            set(lrelease_executable "${SWP_LRELEASE_EXECUTABLE}")
        endif()
    endif()

    if(NOT lrelease_executable)
        message(STATUS
            "lrelease not found: translation catalogs will not be compiled for target '${target}'. "
            "Install Qt LinguistTools or pass -DQT_HOST_PATH=<Qt host prefix>.")
        return()
    endif()

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/swp-translations")
    file(MAKE_DIRECTORY "${output_dir}")
    set(qm_files "")

    foreach(ts_file IN LISTS ts_files)
        get_filename_component(catalog_name "${ts_file}" NAME_WE)
        set(qm_file "${output_dir}/${catalog_name}.qm")
        add_custom_command(
            OUTPUT "${qm_file}"
            COMMAND "${lrelease_executable}" -silent "${ts_file}" -qm "${qm_file}"
            DEPENDS "${ts_file}"
            COMMENT "Compiling ${catalog_name}.qm"
            VERBATIM
        )
        list(APPEND qm_files "${qm_file}")
    endforeach()

    qt_add_resources(${target} "swp_translations"
        PREFIX "/i18n"
        BASE "${output_dir}"
        FILES ${qm_files}
    )

    # Make sure the generated .qm files exist before rcc processes the
    # resource list, including when building with Ninja.
    add_custom_target(${target}_translations DEPENDS ${qm_files})
    add_dependencies(${target} ${target}_translations)

    list(LENGTH ts_files swp_ts_count)
    message(STATUS
        "Embedding ${swp_ts_count} translation catalog(s) into '${target}' using ${lrelease_executable}")
endfunction()
