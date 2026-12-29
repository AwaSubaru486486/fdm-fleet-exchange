import QtQuick
import "FleetUi"

// A single moving background per group. An absent pointer only fades it;
// entering a neighbour before that fade completes continues from here.
Rectangle {
    id: wash
    required property real destination
    property bool vertical: false
    property bool pointerOnly: false
    property real intensity: pointerOnly ? .034 : Theme.glassOpacity
    readonly property bool animate: visible && Theme.motionActive
    property bool ready: false
    property real offset: 0
    x: vertical ? 0 : offset
    y: vertical ? offset : 0
    radius: Theme.corner
    color: Theme.ink1
    opacity: destination < 0 ? 0 : intensity
    Behavior on opacity {
        enabled: wash.animate
        NumberAnimation { duration: Theme.duration1; easing.type: Easing.OutCubic }
    }
    function follow() {
        if (!ready || destination < 0) return
        slide.stop()
        if (!animate || opacity < .001 || offset === destination) offset=destination
        else {
            slide.to=destination
            slide.start()
        }
    }
    Component.onCompleted: { offset=Math.max(0,destination); ready=true }
    onDestinationChanged:follow()
    onAnimateChanged:if (!animate) {
        slide.stop()
        if (destination >= 0) offset=destination
    }
    NumberAnimation {
        id: slide
        target: wash; property: "offset"
        duration: wash.pointerOnly ? Theme.duration2 : Theme.duration3
        easing.type: Easing.BezierSpline
        easing.bezierCurve: wash.pointerOnly ? Theme.easeOut : Theme.easeMove
    }
}
