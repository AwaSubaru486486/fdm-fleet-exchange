import QtQuick
import "FleetUi"

Item {
    id: badge
    required property int count
    required property bool expanded
    visible: count > 0
    // A single progress value makes an interrupted exit retrace the same
    // geometry. The number is never scaled with the pill.
    property real progress: expanded && visible ? 1 : 0
    Behavior on progress {
        enabled: Theme.motionActive
        SmoothedAnimation {velocity: 1000 / Theme.duration3; maximumEasingTime: 65; reversingMode: SmoothedAnimation.Immediate}
    }
    readonly property real circle: Math.min(1, progress * 2)
    readonly property real stretch: Math.max(0, progress * 2 - 1)
    readonly property real diameter: 7 + 11 * circle
    PulseDot {
        x:(badge.width-width)/2; y:(badge.height-height)/2
        size:badge.diameter
        extension:(Math.min(badge.width,badge.count>99?29:badge.count>9?26:22)-18)*badge.stretch
        pulseOpacity:1-badge.circle
        tone:Theme.mix(Theme.fault,Theme.faultFill,badge.circle)
    }
    Type {
        x:(badge.width-width)/2; y:(badge.height-height)/2
        px:badge.count>99?10:11;medium:true;numeric:true
        color:"#ffffff";opacity:badge.stretch
        text:badge.count>99?"99+":badge.count
    }
}
