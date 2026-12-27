find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql)

# Keep warning checks local to fdm_data and its test subdirectory.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(fdm_data STATIC
    repository.cpp
    storage.h
    database.cpp
    row.cpp
    records.cpp
    telemetry.cpp
    statistics.cpp
)

target_link_libraries(fdm_data PUBLIC fdm_common_qt Qt6::Core Qt6::Sql)

if(FDM_BUILD_TESTS)
    add_subdirectory("${PROJECT_SOURCE_DIR}/tests/data" "${CMAKE_CURRENT_BINARY_DIR}/tests")
endif()
