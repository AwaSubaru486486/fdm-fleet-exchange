import QtQuick
import QtQuick.Controls
import "FleetUi"
SpinBox {
    id: spin
    implicitWidth:142; implicitHeight:32
    leftPadding:33; rightPadding:33; topPadding:2; bottomPadding:2
    hoverEnabled:true
    font.family:Theme.family; font.pixelSize:Theme.sizeM
    font.features:({tnum:1})
    opacity:enabled?1:.6
    background:Rectangle {
        color:Theme.sunk;radius:Theme.corner
        border.color:spin.activeFocus?Theme.alpha(Theme.accent,.84):Theme.controlEdge
    }
    component Step: Rectangle {
        required property bool plus
        implicitWidth:29;implicitHeight:spin.height-6
        x:plus?spin.width-width-3:3;y:3;radius:4
        readonly property bool pressed:plus?spin.up.pressed:spin.down.pressed
        readonly property bool hot:plus?spin.up.hovered:spin.down.hovered
        color:pressed?Theme.line2:hot?Theme.cell2:Theme.raised
        Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
        Type {anchors.fill:parent;horizontalAlignment:Text.AlignHCenter;px:18;text:parent.plus?"+":"−";color:parent.enabled?Theme.ink1:Theme.ink4}
    }
    down.indicator: Step{plus:false}
    up.indicator: Step{plus:true}
    contentItem: TextInput {
        text:spin.displayText; font:spin.font; color:Theme.ink1
        selectionColor:Theme.accent; selectedTextColor:Theme.inkOnAccent
        horizontalAlignment:TextInput.AlignHCenter;verticalAlignment:TextInput.AlignVCenter
        readOnly:!spin.editable; validator:spin.validator; inputMethodHints:Qt.ImhFormattedNumbersOnly
        clip:true;selectByMouse:true
    }
}
