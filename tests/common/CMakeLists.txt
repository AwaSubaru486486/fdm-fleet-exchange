cmake_minimum_required(VERSION 3.22)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Test)

add_executable(fdm_common_tests
    test_common.cpp
)

target_compile_features(fdm_common_tests PRIVATE cxx_std_20)
target_compile_definitions(fdm_common_tests PRIVATE
    FDM_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(fdm_common_tests
    PRIVATE
        fdm_common_qt
        Qt6::Core
        Qt6::Test
)

add_test(NAME fdm_common_contracts COMMAND fdm_common_tests)
