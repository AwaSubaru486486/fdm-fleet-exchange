import QtQuick
import "FleetUi"

// A fixed hue fading to zero alpha. Interpolating from transparent black
// made a pale surface briefly turn grey, especially when crossing two rows.
Rectangle {
    id: wash
    required property bool active
    property real intensity: .065
    radius: Theme.corner
    color: Theme.ink1
    opacity: active ? intensity : 0
    Behavior on opacity {
        enabled: Theme.motionActive
        NumberAnimation { duration: Theme.duration1; easing.type: Easing.OutCubic }
    }
}
