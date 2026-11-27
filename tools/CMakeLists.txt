# GarlyFG tools: benchmarking, quality regression, pacing simulation, GPU info, image utilities.

function(garlyfg_tool name)
    add_executable(${name} ${name}/main.cpp)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
    target_link_libraries(${name} PRIVATE garlyfg_core)
    set_target_properties(${name} PROPERTIES FOLDER tools)
endfunction()

garlyfg_tool(fg_bench)
garlyfg_tool(fg_quality)
garlyfg_tool(fg_pacing)
garlyfg_tool(fg_gpuinfo)
garlyfg_tool(fg_imgtool)
if(WIN32)
    # Animated synthetic test "game" window for live mode (capture + overlay) testing.
    garlyfg_tool(fg_testwindow)
endif()

# ---------------------------------------------------------------------------
# ctest: run with `ctest --test-dir build --output-on-failure`
# ---------------------------------------------------------------------------
add_test(NAME quality_cpu
         COMMAND fg_quality --backend cpu --ci --res 640x360 --pairs 3)
add_test(NAME pacing
         COMMAND fg_pacing --ci --seconds 10)
add_test(NAME bench_smoke_cpu
         COMMAND fg_bench --backend cpu --res 640x360 --multiplier 2,4 --iters 2)
add_test(NAME imgtool_roundtrip
         COMMAND fg_imgtool selftest)
if(GARLYFG_ENABLE_D3D11)
    # WARP = Microsoft software rasterizer: runs on any Windows machine, even without a GPU.
    add_test(NAME quality_d3d11_warp
             COMMAND fg_quality --backend d3d11 --adapter warp --ci --res 640x360 --pairs 3)
    add_test(NAME cpu_vs_d3d11_warp
             COMMAND fg_quality --compare --adapter warp --res 640x360)
    add_test(NAME gpuinfo
             COMMAND fg_gpuinfo --selftest)
endif()
