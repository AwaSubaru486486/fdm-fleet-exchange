import QtQuick
import QtQuick.Controls
import "FleetUi"

Slider {
    id:slider
    hoverEnabled:true
    implicitWidth:186; implicitHeight:30
    leftPadding:3;rightPadding:3
    background:Rectangle {
        height:4;radius:2
        x:slider.leftPadding; width:slider.availableWidth;y:Math.round((slider.height-height)/2)
        color:Theme.controlEdge
        Rectangle {
            height:parent.height;radius:2
            width:Math.max(0,slider.position*parent.width)
            anchors.left:slider.mirrored?undefined:parent.left
            anchors.right:slider.mirrored?parent.right:undefined
            color:slider.enabled?Theme.ink3:Theme.ink4
        }
    }
    handle: Rectangle {
        implicitWidth:15;implicitHeight:15;radius:8
        x:slider.leftPadding+slider.visualPosition*(slider.availableWidth-width)
        y:(slider.height-height)/2
        color:slider.pressed?Theme.accent:slider.enabled?Theme.ink1:Theme.ink4
        border.color:slider.visualFocus?Theme.accent:Theme.controlEdge
        scale:slider.pressed?1.16:slider.hovered?1.08:1
        Behavior on scale {enabled:Theme.animated;NumberAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
        Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
    }
}
