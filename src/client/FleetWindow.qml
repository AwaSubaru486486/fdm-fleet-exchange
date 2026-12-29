import QtQuick
import QtQuick.Controls
import "FleetUi"

ApplicationWindow {
    id: win
    required property bool safeMode
    // Install the native frame and GL error handler before the first show().
    visible: safeMode && !expanded
    readonly property bool expanded:Qt.platform.os==="windows" && Qt.platform.pluginName==="windows"
    property QtObject frameController: null
    readonly property bool maximized: visibility === Window.Maximized
    flags: Qt.Window
    title:"FDM-Fleet"
    color: Theme.surface
    width: Math.min(1600, Screen.desktopAvailableWidth || 1600)
    height: Math.min(900+(expanded?30:0), (Screen.desktopAvailableHeight || 948) - (expanded?12:48))
    minimumWidth: 960
    minimumHeight: 560
    font.family: Theme.family
    font.pixelSize: 14
    // Only fallback control roles need a window palette. Replacing the system
    // scheme or propagating a QPalette on each animation frame stalls the UI.
    palette.window: Theme.dark ? "#181817" : "#F4F2EE"
    palette.base: Theme.dark ? "#131312" : "#EAE7E1"
    palette.text: Theme.dark ? "#ECEBE6" : "#1D1A16"
    palette.button: Theme.dark ? "#222220" : "#FFFFFF"
    palette.buttonText: Theme.dark ? "#ECEBE6" : "#1D1A16"
    palette.windowText: Theme.dark ? "#ECEBE6" : "#1D1A16"
    palette.highlight: Theme.dark ? "#F0764D" : "#B24B1B"
    palette.highlightedText: Theme.dark ? "#191916" : "#FFFFFF"
    // Reserve the same caption height as the platform. Only the button row
    // belongs to the client area for pointer input; Windows owns the rest.
    header: Rectangle {
        // A modal settings sheet must not cover the window manager controls.
        z: (Overlay.overlay?.z ?? 0) + 1
        color: Theme.surface
        visible: win.frameController !== null && win.visibility !== Window.FullScreen
        height: visible ? 31 : 0
        Row {
            id: controls
            objectName: "captionControls"
            anchors.right: parent.right
            height: parent.height
            Repeater {
                model: win.expanded ? 3 : 0
                delegate: AbstractButton {
                    id: control
                    required property int index
                    objectName: ["windowMinimize", "windowMaximize", "windowClose"][index]
                    Accessible.name: [qsTr("最小化"), win.maximized ? qsTr("还原") : qsTr("最大化"), qsTr("关闭")][index]
                    width: 46
                    height: controls.height
                    hoverEnabled: true
                    focusPolicy: Qt.NoFocus
                    background: Item {
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 2
                            radius: 5
                            color: control.index === 2 ? Theme.faultFill : Theme.ink1
                            opacity: control.index === 2 ? (control.down ? .82 : control.hovered ? 1 : 0)
                                         : control.down ? .14 : control.hovered ? .085 : 0
                            Behavior on opacity {
                                enabled: Theme.motionActive
                                NumberAnimation { duration: 75; easing.type: Easing.OutCubic }
                            }
                        }
                    }
                    contentItem: Text {
                        text: ["\ue921", win.maximized ? "\ue923" : "\ue922", "\ue8bb"][control.index]
                        font.family: "Segoe MDL2 Assets"
                        font.pixelSize: 10
                        renderType: Text.NativeRendering
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: control.index === 2 && control.hovered ? "white" : Theme.ink1
                    }
                    onClicked: {
                        if (index === 2) win.close()
                        else if (index === 0) win.frameController.minimize()
                        else win.frameController.toggleMaximized()
                    }
                }
            }
        }
    }
    ConsolePanel {
        id: root
        objectName: "consolePanel"
        anchors.fill: parent
        safeMode: win.safeMode
        activeView: win.visibility !== Window.Minimized && win.visible
    }
}
