find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network Sql Test)

add_executable(fdm_server_tests
    test_server.cpp
    test_alarms.cpp
    test_commands.cpp
    test_runtime.cpp
    test_restore.cpp
    test_telemetry.cpp
    harness.cpp
)
target_include_directories(fdm_server_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/server")
target_link_libraries(fdm_server_tests PRIVATE fdm_server Qt6::Core Qt6::Network Qt6::Sql Qt6::Test)
add_test(NAME fdm_server_unit COMMAND fdm_server_tests)
