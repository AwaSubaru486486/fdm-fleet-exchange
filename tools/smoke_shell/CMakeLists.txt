cmake_minimum_required(VERSION 3.22)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick Quick3D Sql Widgets)

qt_add_executable(fdm_smoke_shell
    main.cpp
)

qt_add_qml_module(fdm_smoke_shell
    URI FdmFleet.Smoke
    RESOURCE_PREFIX "/"
    VERSION 1.0
    QML_FILES
        Main3D.qml
        MainSafe2D.qml
    RESOURCES
        assets/meshes/base_mesh.mesh
        assets/meshes/left_gantry_mesh.mesh
        assets/meshes/extruder_mesh.mesh
)

target_link_libraries(fdm_smoke_shell
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::Sql
        Qt6::Widgets
)

set_target_properties(fdm_smoke_shell PROPERTIES
    CXX_EXTENSIONS OFF
)

if(FDM_BUILD_TESTS)
    add_test(NAME fdm_smoke_shell_selftest
        COMMAND fdm_smoke_shell --self-test --safe-2d --simulate-no-tray
                --db-path "${CMAKE_CURRENT_BINARY_DIR}/smoke-safe.sqlite")
    set_tests_properties(fdm_smoke_shell_selftest PROPERTIES TIMEOUT 20)
endif()
