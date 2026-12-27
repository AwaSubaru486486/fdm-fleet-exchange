find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(fdm_simulator_core STATIC
    device.cpp
    fleet.cpp
    telemetry_outbox.cpp
    channel.cpp
    simulator.cpp
    test_control.cpp
)
target_compile_features(fdm_simulator_core PUBLIC cxx_std_20)
target_include_directories(fdm_simulator_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fdm_simulator_core PUBLIC fdm_common_qt Qt6::Core Qt6::Network)

add_executable(fdm_simulator main.cpp)
target_link_libraries(fdm_simulator PRIVATE fdm_simulator_core)

if(FDM_BUILD_TESTS)
    add_subdirectory("${PROJECT_SOURCE_DIR}/tests/simulator" "${CMAKE_CURRENT_BINARY_DIR}/tests")
endif()
