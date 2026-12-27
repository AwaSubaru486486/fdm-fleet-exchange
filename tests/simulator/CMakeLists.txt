find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network Test)

configure_file("${PROJECT_SOURCE_DIR}/config/default_fleet.example.json" fleet.json COPYONLY)
add_executable(fdm_simulator_tests
    test_simulator.h
    test_fleet.cpp
    test_process.cpp
    loopback.cpp
)
target_compile_features(fdm_simulator_tests PRIVATE cxx_std_20)
target_compile_definitions(fdm_simulator_tests PRIVATE
    FDM_SIMULATOR_EXE="$<TARGET_FILE:fdm_simulator>"
)
target_link_libraries(fdm_simulator_tests PRIVATE
    fdm_simulator_core Qt6::Core Qt6::Network Qt6::Test
)
add_dependencies(fdm_simulator_tests fdm_simulator)

add_test(NAME fdm_simulator_unit COMMAND fdm_simulator_tests)
set_tests_properties(fdm_simulator_unit PROPERTIES TIMEOUT 90)
