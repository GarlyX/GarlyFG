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
    target_link_libraries(fg_testwindow PRIVATE winmm)  # timeBeginPeriod (also without the D3D11 backend)
    if(GARLYFG_ENABLE_D3D11)
        # Game-like presentation: flip-model swap chain + GPU load (GDI without the D3D11 backend).
        target_sources(fg_testwindow PRIVATE fg_testwindow/gpu_present.cpp fg_testwindow/ui_canvas.cpp
                                             fg_testwindow/game_hud.cpp)
        target_compile_definitions(fg_testwindow PRIVATE GARLYFG_TESTWINDOW_GPU)
        target_include_directories(fg_testwindow PRIVATE ${CMAKE_SOURCE_DIR}/src)  # game3d, d3d11/game3d_gpu
        target_link_libraries(fg_testwindow PRIVATE d3d11 dxgi d3dcompiler)
    endif()
endif()
if(GARLYFG_ENABLE_D3D11)
    # Phase 1 measurement tools (window recording, end-to-end latency) - need live mode (D3D11)
    garlyfg_tool(fg_record)
    garlyfg_tool(fg_latency)
    # Automated live mode scenarios (starts fg_testwindow itself), not part of ctest: needs a desktop session.
    garlyfg_tool(fg_livecheck)
endif()
garlyfg_tool(fg_ab)
# Phase 19: endurance / leak test
garlyfg_tool(fg_soak)
if(WIN32)
    target_link_libraries(fg_soak PRIVATE psapi)
endif()

# ---------------------------------------------------------------------------
# ctest: run with `ctest --test-dir build --output-on-failure`
# ---------------------------------------------------------------------------
add_test(NAME quality_cpu
         COMMAND fg_quality --backend cpu --ci --res 640x360 --pairs 3)
# Deterministic seed-7 CPU gate; GPU performance remains a local JSON report only.
add_test(NAME quality_baseline_cpu
         COMMAND fg_quality --backend cpu --res 640x360 --pairs 5 --multiplier 2 --scene objects,pan,rotate,fast,scenecut
                 --baseline ${CMAKE_CURRENT_SOURCE_DIR}/baselines/quality_cpu_640.json)
add_test(NAME pacing
         COMMAND fg_pacing --ci --seconds 10)
add_test(NAME quality_extrapolate_cpu
         COMMAND fg_quality --backend cpu --ci --extrapolate --res 640x360 --pairs 2 --multiplier 2)
add_test(NAME soak_short_cpu
         COMMAND fg_soak --backend cpu --seconds 8)
add_test(NAME pacing_target
         COMMAND fg_pacing --ci --seconds 10 --refresh 200 --target 200)
add_test(NAME bench_smoke_cpu
         COMMAND fg_bench --backend cpu --res 640x360 --multiplier 2,4 --iters 2)
add_test(NAME imgtool_roundtrip
         COMMAND fg_imgtool selftest)
# Corpus pipeline (fg_record format): synthetic corpora -> fg_quality --corpus / --corpus-dir (multi-stride)
add_test(NAME corpus_make
         COMMAND fg_imgtool corpus objects 320x180 ${CMAKE_BINARY_DIR}/test_corpora/objects --frames 25 --stride 4)
add_test(NAME corpus_make_pan
         COMMAND fg_imgtool corpus pan 320x180 ${CMAKE_BINARY_DIR}/test_corpora/pan --frames 25 --stride 4)
set_tests_properties(corpus_make corpus_make_pan PROPERTIES FIXTURES_SETUP corpus)
add_test(NAME corpus_eval
         COMMAND fg_quality --corpus ${CMAKE_BINARY_DIR}/test_corpora/objects --stride 2 --backend cpu)
add_test(NAME corpus_dir_eval
         COMMAND fg_quality --corpus-dir ${CMAKE_BINARY_DIR}/test_corpora --stride 2,4 --backend cpu)
set_tests_properties(corpus_eval corpus_dir_eval PROPERTIES FIXTURES_REQUIRED corpus)
if(GARLYFG_ENABLE_D3D11)
    # WARP = Microsoft software rasterizer: runs on any Windows machine, even without a GPU.
    add_test(NAME quality_d3d11_warp
             COMMAND fg_quality --backend d3d11 --adapter warp --ci --res 640x360 --pairs 3)
    add_test(NAME cpu_vs_d3d11_warp
             COMMAND fg_quality --compare --adapter warp --res 640x360)
    # Neural refinement on the GPU (a separate compile call once made its output black; see compileShaders).
    add_test(NAME quality_neural_d3d11_warp
             COMMAND fg_quality --backend d3d11 --adapter warp --neural --ci --scene objects,pan --multiplier 2
                     --res 640x360 --pairs 2)
    add_test(NAME profile_split_d3d11_warp
             COMMAND fg_quality --compare-stages --adapter warp --res 320x180)
    add_test(NAME profile_stages_d3d11_warp
             COMMAND fg_bench --backend d3d11 --adapter warp --stages --res 320x180 --multiplier 2 --iters 2)
    add_test(NAME quality_hdr_warp
             COMMAND fg_quality --hdr --adapter warp --ci --res 640x360 --pairs 2 --multiplier 2 --scene objects,pan,scenecut)
    add_test(NAME gpuinfo
             COMMAND fg_gpuinfo --selftest)
endif()

# Labels: `ctest -L fast` runs the quick checks (seconds), `ctest -L slow` the long quality / GPU runs.
set_tests_properties(pacing pacing_target imgtool_roundtrip PROPERTIES LABELS fast)
if(GARLYFG_ENABLE_D3D11)
    set_tests_properties(gpuinfo PROPERTIES LABELS fast)
endif()
