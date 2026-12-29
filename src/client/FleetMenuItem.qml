import QtQuick
import QtQuick.Controls
import "FleetUi"

MenuItem {
    id:entry
    implicitHeight:34
    hoverEnabled:true
    contentItem:Type {text:entry.text; color:entry.highlighted?Theme.ink1:Theme.ink2; leftPadding:6;rightPadding:6}
    background:HoverFill {radius:5;active:entry.highlighted||entry.hovered}
}
