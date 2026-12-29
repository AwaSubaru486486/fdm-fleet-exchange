import QtQuick
import QtQuick.Controls
import "FleetUi"
CheckBox {
    id: box
    hoverEnabled:true
    padding:0; spacing:9
    implicitHeight:30
    indicator: Rectangle {
        implicitWidth:17;implicitHeight:17;radius:4.5
        anchors.verticalCenter:parent.verticalCenter
        color:box.checked?Theme.accent:box.hovered?Theme.cell2:Theme.sunk
        border.color:box.visualFocus||box.checked?Theme.accent:box.hovered?Theme.ink3:Theme.mix(Theme.line2,Theme.ink4,.7)
        scale:box.down?.94:1
        Behavior on scale {enabled:Theme.animated;NumberAnimation{duration:Theme.duration1}}
        Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
        Icon {name:"check";size:13;anchors.centerIn:parent;color:Theme.inkOnAccent;opacity:box.checked?1:0
            Behavior on opacity{enabled:Theme.animated;NumberAnimation{duration:Theme.duration1}}}
    }
    contentItem: Type {
        text:box.text;leftPadding:box.indicator.width+box.spacing
        color:box.enabled?Theme.ink1:Theme.ink3
    }
}
