# Copyright (C) 2026 Binary Web Compiler contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This file is part of Binary Web Compiler (BWC) and is licensed under the
# GNU General Public License, version 3 or (at your option) any later version.

cmake_minimum_required(VERSION 4.4.5)

project(
    BinaryWebCompiler
    VERSION 0.2.0
    DESCRIPTION "Binary Web Compiler — modular C implementation"
    LANGUAGES C
)

include(CheckCSourceCompiles)
include(CheckIPOSupported)
include(GNUInstallDirs)
find_package(ZLIB REQUIRED)

set(CMAKE_REQUIRED_FLAGS "-std=c2y")
check_c_source_compiles("int main(void) { void *pointer = nullptr; return pointer != nullptr; }"
                        BWC_C2Y_NULLPTR_SUPPORTED)
set(CMAKE_REQUIRED_FLAGS "-std=c23")
check_c_source_compiles("int main(void) { void *pointer = nullptr; return pointer != nullptr; }"
                        BWC_C23_NULLPTR_SUPPORTED)
unset(CMAKE_REQUIRED_FLAGS)

if(BWC_C2Y_NULLPTR_SUPPORTED)
    set(BWC_C_STANDARD_FLAG "-std=c2y")
    message(STATUS "BWC build language mode: C2y (C26 draft) via ${CMAKE_C_COMPILER_ID}")
elseif(BWC_C23_NULLPTR_SUPPORTED)
    set(BWC_C_STANDARD_FLAG "-std=c23")
    message(STATUS "BWC build language mode: C23 via ${CMAKE_C_COMPILER_ID}")
else()
    message(FATAL_ERROR "BWC requires a compiler supporting -std=c2y or -std=c23.")
endif()

add_executable(bwc
    src/main.c
    src/cli.c
    src/buffer.c
    src/util.c
    src/parser.c
    src/ir.c
    src/package.c
    src/native.c
    src/net.c
    src/compiler.c
)

target_include_directories(bwc
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(bwc PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(bwc PRIVATE
    "${BWC_C_STANDARD_FLAG}"
    -Wall
    -Wextra
    -Wpedantic
    -Wconversion
    -Wshadow
    -Wstrict-prototypes
    -Wmissing-prototypes
    -Wformat=2
    -Wundef
)
target_link_libraries(bwc PRIVATE ZLIB::ZLIB)

option(BWC_ENABLE_LTO "Enable link-time optimization for Release builds when supported" ON)
if(BWC_ENABLE_LTO AND CMAKE_BUILD_TYPE MATCHES "^[Rr]elease$")
    check_ipo_supported(RESULT BWC_IPO_SUPPORTED OUTPUT BWC_IPO_ERROR LANGUAGES C)
    if(BWC_IPO_SUPPORTED)
        set_property(TARGET bwc PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        message(STATUS "BWC Release LTO: enabled")
    else()
        message(STATUS "BWC Release LTO: unavailable (${BWC_IPO_ERROR})")
    endif()
endif()

set_target_properties(bwc PROPERTIES
    OUTPUT_NAME "bwc"
    C_EXTENSIONS OFF
)

install(TARGETS bwc RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY include/bwc DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

include(CTest)
if(BUILD_TESTING)
    add_test(
        NAME bwc_smoke
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.sh"
                "$<TARGET_FILE:bwc>"
                "${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.bw"
                "${CMAKE_CURRENT_BINARY_DIR}/test-work"
    )
endif()

install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}")
