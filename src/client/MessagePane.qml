import QtQuick
import "FleetUi"
Rectangle {
    id: pane
    property string status:""
    property string error:""
    property bool empty:false
    property string label:"暂无数据"
    signal retry()
    anchors.fill:parent
    z:7
    color:Theme.surface
    opacity:status==="Error"||status==="Loading"||empty?1:0
    visible:opacity>0
    enabled:visible
    Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:135}}
    MouseArea {anchors.fill:parent}
    Column {
        anchors.centerIn:parent; spacing:12
        Icon {anchors.horizontalCenter:parent.horizontalCenter;size:26;name:pane.status==="Error"?"link-off":pane.status==="Loading"?"refresh":"database";color:pane.status==="Error"?Theme.fault:Theme.ink3}
        Type {anchors.horizontalCenter:parent.horizontalCenter;text:pane.status==="Error"?"查询失败":pane.status==="Loading"?"正在加载":pane.label;px:16;medium:true}
        Type {anchors.horizontalCenter:parent.horizontalCenter;width:Math.min(390,pane.width-16);horizontalAlignment:Text.AlignHCenter;color:Theme.ink2;visible:pane.status==="Error";text:pane.error}
        Tool {visible:pane.status==="Error";anchors.horizontalCenter:parent.horizontalCenter;text:"重新查询";outline:true;onClicked:pane.retry()}
    }
}
