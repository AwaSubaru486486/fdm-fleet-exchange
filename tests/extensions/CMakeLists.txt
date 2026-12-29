find_package(Qt6 6.12 REQUIRED COMPONENTS Test)

add_executable(fdm_extensions_tests test_extensions.cpp)
target_link_libraries(fdm_extensions_tests PRIVATE fdm_extensions Qt6::Test)
add_test(NAME fdm_extensions_unit COMMAND fdm_extensions_tests)
set_tests_properties(fdm_extensions_unit PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")

if(TARGET fdm_data)
    add_executable(fdm_extensions_wal_tests test_wal.cpp)
    target_link_libraries(fdm_extensions_wal_tests PRIVATE fdm_extensions fdm_data Qt6::Test)
    add_test(NAME fdm_extensions_wal COMMAND fdm_extensions_wal_tests)
    set_tests_properties(fdm_extensions_wal PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endif()
