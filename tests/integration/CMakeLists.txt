find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network Sql Test)

configure_file("${PROJECT_SOURCE_DIR}/config/default_fleet.example.json" fleet.json COPYONLY)
add_executable(fdm_integration_tests
    main.cpp
    round_trip.cpp
    motion.cpp
    statistics.cpp
    alarms.cpp
    control.cpp
    wire.cpp
    links.cpp
    backfill.cpp
    storage.cpp
    binding.cpp
    terminals.cpp
    coverage.cpp
    commands.cpp
    recovery.cpp
    exclusive.cpp
    confirmed_exit.cpp
    wire_time.cpp
    first_beat.cpp
)
target_compile_definitions(fdm_integration_tests PRIVATE FDM_SIMULATOR_EXE="$<TARGET_FILE:fdm_simulator>")
target_link_libraries(fdm_integration_tests PRIVATE fdm_integration_support Qt6::Test)
add_dependencies(fdm_integration_tests fdm_simulator)

add_test(NAME fdm_integration_wave1 COMMAND fdm_integration_tests)
# 由 28 增至 34 个串行宿主，按用例数扩展整套时限。单例仍由 main.cpp 限制为 60 s。
set_tests_properties(fdm_integration_wave1 PROPERTIES TIMEOUT 750)
