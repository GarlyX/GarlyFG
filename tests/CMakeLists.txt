add_executable(fg_unit_tests
    main.cpp
    unit_tests.cpp
    ${CMAKE_SOURCE_DIR}/app/cli.cpp
    ${CMAKE_SOURCE_DIR}/app/settings_io.cpp
    ${CMAKE_SOURCE_DIR}/app/session_log.cpp)
target_include_directories(fg_unit_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/app
    ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(fg_unit_tests PRIVATE garlyfg_core)
# "unit": the fast cases (seconds); "unit_gpu": the D3D11 / game3d cases (minutes). ctest -L fast runs only the
# quick tests of the whole suite.
add_test(NAME unit COMMAND fg_unit_tests --exclude "d3d11:,game3d:")
add_test(NAME unit_gpu COMMAND fg_unit_tests --filter "d3d11:,game3d:")
set_tests_properties(unit PROPERTIES LABELS fast)
set_tests_properties(unit_gpu PROPERTIES LABELS slow)
