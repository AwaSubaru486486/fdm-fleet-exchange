import QtQuick
import QtQuick.Controls
import "FleetUi"

Menu {
    padding:5; margins:6
    background:FleetSurface {implicitWidth:188;implicitHeight:32}
    enter:Transition { NumberAnimation {property:"opacity";from:0;to:1;duration:Theme.animated?Theme.duration2:0;easing.type:Easing.OutCubic} }
    exit:Transition { NumberAnimation {property:"opacity";to:0;duration:Theme.animated?Theme.duration1:0} }
}
