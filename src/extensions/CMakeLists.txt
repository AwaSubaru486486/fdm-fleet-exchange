find_package(Qt6 6.12 REQUIRED COMPONENTS Core)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(fdm_extensions STATIC
    analysis.h
    analysis.cpp
    refill.cpp
    extension_provider.cpp
)
target_link_libraries(fdm_extensions PUBLIC fdm_common_qt)

if(FDM_BUILD_TESTS)
    add_subdirectory("${PROJECT_SOURCE_DIR}/tests/extensions" "${CMAKE_CURRENT_BINARY_DIR}/tests")
endif()
