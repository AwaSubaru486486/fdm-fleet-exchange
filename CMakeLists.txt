cmake_minimum_required(VERSION 3.22)

project(fdm_fleet LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:CXX>:-finput-charset=UTF-8>"
        "$<$<COMPILE_LANGUAGE:CXX>:-fexec-charset=UTF-8>"
    )
elseif(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

option(FDM_BUILD_COMMON "Build the shared public contract" ON)
option(FDM_BUILD_SMOKE_SHELL "Build the 01-A smoke shell" OFF)
option(FDM_BUILD_SIMULATOR "Build the device simulator" OFF)
option(FDM_BUILD_SERVER "Build the control service" OFF)
option(FDM_BUILD_DATA "Build the data and analytics service" OFF)
option(FDM_BUILD_CLIENT "Build the visualization client" OFF)
option(FDM_BUILD_EXTENSIONS "Build optional extensions" OFF)
option(FDM_BUILD_INTEGRATION "Build integration and delivery tools" OFF)
option(FDM_BUILD_TESTS "Build contract and unit tests" ON)
option(FDM_REQUIRE_CONSOLE_APP "Require complete fdm_console executable" OFF)

if(NOT FDM_BUILD_COMMON AND (FDM_BUILD_SIMULATOR OR FDM_BUILD_SERVER OR
   FDM_BUILD_DATA OR FDM_BUILD_CLIENT OR FDM_BUILD_EXTENSIONS OR FDM_BUILD_INTEGRATION))
    message(FATAL_ERROR "Business components require FDM_BUILD_COMMON=ON.")
endif()

function(fdm_add_enabled_component option_name relative_directory)
    if(${option_name})
        set(component_cmake
            "${CMAKE_CURRENT_SOURCE_DIR}/${relative_directory}/CMakeLists.txt")
        if(NOT EXISTS "${component_cmake}")
            message(FATAL_ERROR
                "${option_name}=ON requires ${relative_directory}/CMakeLists.txt. "
                "The component is not available in this checkout.")
        endif()
        add_subdirectory("${relative_directory}")
    endif()
endfunction()

if(FDM_BUILD_TESTS)
    enable_testing()
endif()

fdm_add_enabled_component(FDM_BUILD_COMMON src/common)
fdm_add_enabled_component(FDM_BUILD_SMOKE_SHELL tools/smoke_shell)
fdm_add_enabled_component(FDM_BUILD_SIMULATOR src/simulator)
fdm_add_enabled_component(FDM_BUILD_SERVER src/server)
fdm_add_enabled_component(FDM_BUILD_DATA src/data)
fdm_add_enabled_component(FDM_BUILD_EXTENSIONS src/extensions)
fdm_add_enabled_component(FDM_BUILD_CLIENT src/client)
fdm_add_enabled_component(FDM_BUILD_INTEGRATION src/integration)

if(FDM_REQUIRE_CONSOLE_APP)
    if(NOT FDM_BUILD_SERVER OR NOT FDM_BUILD_DATA OR NOT FDM_BUILD_CLIENT
       OR NOT TARGET fdm_console)
        message(FATAL_ERROR "FDM_REQUIRE_CONSOLE_APP=ON requires SERVER, DATA, CLIENT and target fdm_console.")
    endif()
    get_target_property(console_type fdm_console TYPE)
    if(NOT console_type STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "fdm_console must be an executable.")
    endif()
endif()

if(FDM_BUILD_COMMON AND FDM_BUILD_TESTS)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/common/CMakeLists.txt")
        message(FATAL_ERROR "FDM_BUILD_TESTS=ON with FDM_BUILD_COMMON=ON requires tests/common/CMakeLists.txt.")
    endif()
    add_subdirectory(tests/common)
endif()
