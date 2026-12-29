find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Widgets PrintSupport)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(fdm_client STATIC
    fleet_window_frame.cpp
    client_options.cpp
    client_models.h
    inbox.cpp
    device_model.cpp
    record_models.cpp
    query_worker.cpp
    exports.cpp
    extension_report.cpp
    action_worker.cpp
    console_bridge.cpp
    operator_actions.cpp
    shift_print.cpp
    bridge_queries.cpp
    lifecycle.cpp
)
target_include_directories(fdm_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fdm_client PUBLIC
    fdm_common_qt Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Widgets
    PRIVATE Qt6::PrintSupport
)

configure_file("${PROJECT_SOURCE_DIR}/config/default_fleet.example.json"
               config/default_fleet.example.json COPYONLY)

# GLSL, geometry and baked light belong exclusively to the on-demand module.
file(GLOB_RECURSE FLEET_UI_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.qml" "${CMAKE_CURRENT_SOURCE_DIR}/*.js"
    "${CMAKE_CURRENT_SOURCE_DIR}/FleetUi/qmldir"
    "${CMAKE_CURRENT_SOURCE_DIR}/FleetUi/fonts/*")
if(WIN32)
    enable_language(RC)
endif()
function(fdm_console_resources target)
    if(WIN32)
        target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/src/client/fleet.rc")
    endif()
    qt_add_resources(${target} "fleet_icon" PREFIX "/console"
        BASE "${PROJECT_SOURCE_DIR}/src/client" FILES "${PROJECT_SOURCE_DIR}/src/client/fleet.ico")
    qt_add_resources(${target} "console" PREFIX "/console"
        BASE "${PROJECT_SOURCE_DIR}/src/client" FILES ${FLEET_UI_FILES})
    target_link_libraries(${target} PRIVATE Qt6::QuickControls2)
endfunction()

function(fdm_preview_resources target)
    qt_add_resources(${target} "sandbox_data" PREFIX "/console"
        BASE "${PROJECT_SOURCE_DIR}/tests/client" FILES "${PROJECT_SOURCE_DIR}/tests/client/preview.json")
    qt_add_resources(${target} "stage_preview" PREFIX "/stage"
        BASE "${PROJECT_SOURCE_DIR}/src/client/FleetStage3D/assets"
        FILES "${PROJECT_SOURCE_DIR}/src/client/FleetStage3D/assets/preview.json")
endfunction()

if(TARGET fdm_server AND TARGET fdm_data)
    find_package(Qt6 6.12 REQUIRED COMPONENTS OpenGL ShaderTools)
    add_library(fleetstage3d MODULE
        FleetStage3D/stage_plugin.cpp FleetStage3D/stage_frame.h
        FleetStage3D/hall_renderer.cpp FleetStage3D/dial_renderer.cpp)
    target_link_libraries(fleetstage3d PRIVATE Qt6::OpenGL Qt6::Quick Qt6::Qml)
    target_compile_features(fleetstage3d PRIVATE cxx_std_20)
    set(plugin_dir "${CMAKE_CURRENT_BINARY_DIR}/qml/FleetStage3D")
    set_target_properties(fleetstage3d PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY "${plugin_dir}"
                          RUNTIME_OUTPUT_DIRECTORY "${plugin_dir}")
    configure_file(FleetStage3D/qmldir "${plugin_dir}/qmldir" COPYONLY)
    file(GLOB_RECURSE FLEET_ASSETS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/FleetStage3D/assets/*")
    list(FILTER FLEET_ASSETS EXCLUDE REGEX "(^|/)preview\\.json$")
    qt_add_resources(fleetstage3d "stage" PREFIX "/stage"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/FleetStage3D/assets" FILES ${FLEET_ASSETS})
    qt_add_shaders(fleetstage3d "fleet_glass"
        PREFIX "/console" BASE "${CMAKE_CURRENT_SOURCE_DIR}/FleetStage3D"
        FILES "FleetStage3D/glass.frag" "FleetStage3D/frost.frag")
    add_executable(fdm_console main.cpp test_arguments.cpp self_test.cpp self_test_job.cpp)
    add_dependencies(fdm_console fleetstage3d)
    fdm_console_resources(fdm_console)
    target_link_libraries(fdm_console PRIVATE fdm_client fdm_server fdm_data)
    if(TARGET fdm_extensions)
        target_link_libraries(fdm_console PRIVATE fdm_extensions)
        target_compile_definitions(fdm_console PRIVATE FDM_HAS_EXTENSIONS=1)
    endif()
endif()

if(FDM_BUILD_TESTS)
    add_subdirectory(${PROJECT_SOURCE_DIR}/tests/client ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()
