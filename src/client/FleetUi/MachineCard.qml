// Both plan scales use the same items. A continuous coordinate system keeps
// the plate, the machine number and its status marks together during a zoom.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import ".." as UI
import "Contract.js" as C
import "FleetLayout.js" as L

Item {
    id: card

    required property int index
    required property int device_id
    required property int device_state
    required property int field_states
    required property int active_fault_mask
    required property bool offline
    required property bool data_stale
    required property bool awaiting_first_beat
    required property int unacknowledged_count
    required property int highest_unacknowledged
    required property int progress_centi_pct
    required property int hotend_temperature_centi_c
    required property int bed_temperature_centi_c
    required property int remaining_time_s
    required property int filament_remaining_mg

    property real p: 41
    property real lod: 0
    property bool calm: true
    property bool mass: false
    property bool massStale: false
    property bool selected: false
    property bool dataHandshakeReady: true
    property string reading: "progress"
    property bool animated: Theme.animated
    property bool preview: false
    property bool showMachine: false
    property bool highlighted: true
    opacity: highlighted || area.containsMouse ? 1 : .24
    Behavior on opacity { enabled: card.animated; NumberAnimation {duration: Theme.duration2; easing.type: Easing.OutCubic} }
    signal clicked()
    signal hoverChanged(bool on)

    readonly property real gap: 2 + 2 * lod
    // Keep the same anchors even at the minimum window with both sidebars.
    readonly property real pad: width * .092
    readonly property real rounded: Math.min(height*.17, 4.6 + 4.4 * lod)
    readonly property real idSize: Math.min(29, height * .385, width*.245)
    readonly property real markSize: Math.min(9, height * .135)
    readonly property real lower: height * .81
    function ramp(a:real,b:real,t:real): real {
        const v = Math.min(1, Math.max(0, (t-a)/(b-a)))
        return v*v*(3-2*v)
    }
    readonly property real inset: ramp(.02,.79,lod)
    readonly property real glyphSize: Math.min(23, height * (.34 - .155 * inset))
    readonly property int cell: index % 25
    x: (L.BORDER + (cell % 5) * L.PX) * p + gap
    y: (L.BORDER + Math.floor(cell / 5) * L.PZ) * p + gap
    width: Math.max(1, L.PX * p - 2 * gap)
    height: Math.max(1, L.PZ * p - 2 * gap)

    readonly property string idText: String(device_id).padStart(3, "0")
    readonly property var faults: C.faults(active_fault_mask)
    readonly property bool bad: active_fault_mask !== 0 || device_state === C.DeviceState.Fault
    readonly property bool stale: data_stale && !offline
    readonly property bool awaiting: awaiting_first_beat && !offline
    readonly property bool absent: device_state === C.DeviceState.Offline || !dataHandshakeReady || awaiting
    readonly property bool inactive: device_state === C.DeviceState.Idle || absent
    readonly property bool flagged: unacknowledged_count > 0
    readonly property bool urgent: bad && flagged && highest_unacknowledged === C.AlarmSeverity.Critical
    readonly property bool quiet: !bad && !flagged && (inactive || offline || stale)
    readonly property color issueInk: urgent ? "#fffaf6" : Theme.issueInk
    readonly property color severity: !visible || !flagged ? "transparent" : highest_unacknowledged === C.AlarmSeverity.Critical ? Theme.fault
        : highest_unacknowledged === C.AlarmSeverity.Warning ? Theme.warn : Theme.info
    readonly property string stateIcon: bad ? (faults[0]?.icon || "state-Fault")
        : offline ? (mass ? "" : "link-off")
        : awaiting ? "heartbeat" : stale ? (massStale ? "" : "clock")
        : absent ? "state-Offline"
        : device_state === C.DeviceState.Paused || device_state === C.DeviceState.Stopping
          ? C.deviceStateInfo[device_state].icon : ""
    readonly property bool hasProgress: !inactive && valid(C.TelemetryFieldIndex.Progress)
    readonly property real progress: hasProgress ? Math.min(1, Math.max(0, progress_centi_pct / 10000)) : 0
    readonly property string readout: read()
    property real hot: area.containsMouse && enabled ? 1 : 0
    property real pressed: area.pressed ? 1 : 0
    Behavior on hot {
        enabled: card.animated
        NumberAnimation { duration: Theme.duration2; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.easeOut }
    }
    Behavior on pressed { enabled: card.animated; NumberAnimation { duration: Theme.duration1 } }
    function valid(field: var): bool {
        return C.fieldStatus(field_states, field.n) === C.FieldStatus.Valid
    }
    function read(): string {
        if (absent) return ""
        const F = C.TelemetryFieldIndex
        switch (reading) {
        case "hotend": return valid(F.HotendTemperature) ? Math.round(hotend_temperature_centi_c / 100) + "°" : ""
        case "bed": return valid(F.BedTemperature) ? Math.round(bed_temperature_centi_c / 100) + "°" : ""
        case "filament": return valid(F.RemainingFilament) ? (filament_remaining_mg / 1e6).toFixed(2) : ""
        case "remain": return valid(F.RemainingTime) ? C.duration(remaining_time_s) : ""
        default: return hasProgress ? (progress_centi_pct / 100).toFixed(0) + "%" : ""
        }
    }

    Accessible.role: Accessible.Button
    Accessible.name: [idText, C.deviceStateInfo[device_state].label].concat(faults.map(f => f.label))
        .concat(offline ? ["离线"] : awaiting ? ["首拍待确认"] : stale ? ["数据过期"] : [])
        .concat(flagged ? [unacknowledged_count + " 条未确认告警，最高" + C.alarmSeverityInfo[highest_unacknowledged].label] : [])
        .concat(hasProgress ? ["进度 " + (progress_centi_pct / 100).toFixed(1) + "%"] : []).join("，")
    Accessible.onPressAction: card.clicked()

    // A single shared phase expands a rounded rectangle, not a circular point.
    // Keep the halo inside the inter-card gutter and the content stationary.
    Loader {
        anchors.fill: parent
        active: card.urgent && card.animated && card.visible
        sourceComponent: Item {
            readonly property real spread: Math.min(6, 2 * card.gap - .25) * Theme.pulse
            Rectangle {
                anchors.fill: parent
                anchors.margins: -parent.spread
                radius: card.rounded + parent.spread
                color: Theme.fault
                opacity: .27 * (1 - Theme.pulse)
                antialiasing: true
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -parent.spread * .84
                radius: card.rounded + parent.spread * .84
                color: "transparent"
                border.color: Theme.fault
                border.width: 1.4
                border.pixelAligned: false
                opacity: .38 * (1 - Theme.pulse)
                antialiasing: true
            }
        }
    }
    Rectangle {
        x:.35;y:Math.min(1.6,card.height*.029)
        width:card.width-.7;height:card.height
        radius:card.rounded
        visible:!card.quiet
        color:Theme.stationShade
        antialiasing:true
    }
    Rectangle {
        id: plate
        anchors.fill: parent
        radius: card.rounded
        antialiasing: true
        // Keep the model available to the 3D view without repainting the hidden plan.
        color: {
            if (!card.visible) return "transparent"
            let c = card.urgent ? Theme.stationCritical : card.bad ? Theme.stationIssue
                  : card.quiet || card.mass || card.massStale ? Theme.quietCell : Theme.stationPlate
            if (card.hot) c = card.bad ? Theme.mix(c, "#ffffff", .065 * card.hot) : Theme.mix(c,Theme.stationHot,card.hot)
            return card.pressed ? Theme.mix(c,card.bad ? "#1c1111" : Theme.sunk,.32 * card.pressed) : c
        }
        border.width: 1
        border.pixelAligned: false
        border.color: !card.visible || (card.offline && !card.mass) || card.urgent ? "transparent"
                    : card.bad ? Theme.issueEdge : card.hot ? Theme.alpha(Theme.ink3,.22*card.hot) : "transparent"
        Rectangle {
            anchors.fill:parent;radius:parent.radius
            color:Theme.accent
            opacity:card.selected ? (card.bad ? .045 : .098) : 0
            Behavior on opacity {enabled:card.animated;NumberAnimation {duration:Theme.duration2}}
        }
    }
    Loader {
        anchors.fill: parent
        active: card.offline && (!card.mass || card.bad)
        sourceComponent: Shape {
            id: dash
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: card.bad ? card.issueInk : Theme.ink3
                strokeWidth: 1
                fillColor: "transparent"
                strokeStyle: ShapePath.DashLine
                dashPattern: [3, 2.6]
                PathRectangle {
                    x: .5; y: .5
                    width: Math.max(0, dash.width - 1)
                    height: Math.max(0, dash.height - 1)
                    radius: card.rounded
                }
            }
        }
    }
    Loader {
        anchors.fill: parent
        anchors.margins: 1
        active: card.stale && !card.massStale
        sourceComponent: Item {
            clip: true
            Shape {
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: Theme.alpha(Theme.ink3, .19)
                    strokeWidth: 1
                    fillColor: "transparent"
                    PathSvg {
                        path: Array.from({ length: 70 }, (_, n) => {
                            const s = (n + .5) * 9
                            return "M" + s + " 0L0 " + s
                        }).join("")
                    }
                }
            }
        }
    }

    // Number at the same left edge and baseline for every state. Only the
    // reading fades, with a separate row in narrow slots. No relayout on hover.
    FleetText {
        id: number
        objectName: "stationId"
        designSize: 24
        x: card.pad
        size: card.idSize
        lineBox: size
        boxY: card.height * .429 - (lineBox + size * (Theme.fontAscent - Theme.fontDescent)) / 2
        text: card.idText
        medium: true
        color: {
            if (!card.visible) return "transparent"
            if (card.bad) return card.issueInk
            const c = card.inactive || card.offline || card.stale ? Theme.ink3 : card.calm && !card.flagged ? Theme.mix(Theme.ink1, Theme.ink2, .16) : Theme.ink1
            return card.hot ? Theme.mix(c,Theme.ink1,card.hot) : c
        }
    }
    // The bed and its reel occupy only the space released by the track.
    // Only the current zone instantiates the 25 miniature assemblies.
    Loader {
        id: printer
        objectName: "stationPrinter"
        x: card.width * .516
        width: card.width * .416
        height: width * 76/96
        y: card.height * .526 - height / 2
        asynchronous: card.animated
        active: card.showMachine
        property real readyAmount: status === Loader.Ready ? 1 : 0
        Behavior on readyAmount { enabled: card.animated; NumberAnimation {duration: 110} }
        opacity: readyAmount * card.ramp(.58,.985,card.lod) * (card.bad ? 1-card.showValue : 1)
        sourceComponent: PlanPrinter {
            deviceId: card.device_id
            preview: card.preview
            progress: card.progress
            quiet: card.inactive || card.offline || card.stale
            opacity: quiet ? .50 : .94
        }
    }

    readonly property real showValue: readout.length > 0 ? hot : 0
    FleetText {
        id: value
        objectName: "stationReading"
        designSize: 18
        // Ordinary cards can keep both the print and the reading in view.
        // On a fault the left line is reserved for its cause.
        readonly property real leftward: card.bad ? 0 : card.inset
        readonly property real room: card.width * (card.bad ? .38 : .36)
        size: Math.min(18,card.height*.235,room*designSize/Math.max(1,implicitWidth))
        x: (card.width - card.pad - visualWidth)*(1-leftward) + card.pad*leftward
        boxY: card.height*(.48 + .119*leftward) - size / 2
        lineBox: size
        text: card.readout
        opacity: card.showValue
        visible: opacity > 0
        color: !visible ? "transparent" : card.bad ? card.issueInk : card.stale || card.offline ? Theme.ink2 : Theme.ink1
    }
    Loader {
        id: glyph
        active: card.stateIcon !== ""
        width: card.glyphSize
        height: width
        x: card.width * (.894 - .415 * card.inset) - width
        y: card.height * (.474 + .127 * card.inset) - height / 2
        opacity: 1 - card.showValue
        sourceComponent: Icon {
            name: card.stateIcon
            size: card.glyphSize
            stroke: 2
            color: card.bad ? card.issueInk : card.stale || card.absent ? Theme.ink3 : Theme.warn
        }
    }
    FleetText {
        id: cause
        designSize: 17
        x: card.pad
        size: Math.min(17, card.height * .19)
        lineBox: size
        boxY: card.height * .594 - size / 2
        medium: true
        color: card.issueInk
        text: card.bad ? (card.faults[0]?.short || "故障") : ""
        visible: card.bad
    }
    Rectangle {
        id: track
        objectName: "stationProgress"
        x: card.pad
        y: card.lower - height / 2
        width: (card.width - card.pad * 2) * (1 - .546 * card.inset)
        height: Math.min(5, Math.max(1.35, card.height * .067))
        radius: height / 2
        color: !visible ? "transparent" : card.bad ? Theme.alpha(card.issueInk,.24) : Theme.stationSlot
        opacity: card.quiet ? .64 : 1
        antialiasing: true
        Rectangle {
            property real amount: card.progress
            Behavior on amount {
                enabled: card.animated && card.visible
                NumberAnimation { duration: Theme.duration3; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.easeMove }
            }
            width: parent.width * amount
            height: parent.height
            radius: parent.radius
            color: !visible ? "transparent" : card.bad ? card.issueInk
                : card.hot ? Theme.mix(Theme.stationFill, Theme.ink1, card.hot * .5) : Theme.stationFill
            antialiasing: true
        }
    }
    UI.PulseDot {
        objectName: "unacknowledgedDot"
        size: card.markSize
        spread: Math.min(4, size * .45)
        pulsing: card.flagged && card.animated
        x: parent.width * .90 - width / 2
        y: parent.height * .14 - height / 2
        tone: card.urgent ? "#ffdacf" : card.severity
        opacity: card.flagged ? 1 : 0
        Behavior on opacity { enabled: card.animated; NumberAnimation { duration: Theme.duration2 } }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: card.clicked()
        onContainsMouseChanged: card.hoverChanged(containsMouse)
    }
}
