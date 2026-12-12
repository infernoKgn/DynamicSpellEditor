cmake_minimum_required(VERSION 3.22)

project(DynamicSpellEditor
    VERSION 1.3.2
    DESCRIPTION "In-game configurator for modded spells (SKSE SE/AE)"
    LANGUAGES CXX RC
)

# ----------------------------------------------------------------------------
# Global compiler settings
# ----------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Static MSVC runtime (/MT) so the DLL needs no VC++ redistributable.
# Must match across CommonLibSSE, fmt, spdlog and the plugin itself.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ----------------------------------------------------------------------------
# Dependencies via FetchContent
# ----------------------------------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# Vendored sources: point FetchContent at the already-extracted trees under
# deps/ so no network access is needed at configure time. The URL= below is a
# local fallback should the source-dir override ever be ignored.
set(FETCHCONTENT_SOURCE_DIR_FMT    "${CMAKE_CURRENT_SOURCE_DIR}/deps/fmt")
set(FETCHCONTENT_SOURCE_DIR_SPDLOG "${CMAKE_CURRENT_SOURCE_DIR}/deps/spdlog")

# CommonLibSSE does `find_package(fmt CONFIG REQUIRED)` / `find_package(spdlog
# CONFIG REQUIRED)`. We provide minimal stub config packages so those calls
# succeed; the real targets/headers come from FetchContent below.
set(DSE_DEPS_DIR "${CMAKE_BINARY_DIR}/_dse_deps")
file(MAKE_DIRECTORY "${DSE_DEPS_DIR}")
list(APPEND CMAKE_PREFIX_PATH "${DSE_DEPS_DIR}")

# --- fmt (must be available before spdlog, which needs it) ---
file(WRITE "${DSE_DEPS_DIR}/fmtConfig.cmake" "set(fmt_FOUND TRUE)\n")
set(fmt_DIR "${DSE_DEPS_DIR}" CACHE PATH "stub fmt config" FORCE)
FetchContent_Declare(
    fmt
    URL "${CMAKE_CURRENT_SOURCE_DIR}/deps/fmt.zip"
)
set(FMT_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(fmt)

# --- spdlog (built against external fmt) ---
set(SPDLOG_FMT_EXTERNAL ON CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
file(WRITE "${DSE_DEPS_DIR}/spdlogConfig.cmake" "set(spdlog_FOUND TRUE)\n")
set(spdlog_DIR "${DSE_DEPS_DIR}" CACHE PATH "stub spdlog config" FORCE)
FetchContent_Declare(
    spdlog
    URL "${CMAKE_CURRENT_SOURCE_DIR}/deps/spdlog.zip"
)
FetchContent_MakeAvailable(spdlog)

# --- nlohmann json (single-header, vendored locally; used for config.json) ---
# deps/nlohmann/nlohmann/json.hpp is the amalgamated single-header release, so
# an INTERFACE target with that include root is all that's needed.
add_library(nlohmann_json INTERFACE)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
target_include_directories(nlohmann_json INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/nlohmann"
)

# Include dirs CommonLibSSE's CMakeLists consumes directly as PRIVATE includes.
set(fmt_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/deps/fmt/include")
set(spdlog_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/deps/spdlog/include")
# Pre-seed the cache so CommonLibSSE's find_path(RAPIDCSV_INCLUDE_DIRS) reuses
# it; rapidcsv.h lives in extern/rapidcsv, which find_path would not search.
set(RAPIDCSV_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/extern/rapidcsv"
    CACHE PATH "Directory containing rapidcsv.h" FORCE)

# ----------------------------------------------------------------------------
# CommonLibSSE (Skyrim SE/AE scripting & RE library)
# ----------------------------------------------------------------------------
set(ENABLE_SKYRIM_AE ON  CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)

# CommonLibSSE's install(EXPORT) requires its PUBLIC dependencies to belong to an
# export set. fmt and spdlog are real targets built above; Version.lib is a plain
# SDK library (not a CMake target) and is therefore exempt. Register fmt/spdlog in
# the export set so the generate step validates cleanly. We build in-tree and never
# actually install CommonLibSSE, so this only affects generate-time validation.
install(TARGETS fmt spdlog EXPORT CommonLibSSE-targets)

# ----------------------------------------------------------------------------
# Plugin
# ----------------------------------------------------------------------------
include("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake")

set(DSE_SOURCES
    src/Config.cpp
    src/Lang.cpp
    src/Logging.cpp
    src/SpellRegistry.cpp
    src/CastHandler.cpp
    src/MenuUI.cpp
    src/DLLMain.cpp
)

add_commonlibsse_plugin(DynamicSpellEditor
    NAME "DynamicSpellEditor"
    AUTHOR "DynamicSpellEditor"
    # No explicit VERSION: add_commonlibsse_plugin falls back to PROJECT_VERSION,
    # so the SKSE-reported plugin version always tracks the project version (the
    # old explicit "VERSION 1.2.0" here had drifted out of sync with it).
    # AE runtimes. Add more here if you need other versions.
    COMPATIBLE_RUNTIMES 1.6.640 1.6.1130 1.6.1132 1.6.1170 1.6.1179
    # Minimum SKSE version in the manifest. 2.2.3 is the oldest SKSE that
    # supports the oldest declared runtime (1.6.640); without this the plugin
    # could load on any SKSE version, including ones lacking the API it uses.
    MINIMUM_SKSE_VERSION "2.2.3"
    SOURCES ${DSE_SOURCES}
)

target_include_directories(DynamicSpellEditor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/extern/rapidcsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/extern/skse-menu-framework-api"
)

# Match SKSE Menu Framework's own build flags: the framework's fat header pulls
# in <windows.h>, so suppress the min/max macros and use wide-char APIs.
target_compile_definitions(DynamicSpellEditor PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)

# Plugin version as a string macro, used by the startup log banner in
# DLLMain.cpp so it can never drift away from the project version above.
target_compile_definitions(DynamicSpellEditor PRIVATE
    DSE_VERSION_STRING="${PROJECT_VERSION}"
)

# Embed a Windows version resource (the DLL's file properties) generated from
# the project version. add_commonlibsse_plugin's VERSION only sets the
# SKSE-reported plugin version; without this the DLL showed no version
# information at all.
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc"
    @ONLY
)
target_sources(DynamicSpellEditor PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc"
)

target_link_libraries(DynamicSpellEditor PRIVATE
    nlohmann_json::nlohmann_json
    fmt::fmt
    spdlog::spdlog
    user32   # GetAsyncKeyState / GetForegroundWindow — reset-hotkey polling
)

# The auto-generated __<target>Plugin.cpp uses the `sv` literal at global
# scope; CommonLibSSE only imports std::literals inside its own namespaces.
# Force-include a tiny header that does it globally so that file compiles.
if(MSVC)
    target_compile_options(DynamicSpellEditor PRIVATE
        "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/dse_pch.h"
    )
endif()
