# DESCRIPTION: Verilator: SystemC package selection configuration test
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

cmake_minimum_required(VERSION 3.12)
project(systemc_import LANGUAGES CXX)

set(mock_root "${CMAKE_CURRENT_BINARY_DIR}/systemc")
file(MAKE_DIRECTORY "${mock_root}/include" "${mock_root}/lib")
file(WRITE "${mock_root}/include/systemc.h" "// Mock SystemC header\n")
file(WRITE "${mock_root}/lib/libsystemc.mock" "Mock SystemC library\n")
set(SYSTEMC_INCLUDEDIR "${mock_root}/include" CACHE PATH "" FORCE)
set(SYSTEMC_LIBRARY "${mock_root}/lib/libsystemc.mock" CACHE FILEPATH "" FORCE)

if(NOT IMPORT_MODE STREQUAL "legacy")
    set(mock_location "${SYSTEMC_LIBRARY}")
    if(IMPORT_MODE STREQUAL "mismatch")
        set(mock_location "${mock_root}/lib/other.mock")
        file(WRITE "${mock_location}" "Another SystemC library\n")
    endif()
    set(mock_config "${mock_root}/lib/cmake/SystemCLanguage")
    file(MAKE_DIRECTORY "${mock_config}")
    file(
        WRITE "${mock_config}/SystemCLanguageConfig.cmake"
        "add_library(SystemC::systemc SHARED IMPORTED)\n"
        "set_target_properties(SystemC::systemc PROPERTIES\n"
        "  IMPORTED_CONFIGURATIONS Release\n"
        "  IMPORTED_LOCATION_RELEASE \"${mock_location}\"\n"
        "  INTERFACE_COMPILE_FEATURES cxx_std_17)\n"
    )
    if(IMPORT_MODE STREQUAL "multiconfig")
        file(WRITE "${mock_root}/lib/debug.mock" "Debug SystemC library\n")
        file(
            APPEND "${mock_config}/SystemCLanguageConfig.cmake"
            "set_property(TARGET SystemC::systemc APPEND PROPERTY IMPORTED_CONFIGURATIONS Debug)\n"
            "set_target_properties(SystemC::systemc PROPERTIES\n"
            "  IMPORTED_LOCATION_DEBUG \"${mock_root}/lib/debug.mock\")\n"
        )
    endif()
endif()

find_package(verilator REQUIRED HINTS "${VERILATOR_ROOT}")
_verilator_find_systemc()
get_target_property(actual_link Verilator::systemc INTERFACE_LINK_LIBRARIES)
get_target_property(
    actual_include
    Verilator::systemc
    INTERFACE_INCLUDE_DIRECTORIES
)
if(NOT actual_include STREQUAL SYSTEMC_INCLUDEDIR)
    message(FATAL_ERROR "Explicit SystemC include selection changed")
endif()
if(IMPORT_MODE STREQUAL "match")
    if(NOT actual_link STREQUAL "SystemC::systemc")
        message(
            FATAL_ERROR
            "Matching package usage requirements were discarded"
        )
    endif()
    get_target_property(features SystemC::systemc INTERFACE_COMPILE_FEATURES)
    if(NOT features STREQUAL "cxx_std_17")
        message(FATAL_ERROR "Missing package C++ standard requirement")
    endif()
elseif(NOT actual_link STREQUAL SYSTEMC_LIBRARY)
    message(FATAL_ERROR "Explicit SystemC library selection changed")
endif()
