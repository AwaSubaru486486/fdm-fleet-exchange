import QtQuick
import "FleetUi"
Item {
    id:p
    required property var app
    readonly property real leftInset:0
    readonly property real rightInset:0
    function failed() { stage.active=false;app.toast("三维表盘不可用") }
    Loader {
        id:stage
        anchors.fill:parent
        asynchronous:true
        Component.onCompleted: if(p.app.live3d&&!p.app.safeMode)
            setSource("FleetUi3D/Hall.qml",{app:p.app,host:p,standalone:true})
    }
    Column {
        anchors.centerIn:parent;spacing:14
        visible:stage.status!==Loader.Ready
        Icon {anchors.horizontalCenter:parent.horizontalCenter;name:"cube";size:26}
        Type {text:stage.status===Loader.Loading?"正在加载表盘":p.app.safeMode?"安全平面模式已关闭三维表盘":"三维表盘不可用";px:16}
        Tool {text:"查看车间热力";anchors.horizontalCenter:parent.horizontalCenter;outline:true;onClicked:p.app.openModule(0)}
    }
}
