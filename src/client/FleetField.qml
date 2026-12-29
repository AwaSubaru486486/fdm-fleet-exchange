import QtQuick
import QtQuick.Controls
import "FleetUi"
TextField {
    id: field
    implicitHeight: 32
    hoverEnabled:true
    verticalAlignment:TextInput.AlignVCenter
    leftPadding:10; rightPadding:10
    color:enabled?Theme.ink1:Theme.ink3
    selectionColor:Theme.accent; selectedTextColor:Theme.inkOnAccent
    placeholderTextColor:Theme.ink3
    font.family:Theme.family; font.pixelSize:Theme.sizeM
    font.features:({tnum:1})
    font.hintingPreference:Font.PreferVerticalHinting
    background:Rectangle {
        radius:Theme.corner
        color:Theme.sunk
        border.color:field.activeFocus?Theme.alpha(Theme.accent,.84):field.hovered?Theme.ink4:Theme.controlEdge
        Behavior on border.color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
    }
}
