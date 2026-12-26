import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick3D

ApplicationWindow {
    id: root
    objectName: "SmokeRoot"
    width: 1000
    height: 680
    visible: true
    title: "FDM-Fleet 01-A 3D 冒烟"

    property bool quick3dImported: true
    property bool safe2dReady: false
    property bool shapeReady: true
    function hasVolume(bounds) {
        return bounds.maximum.x > bounds.minimum.x
            && bounds.maximum.y > bounds.minimum.y
            && bounds.maximum.z > bounds.minimum.z
    }
    readonly property bool modelReady: hasVolume(printer.bounds)
        && hasVolume(gantry.bounds) && hasVolume(extruder.bounds)
    property bool show3D: true
    property real yaw: 0

    onClosing: function(close) {
        if (controller.handleCloseRequest())
            close.accepted = false
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Label { text: "FDM-Fleet 01-A · 3D 优先"; font.bold: true }
            Label {
                text: controller.statusText
                color: "#166534"
                Layout.fillWidth: true
            }
            Button { text: "2D 图表"; onClicked: root.show3D = false }
            Button { text: "SQLite"; onClicked: controller.runSqliteProbe(controller.defaultDbPath) }
            Button { text: "托盘"; onClicked: controller.requestMinimizeToTray() }
            Button { text: "退出"; onClicked: controller.quitApplication() }
        }
    }

    View3D {
        anchors.fill: parent
        visible: root.show3D
        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: "#172033"
        }
        camera: PerspectiveCamera {
            position: Qt.vector3d(5.1, 4.35, 8.8)
            eulerRotation: Qt.vector3d(-15, 30, 0)
            clipNear: 0.1
            clipFar: 1000
            fieldOfView: 42
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-40, 35, 0)
            brightness: 1.1
            ambientColor: "#888888"
        }
        DirectionalLight { eulerRotation: Qt.vector3d(-15, -70, 0); brightness: 0.5 }
        Node {
            eulerRotation: Qt.vector3d(0, root.yaw, 0)
            Model {
                id: printer
                objectName: "SmokePrinterModel"
                source: controller.testMissingMesh
                    ? "qrc:/FdmFleet/Smoke/assets/meshes/missing.mesh"
                    : "qrc:/FdmFleet/Smoke/assets/meshes/base_mesh.mesh"
                materials: PrincipledMaterial { baseColor: "#45b7d1"; cullMode: Material.NoCulling }
            }
            Model {
                id: gantry
                source: "qrc:/FdmFleet/Smoke/assets/meshes/left_gantry_mesh.mesh"
                materials: PrincipledMaterial { baseColor: "#60a5fa"; cullMode: Material.NoCulling }
            }
            Model {
                id: extruder
                source: "qrc:/FdmFleet/Smoke/assets/meshes/extruder_mesh.mesh"
                materials: PrincipledMaterial { baseColor: "#fbbf24"; cullMode: Material.NoCulling }
            }
        }
        MouseArea {
            anchors.fill: parent
            property real lastX
            onPressed: lastX = mouse.x
            onPositionChanged: {
                if (pressed) {
                    root.yaw += (mouse.x - lastX) * 0.5
                    lastX = mouse.x
                }
            }
        }
        Label {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.margins: 18
            text: "拖拽画面旋转离线低模"
            color: "white"
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: !root.show3D
        color: "#111827"
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 24
            Label { text: "2D 监测面板"; color: "white"; font.pixelSize: 24 }
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: "#1f2937"
                    Shape {
                        id: temperatureShape
                        objectName: "TemperatureShape"
                        anchors.fill: parent
                        anchors.margins: 20
                        ShapePath {
                            strokeColor: "#22d3ee"
                            strokeWidth: 4
                            fillColor: "transparent"
                            PathPolyline {
                                path: [
                                    Qt.point(0, 220), Qt.point(60, 180),
                                    Qt.point(120, 190), Qt.point(180, 120),
                                    Qt.point(240, 145), Qt.point(300, 70),
                                    Qt.point(360, 100), Qt.point(430, 40)
                                ]
                            }
                        }
                    }
                }
                Rectangle {
                    id: bars
                    objectName: "ZoneBars"
                    Layout.preferredWidth: 300
                    Layout.fillHeight: true
                    color: "#1f2937"
                    Row {
                        anchors.centerIn: parent
                        spacing: 12
                        Repeater {
                            model: [3, 7, 5, 9]
                            delegate: Rectangle {
                                width: 40
                                height: modelData * 24
                                color: ["#60a5fa", "#34d399", "#fbbf24", "#f472b6"][index]
                                anchors.bottom: parent.bottom
                            }
                        }
                    }
                }
            }
            Button { text: "返回 3D"; onClicked: root.show3D = true }
        }
    }
}
