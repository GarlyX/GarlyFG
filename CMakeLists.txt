cmake_minimum_required(VERSION 3.20)

project(GarlyFG
    VERSION 1.1.0
    DESCRIPTION "GarlyFG - GPU-agnostic frame generation (2x-4x)"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(GARLYFG_BUILD_APP   "Build the GarlyFG application (GUI + CLI)" ON)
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
if(WIN32)
    # FPS counter drawing (DirectWrite): the overlay and the GUI's counter preview share it.
    target_sources(garlyfg_core PRIVATE src/live/counter_renderer.cpp)
    target_link_libraries(garlyfg_core PUBLIC d2d1 dwrite)
endif()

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
# Application: garlyfg.exe (windowed GUI, Direct2D) and garlyfg-cli.exe (the same program as a console
# application, for scripts that wait for --headless / --capture / --diag output)
# ---------------------------------------------------------------------------
if(GARLYFG_BUILD_APP)
    add_library(garlyfg_app OBJECT
        app/cli.cpp
        app/app.cpp
        app/live_cli.cpp
        app/settings_io.cpp
        app/session_log.cpp
        app/diagnostics.cpp
        app/demo_runner.cpp
        app/system_inventory.cpp
        app/gui/gfx.cpp
        app/gui/ui.cpp
        app/gui/main_window.cpp
        app/gui/pages.cpp
        app/gui/telemetry.cpp)
    target_include_directories(garlyfg_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/app
                                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)  # live/counter_renderer.hpp
    target_link_libraries(garlyfg_app PUBLIC garlyfg_core)
    if(WIN32)
        # dbghelp: crash minidumps; d2d1/dwrite/windowscodecs: GUI drawing and screenshots
        target_link_libraries(garlyfg_app PUBLIC dbghelp d2d1 dwrite windowscodecs dwmapi winmm shell32 dxgi)
    endif()

    add_executable(garlyfg WIN32 app/main.cpp app/garlyfg.rc)
    target_link_libraries(garlyfg PRIVATE garlyfg_app)
    target_compile_definitions(garlyfg PRIVATE GARLYFG_GUI_SUBSYSTEM=1)
    if(MSVC)
        target_link_options(garlyfg PRIVATE /ENTRY:mainCRTStartup)  # keep main(argc, argv)
    elseif(MINGW)
        target_link_options(garlyfg PRIVATE -mconsole)
    endif()

    add_executable(garlyfg-cli app/main.cpp app/garlyfg.rc)
    target_link_libraries(garlyfg-cli PRIVATE garlyfg_app)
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
