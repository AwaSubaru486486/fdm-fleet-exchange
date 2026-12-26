cmake_minimum_required(VERSION 3.22)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core)

add_library(fdm_common STATIC
    crc32.cpp
    codec.cpp
    contract_state.cpp
    models.cpp
)

target_include_directories(fdm_common
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(fdm_common PUBLIC cxx_std_20)

add_library(fdm_common_qt STATIC
    command_digest.cpp
    config_loader.cpp
)

target_include_directories(fdm_common_qt
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(fdm_common_qt
    PUBLIC
        fdm_common
        Qt6::Core
)
