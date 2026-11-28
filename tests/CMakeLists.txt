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
add_test(NAME unit COMMAND fg_unit_tests)
