import QtQuick
import QtQuick.Controls
import "FleetUi"

Switch {
    id: control
    hoverEnabled:true
    padding:0; implicitWidth:46;implicitHeight:34
    indicator:Rectangle {
        implicitWidth:38;implicitHeight:21;radius:height/2
        anchors.centerIn:parent
        color:control.checked?Theme.accent:control.hovered?Theme.cell2:Theme.line2
        border.color:control.visualFocus?Theme.accent:control.checked?"transparent":Theme.controlEdge
        Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration2}}
        Rectangle {
            width:control.down?18:15;height:15;radius:8
            x:3+control.visualPosition*(parent.width-width-6);y:3
            color:control.checked?"#fffaf5":Theme.ink2
            Behavior on width {enabled:Theme.animated;NumberAnimation{duration:Theme.duration1}}
            Behavior on x {enabled:Theme.animated&&!control.down;NumberAnimation{duration:Theme.duration2;easing.type:Easing.OutCubic}}
        }
    }
    contentItem:Item {}
}
