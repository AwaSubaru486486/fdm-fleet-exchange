find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql Test)

add_executable(fdm_data_tests test_data.cpp)
target_link_libraries(fdm_data_tests PRIVATE fdm_data Qt6::Core Qt6::Sql Qt6::Test)

add_test(NAME fdm_data_unit COMMAND fdm_data_tests)
# Keep Qt Test diagnostics visible in CTest's redirected Windows output.
set_tests_properties(fdm_data_unit PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
