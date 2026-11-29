cmake_minimum_required(VERSION 3.20)

project(GarlyFG
    VERSION 1.1.0
    DESCRIPTION "GarlyFG - GPU-agnostic frame generation (2x-4x) with a terminal UI"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(GARLYFG_BUILD_APP   "Build the GarlyFG terminal UI application" ON)
option(GARLYFG_BUILD_TOOLS "Build the test / benchmark tools in tools/"  ON)
if(WIN32)
    option(GARLYFG_ENABLE_D3D11 "Build the D3D11 compute backend (any DX11 GPU)" ON)
else()
    set(GARLYFG_ENABLE_D3D11 OFF)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

if(WIN32)
    # For every Windows compiler (MSVC, clang): keep min/max usable, slim windows.h, wide Win32 API.
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
endif()
if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /MP /Zc:__cplusplus)
    # Fast float math for the CPU reference path
    add_compile_options($<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/fp:fast>)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
    add_compile_options($<$<CONFIG:Release>:-O3>)
endif()

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# Core library
# ---------------------------------------------------------------------------
add_library(garlyfg_core STATIC
    src/image.cpp
    src/image_io.cpp
    src/metrics.cpp
    src/thread_pool.cpp
    src/settings.cpp
    src/synthetic_scene.cpp
    src/game3d.cpp
    src/frame_generator.cpp
    src/frame_pacer.cpp
    src/evaluation.cpp
    src/interpolator_factory.cpp
    src/gpu_info.cpp
    src/cpu/cpu_interpolator.cpp
    src/nn/refine.cpp
)
target_include_directories(garlyfg_core
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(garlyfg_core PUBLIC Threads::Threads)

if(GARLYFG_ENABLE_D3D11)
    target_sources(garlyfg_core PRIVATE
        src/d3d11/d3d11_interpolator.cpp
        src/d3d11/d3d11_shaders.cpp
        src/d3d11/hdr_eval.cpp
        src/d3d11/game3d_gpu.cpp
        # Live mode: window capture (Windows.Graphics.Capture) + overlay presentation
        src/live/wgc_capture.cpp
        src/live/dxgi_capture.cpp
        src/live/overlay_presenter.cpp
        src/live/window_list.cpp
        src/live/live_session.cpp
        src/live/system_info.cpp
        src/live/measure.cpp
        src/live/vblank_tracker.cpp)
    target_compile_definitions(garlyfg_core PUBLIC GARLYFG_HAS_D3D11=1 GARLYFG_HAS_LIVE=1)
    target_link_libraries(garlyfg_core PUBLIC d3d11 dxgi d3dcompiler winmm dcomp dwmapi windowsapp)
endif()

# ---------------------------------------------------------------------------
# Terminal UI application
# ---------------------------------------------------------------------------
if(GARLYFG_BUILD_APP)
    add_executable(garlyfg
        app/main.cpp
        app/cli.cpp
        app/app.cpp
        app/panels.cpp
        app/live_cli.cpp
        app/settings_io.cpp
        app/session_log.cpp
        app/diagnostics.cpp
        app/demo_runner.cpp
        app/tui/terminal.cpp
        app/tui/canvas.cpp)
    target_include_directories(garlyfg PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app)
    target_link_libraries(garlyfg PRIVATE garlyfg_core)
    if(WIN32)
        target_link_libraries(garlyfg PRIVATE dbghelp)  # crash minidumps (Phase 19)
    endif()
endif()

# ---------------------------------------------------------------------------
# Tools + tests
# ---------------------------------------------------------------------------
enable_testing()
if(GARLYFG_BUILD_TOOLS)
    add_subdirectory(tools)
endif()
if(GARLYFG_BUILD_APP)
    add_subdirectory(tests)
endif()
