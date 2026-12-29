find_package(Qt6 6.12 REQUIRED COMPONENTS Test OpenGL)
add_executable(fdm_gl_probe EXCLUDE_FROM_ALL test_stage_probe.cpp)
target_link_libraries(fdm_gl_probe PRIVATE Qt6::OpenGL Qt6::Quick)
target_include_directories(fdm_gl_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/client")

add_executable(fdm_client_unit test_client.cpp fakes.cpp)
target_link_libraries(fdm_client_unit PRIVATE fdm_client Qt6::Test)
add_test(NAME fdm_client_unit COMMAND fdm_client_unit)
set_tests_properties(fdm_client_unit PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")

add_executable(fdm_client_interactions test_interactions.cpp fakes.cpp)
target_link_libraries(fdm_client_interactions PRIVATE fdm_client Qt6::Test)
fdm_console_resources(fdm_client_interactions)
add_test(NAME fdm_client_interactions COMMAND fdm_client_interactions)
# QWindow::raise() in the tray test needs the native window system.
if(WIN32)
    set(interaction_platform windows)
else()
    set(interaction_platform offscreen)
endif()
set_tests_properties(fdm_client_interactions PROPERTIES TIMEOUT 45
    ENVIRONMENT "QT_QPA_PLATFORM=${interaction_platform};QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software;QT_FORCE_STDERR_LOGGING=1")

# Supplemental real 04 check. The standalone CTest target remains mock-only.
if(TARGET fdm_data)
    add_executable(fdm_client_history_check history_check.cpp fakes.cpp)
    target_link_libraries(fdm_client_history_check PRIVATE fdm_client fdm_data Qt6::Test)
    add_test(NAME fdm_client_history_check COMMAND fdm_client_history_check)
endif()

add_executable(fdm_ui_check test_ui.cpp)
target_link_libraries(fdm_ui_check PRIVATE fdm_client Qt6::Test)
fdm_console_resources(fdm_ui_check)
fdm_preview_resources(fdm_ui_check)
add_test(NAME fdm_ui_check COMMAND fdm_ui_check)
set_tests_properties(fdm_ui_check PROPERTIES TIMEOUT 55
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_FORCE_STDERR_LOGGING=1")

# Standalone distribution uses the same UI and bridge, with empty factories.
# Keep all sandbox-specific entry points outside the production executable.
if(TARGET fleetstage3d)
    # Opt-in GPU regression. It requires a physical OpenGL 3.3 context, while
    # the regular 05 suite must also run with the software scene graph.
    set(stage_source "${PROJECT_SOURCE_DIR}/src/client/FleetStage3D")
    add_executable(fdm_dial_reflection EXCLUDE_FROM_ALL
        test_dial_reflection.cpp "${stage_source}/dial_renderer.cpp")
    target_include_directories(fdm_dial_reflection PRIVATE "${stage_source}")
    target_link_libraries(fdm_dial_reflection PRIVATE Qt6::Gui Qt6::OpenGL)
    target_compile_features(fdm_dial_reflection PRIVATE cxx_std_20)
    file(GLOB dial_assets CONFIGURE_DEPENDS "${stage_source}/assets/dial/*")
    qt_add_resources(fdm_dial_reflection "dial_assets" PREFIX "/stage"
        BASE "${stage_source}/assets" FILES ${dial_assets})
    qt_add_resources(fdm_dial_reflection "dial_font" PREFIX "/console"
        BASE "${PROJECT_SOURCE_DIR}/src/client" FILES "${PROJECT_SOURCE_DIR}/src/client/FleetUi/fonts/FleetLatin.ttf")
    add_dependencies(fdm_ui_check fleetstage3d)
    qt_add_executable(fdm_ui_preview WIN32 preview_main.cpp)
    target_link_libraries(fdm_ui_preview PRIVATE fdm_client)
    add_dependencies(fdm_ui_preview fleetstage3d)
    set_target_properties(fdm_ui_preview PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/..")
    fdm_console_resources(fdm_ui_preview)
    fdm_preview_resources(fdm_ui_preview)
endif()
