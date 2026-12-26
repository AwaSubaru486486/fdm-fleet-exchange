import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: root
    objectName: "SmokeRoot"
    width: 1000
    height: 680
    visible: true
    title: "FDM-Fleet 01-A --safe-2d"

    property bool quick3dImported: false
    property bool safe2dReady: true
    property bool shapeReady: true
    property bool modelReady: false

    onClosing: function(close) {
        if (controller.handleCloseRequest())
            close.accepted = false
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Label { text: "FDM-Fleet 01-A · 软件渲染 2D"; font.bold: true }
            Label {
                text: controller.statusText
                color: "#166534"
                Layout.fillWidth: true
            }
            Button { text: "SQLite"; onClicked: controller.runSqliteProbe(controller.defaultDbPath) }
            Button { text: "托盘"; onClicked: controller.requestMinimizeToTray() }
            Button { text: "退出"; onClicked: controller.quitApplication() }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 16
        Label { text: "安全 2D 面板"; font.pixelSize: 24 }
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
                        strokeColor: "#fbbf24"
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
    }
}
