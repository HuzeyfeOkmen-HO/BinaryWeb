cmake_minimum_required(VERSION 3.20)
project(BinaryWeb VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()
include(GNUInstallDirs)
include(CTest)

# Strictest warning set: -Werror makes every warning fatal, plus hardening.
# Applies to every target defined below (libraries, executables, tests).
set(BW_STRICT_FLAGS
  -Wall -Wextra -Wpedantic -Werror
  -Wconversion -Wsign-conversion -Wshadow
  -Wformat=2 -Wformat-overflow=2 -Wformat-truncation=2
  -Wstrict-prototypes -Wold-style-definition -Wmissing-prototypes -Wmissing-declarations
  -Wcast-qual -Wwrite-strings -Wundef -Wredundant-decls
  -Wfloat-equal -Wdouble-promotion
  -Wnull-dereference -Wduplicated-cond -Wduplicated-branches -Wlogical-op
  -Wstringop-overflow=4 -Wstringop-truncation
  -Wvla -Wjump-misses-init -Wimplicit-fallthrough=3
  -fstack-protector-strong -D_FORTIFY_SOURCE=2
)
add_compile_options(${BW_STRICT_FLAGS})
add_link_options(-Wl,-z,relro,-z,now)

find_package(Vulkan QUIET)
find_package(PkgConfig QUIET)
set(ENV{PKG_CONFIG_PATH} "/usr/lib64/pkgconfig:$ENV{PKG_CONFIG_PATH}")
pkg_check_modules(SODIUM REQUIRED libsodium)

if(PkgConfig_FOUND)
  pkg_check_modules(GSTREAMER QUIET IMPORTED_TARGET gstreamer-1.0 gstreamer-video-1.0 gstreamer-audio-1.0)
  pkg_check_modules(LIBPLACEBO QUIET IMPORTED_TARGET libplacebo)
  pkg_check_modules(WAYLAND QUIET IMPORTED_TARGET wayland-client)
  pkg_check_modules(PIPEWIRE QUIET IMPORTED_TARGET libpipewire-0.3)
endif()

add_executable(bwcc compiler/bwcc.c)
add_executable(bwresolve domain/bwresolve.c)
add_library(bw_uri STATIC browser/bw_uri.c)
target_include_directories(bw_uri PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/browser ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_library(bw-browser-core STATIC browser/core/site_package.c browser/core/site_document.c)
target_include_directories(bw-browser-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_executable(bw-site-check browser/core/site_check.c)
target_link_libraries(bw-site-check PRIVATE bw-browser-core)
add_library(bw-backend STATIC backend/bw_fetch.c)
target_include_directories(bw-backend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/browser)
target_link_libraries(bw-backend PUBLIC bw-browser-core bw-uri bw-discovery bw-transport bw-fileshare)
add_executable(bw-backend-cli backend/main.c)
target_link_libraries(bw-backend-cli PRIVATE bw-backend)
set_target_properties(bw-backend-cli PROPERTIES OUTPUT_NAME bw-backend)

# BW Protocol libraries
# moved to Rust (libbwsc / bwsc.rs) — memory-critical, opt disabled.
find_library(BWSC_LIB NAMES binaryweb_rust PATHS ${CMAKE_CURRENT_SOURCE_DIR}/rust/target/debug NO_DEFAULT_PATH)
find_library(SODIUM_LIB NAMES sodium)
add_library(bw-discovery STATIC src/bw_discovery.c)
target_include_directories(bw-discovery PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(bw-discovery PUBLIC)
add_library(bw-transport STATIC src/bw_transport.c src/bwkm.c)
target_include_directories(bw-transport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(bw-transport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(bw-transport PUBLIC ${BWSC_LIB})
add_library(bw-util STATIC src/util.c)
target_include_directories(bw-util PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(bw-util PUBLIC z)
add_library(bw-fileshare STATIC src/bw_fileshare.c)
target_include_directories(bw-fileshare PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(bw-fileshare PUBLIC bw-util)
add_library(bw-uri STATIC src/bw_uri.c)
target_include_directories(bw-uri PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# BW Server and Client (Rust libbwsc for bw_security + libsodium, found above)
add_executable(bw-server src/bw_server.c)
target_link_libraries(bw-server PRIVATE bw-discovery bw-transport bw-fileshare ${BWSC_LIB} ${SODIUM_LIB})
add_executable(bw-client src/bw_client.c)
target_link_libraries(bw-client PRIVATE bw-discovery bw-transport bw-fileshare bw-uri ${BWSC_LIB} ${SODIUM_LIB})

set(ALL_TARGETS bwcc bwresolve bw_uri bw-browser-core bw-site-check bw-backend bw-backend-cli bw-discovery bw-transport bw-fileshare bw-server bw-client)

# BinaryTube was removed from the 1.0.0 build (sources kept in
# src/binarytube/ for now, targets no longer defined).

find_program(CARGO_EXECUTABLE cargo)
if(CARGO_EXECUTABLE)
  add_custom_target(bw-rust-build COMMAND ${CARGO_EXECUTABLE} build --release WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/rust)
endif()

# Built-in Website architecture is suspended for the 1.0.0 release:
# the native .bwsite browser is not built by default (sources and
# the bw-browser-core/bw-backend libraries stay in the tree). Enable
# with -DBW_WITH_BUILTIN_WEBSITE=ON to resume development.
option(BW_WITH_BUILTIN_WEBSITE "Build the built-in website browser (suspended for 1.0.0)" OFF)
pkg_check_modules(SDL3 QUIET IMPORTED_TARGET sdl3)
pkg_check_modules(SDL3_TTF QUIET IMPORTED_TARGET sdl3-ttf)
if(BW_WITH_BUILTIN_WEBSITE AND SDL3_FOUND)
  add_executable(bw-browser src/bw_browser_sdl3.c)
  target_link_libraries(bw-browser PRIVATE bw-browser-core bw-backend PkgConfig::SDL3 m)
  if(SDL3_TTF_FOUND)
    target_link_libraries(bw-browser PRIVATE PkgConfig::SDL3_TTF)
    target_compile_definitions(bw-browser PRIVATE HAVE_SDL3_TTF=1)
  endif()
endif()
if(GSTREAMER_FOUND)
  add_library(bw-media INTERFACE)
  target_link_libraries(bw-media INTERFACE PkgConfig::GSTREAMER)
endif()
if(Vulkan_FOUND)
  add_library(bw-vulkan-backend INTERFACE)
  target_link_libraries(bw-vulkan-backend INTERFACE Vulkan::Vulkan)
endif()

if(BUILD_TESTING)
  add_executable(test_uri tests/test_uri.c)
  target_link_libraries(test_uri PRIVATE bw_uri)
  add_test(NAME uri_parser COMMAND test_uri)
  add_test(NAME reject_unknown_statement COMMAND ${CMAKE_COMMAND} -E env BWCC=$<TARGET_FILE:bwcc> SRC=${CMAKE_CURRENT_SOURCE_DIR}/tests/invalid.bw OUT=${CMAKE_CURRENT_BINARY_DIR}/invalid.bwsite sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_reject_invalid.sh)
  add_test(NAME compile_binary_web_site COMMAND ${CMAKE_COMMAND} -E env BWCC=$<TARGET_FILE:bwcc> SRC=${CMAKE_CURRENT_SOURCE_DIR}/examples/binary-web.bw OUT=${CMAKE_CURRENT_BINARY_DIR}/binary-web.bwsite sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_compile.sh)
  add_executable(test_package tests/test_package.c)
  target_link_libraries(test_package PRIVATE bw-browser-core)
  add_test(NAME package_validator_usage COMMAND test_package)
  add_executable(test_site_load tests/test_site_load.c)
  target_link_libraries(test_site_load PRIVATE bw-browser-core)
  add_test(NAME site_document_load COMMAND test_site_load ${CMAKE_CURRENT_BINARY_DIR}/binary-web.bwsite)
  set_tests_properties(compile_binary_web_site PROPERTIES FIXTURES_SETUP bwsite_pkg)
  set_tests_properties(site_document_load PROPERTIES FIXTURES_REQUIRED bwsite_pkg)
  add_executable(test_bwkm tests/test_bwkm.c)
  target_link_libraries(test_bwkm PRIVATE bw-transport)
  add_test(NAME bwkm_live COMMAND test_bwkm)
  set_tests_properties(bwkm_live PROPERTIES SKIP_RETURN_CODE 77)
  add_executable(test_transport tests/test_transport.c)
  target_link_libraries(test_transport PRIVATE bw-transport)
  add_test(NAME transport_encrypted COMMAND test_transport)
  set_tests_properties(transport_encrypted PROPERTIES SKIP_RETURN_CODE 77)
endif()
install(TARGETS bwcc bwresolve bw-site-check bw-backend-cli bw-server bw-client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# Project libraries are real static libraries and install with the
# executables (archive output in ${CMAKE_INSTALL_LIBDIR}).
install(TARGETS bw_uri bw-browser-core bw-backend bw-discovery bw-transport bw-util bw-fileshare bw-uri
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
if(BW_WITH_BUILTIN_WEBSITE AND SDL3_FOUND)
  install(TARGETS bw-browser RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

