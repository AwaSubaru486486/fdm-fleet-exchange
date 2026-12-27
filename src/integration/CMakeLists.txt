find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network Sql)

if(FDM_BUILD_TESTS)
    if(NOT TARGET fdm_simulator OR NOT TARGET fdm_server OR NOT TARGET fdm_data)
        message(FATAL_ERROR "Wave 1 tests require SIMULATOR, SERVER and DATA.")
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(-Wall -Wextra -Wpedantic)
    endif()
    add_library(fdm_integration_support STATIC session.cpp process.cpp)
    target_include_directories(fdm_integration_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(fdm_integration_support PUBLIC
        fdm_common_qt fdm_server fdm_data Qt6::Core Qt6::Network Qt6::Sql
    )
    add_subdirectory("${PROJECT_SOURCE_DIR}/tests/integration" "${CMAKE_CURRENT_BINARY_DIR}/tests")
endif()
