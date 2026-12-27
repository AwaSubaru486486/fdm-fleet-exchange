find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network)

add_library(fdm_server STATIC
    controller.cpp
    service.cpp
    channels.cpp
    commands.cpp
    alarms.cpp
    runtime.cpp
    process_guard.cpp
)
target_link_libraries(fdm_server PUBLIC fdm_common_qt Qt6::Core Qt6::Network)

if(FDM_BUILD_TESTS)
    add_subdirectory("${PROJECT_SOURCE_DIR}/tests/server" "${CMAKE_CURRENT_BINARY_DIR}/tests")
endif()
