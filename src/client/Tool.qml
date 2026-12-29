import QtQuick
import QtQuick.Controls
import "FleetUi"

AbstractButton {
    id: b
    property string glyph: ""
    property string hint: ""
    property bool primary: false
    property bool outline: false
    property bool selected: false
    // Switching state changes ink, never the text metrics or icon position.
    property bool medium: primary || segmented
    property bool danger: false
    property bool segmented: false
    property int px: 14
    property int iconSize: 16
    property color ink: !enabled ? Theme.ink3 : primary ? Theme.inkOnAccent : danger ? Theme.fault : selected ? Theme.accent : hovered || outline ? Theme.ink1 : Theme.ink2
    hoverEnabled: true
    implicitWidth: text ? contents.implicitWidth + 20 : height
    implicitHeight: 30
    opacity: enabled ? 1 : .64
    Behavior on ink {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
    Behavior on opacity { enabled: Theme.animated; NumberAnimation { duration: 120 } }
    Accessible.name: text || hint
    Accessible.description: text ? hint : ""
    background: Rectangle {
        radius: Math.min(Theme.corner,height/3)
        border.color: b.visualFocus ? Theme.accent : b.outline ? Theme.controlEdge : "transparent"
        color: b.primary ? Theme.accent : !b.segmented && (b.selected || b.outline) ? Theme.raised : "transparent"
        GlassFilm {
            anchors.fill:parent;anchors.margins:1;radius:Math.max(0,parent.radius-1)
            visible:!b.segmented && (b.primary || b.selected || b.outline)
        }
        HoverFill {
            anchors.fill:parent
            radius:parent.radius
            active:!b.segmented && b.enabled && (b.down || b.hovered)
            color:b.primary ? Theme.inkOnAccent : Theme.ink1
            intensity:b.down ? .13 : b.primary ? .09 : .062
        }
    }
    contentItem: Item {
        Row {
            id: contents
            anchors.centerIn: parent
            spacing: b.text && b.glyph ? 6 : 0
            Icon { anchors.verticalCenter: parent.verticalCenter; name: b.glyph; size: b.iconSize; color: b.ink }
            Type { anchors.verticalCenter: parent.verticalCenter; text: b.text; color: b.ink; medium: b.medium; px:b.px }
        }
    }
    HoverHandler { cursorShape: b.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
