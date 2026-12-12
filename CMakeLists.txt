cmake_minimum_required(VERSION 3.22)

project(DynamicSpellEditor
    VERSION 1.3.0
    DESCRIPTION "In-game configurator for modded spells (SKSE SE/AE)"
    LANGUAGES CXX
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
# The third-party sources are NOT vendored in this repository; they are fetched
# from GitHub at configure time. We use URL= (release archives) rather than
# GIT_REPOSITORY so the build needs only network access, not a git client.
# Versions are pinned to release tags / commit archives so the build is
# reproducible.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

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
    URL https://github.com/fmtlib/fmt/archive/refs/tags/11.1.4.zip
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
    URL https://github.com/gabime/spdlog/archive/refs/tags/v1.15.2.zip
)
FetchContent_MakeAvailable(spdlog)

# --- nlohmann json (single-header; used for config.json) ---
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.12.0.zip
)
FetchContent_MakeAvailable(nlohmann_json)

# Include dirs CommonLibSSE's CMakeLists consumes directly as PRIVATE includes.
set(fmt_INCLUDE_DIRS "${fmt_SOURCE_DIR}/include")
set(spdlog_INCLUDE_DIRS "${spdlog_SOURCE_DIR}/include")

# ----------------------------------------------------------------------------
# rapidcsv (d99kris) — single-header CSV library referenced by CommonLibSSE
# (REL/Relocation.h). Fetched and pre-seeded so CommonLibSSE's
# find_path(RAPIDCSV_INCLUDE_DIRS) reuses it instead of failing with NOTFOUND.
# ----------------------------------------------------------------------------
FetchContent_Declare(
    rapidcsv
    URL https://github.com/d99kris/rapidcsv/archive/refs/tags/v9.09.zip
)
FetchContent_Populate(rapidcsv)
FetchContent_GetProperties(rapidcsv SOURCE_DIR DSE_RAPIDCSV_DIR)
if(EXISTS "${DSE_RAPIDCSV_DIR}/src/rapidcsv.h")
    set(_dse_rapidcsv_inc "${DSE_RAPIDCSV_DIR}/src")
else()
    set(_dse_rapidcsv_inc "${DSE_RAPIDCSV_DIR}")
endif()
set(RAPIDCSV_INCLUDE_DIRS "${_dse_rapidcsv_inc}"
    CACHE PATH "Directory containing rapidcsv.h" FORCE)

# ----------------------------------------------------------------------------
# CommonLibSSE (Skyrim SE/AE scripting & RE library)
# ----------------------------------------------------------------------------
set(ENABLE_SKYRIM_AE ON  CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    CommonLibSSE
    URL https://github.com/CharmedBaryon/CommonLibSSE/archive/refs/tags/v3.7.0.zip
)
FetchContent_Populate(CommonLibSSE)
FetchContent_GetProperties(CommonLibSSE SOURCE_DIR DSE_CLSSE_DIR)

# Workaround for a CommonLibSSE v3.7.0 bug: cmake/CommonLibSSE.cmake uses an
# unquoted  list(LENGTH ${ADD_COMMONLIBSSE_PLUGIN_COMPATIBLE_RUNTIMES} ...)  in
# add_commonlibsse_plugin(), which fails on newer CMake when COMPATIBLE_RUNTIMES
# is a list. Quote the variable (the same fix applied in downstream forks).
# Idempotent: if the file is already patched the search string no longer matches.
set(_dse_clsse_cmake "${DSE_CLSSE_DIR}/cmake/CommonLibSSE.cmake")
file(READ "${_dse_clsse_cmake}" _dse_clsse_content)
string(REPLACE
    [=[list(LENGTH ${ADD_COMMONLIBSSE_PLUGIN_COMPATIBLE_RUNTIMES} commonlibsse_plugin_compatibility_count)]=]
    [=[list(LENGTH "${ADD_COMMONLIBSSE_PLUGIN_COMPATIBLE_RUNTIMES}" commonlibsse_plugin_compatibility_count)]=]
    _dse_clsse_content "${_dse_clsse_content}")
file(WRITE "${_dse_clsse_cmake}" "${_dse_clsse_content}")

add_subdirectory("${DSE_CLSSE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_commonlibsse" EXCLUDE_FROM_ALL)

# CommonLibSSE's install(EXPORT) requires its PUBLIC dependencies to belong to an
# export set. fmt and spdlog are real targets built above; register them in the
# export set so the generate step validates cleanly. We build in-tree and never
# actually install CommonLibSSE, so this only affects generate-time validation.
install(TARGETS fmt spdlog EXPORT CommonLibSSE-targets)

include("${DSE_CLSSE_DIR}/cmake/CommonLibSSE.cmake")

# ----------------------------------------------------------------------------
# SKSE Menu Framework API (header-only; provides SKSEMenuFramework.h)
# ----------------------------------------------------------------------------
FetchContent_Declare(
    skse_menu_framework_api
    URL https://github.com/QTR-Modding/SKSE-Menu-Framework-3-API/archive/1dcb70179076aae4ab626f43c5baab2735ca5877.zip
)
FetchContent_Populate(skse_menu_framework_api)
FetchContent_GetProperties(skse_menu_framework_api SOURCE_DIR DSE_MF_API_DIR)

# ----------------------------------------------------------------------------
# Plugin
# ----------------------------------------------------------------------------
set(DSE_SOURCES
    src/Config.cpp
    src/Lang.cpp
    src/SpellRegistry.cpp
    src/CastHandler.cpp
    src/MenuUI.cpp
    src/DLLMain.cpp
)

add_commonlibsse_plugin(DynamicSpellEditor
    NAME "DynamicSpellEditor"
    AUTHOR "DynamicSpellEditor"
    VERSION 1.3.0
    # AE runtimes. Add more here if you need other versions.
    COMPATIBLE_RUNTIMES 1.6.640 1.6.1130 1.6.1132 1.6.1170 1.6.1179
    SOURCES ${DSE_SOURCES}
)

target_include_directories(DynamicSpellEditor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${DSE_MF_API_DIR}"
    # REL/Relocation.h (pulled in via SKSE.h) includes <rapidcsv.h>; CommonLibSSE
    # only adds it as a PRIVATE include, so the plugin needs it too.
    "${RAPIDCSV_INCLUDE_DIRS}"
)

# Match SKSE Menu Framework's own build flags: the framework's fat header pulls
# in <windows.h>, so suppress the min/max macros and use wide-char APIs.
target_compile_definitions(DynamicSpellEditor PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)

target_link_libraries(DynamicSpellEditor PRIVATE
    nlohmann_json::nlohmann_json
    fmt::fmt
    spdlog::spdlog
    user32   # GetAsyncKeyState — reset-hotkey polling
)

# The auto-generated __<target>Plugin.cpp uses the `sv` literal at global
# scope; CommonLibSSE only imports std::literals inside its own namespaces.
# Force-include a tiny header that does it globally so that file compiles.
if(MSVC)
    target_compile_options(DynamicSpellEditor PRIVATE
        "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/dse_pch.h"
    )
endif()