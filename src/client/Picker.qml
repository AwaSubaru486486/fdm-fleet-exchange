import QtQuick
import QtQuick.Controls
import "FleetUi"

ComboBox {
    id: picker
    implicitHeight:30;implicitWidth:134
    leftPadding:11;rightPadding:26
    hoverEnabled:true
    background: Rectangle {
        color: picker.hovered||picker.popup.visible ? Theme.cell2 : Theme.raised
        border.color:picker.popup.visible||picker.visualFocus ? Theme.alpha(Theme.accent,.78) : picker.hovered?Theme.ink4:Theme.controlEdge
        radius:Theme.corner
        Behavior on border.color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration2}}
        Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
    }
    contentItem: Type {text:picker.displayText;color:picker.enabled?Theme.ink1:Theme.ink3}
    indicator: Icon {
        name:"chevron-down"; size:13;anchors.right:parent.right;anchors.rightMargin:8;anchors.verticalCenter:parent.verticalCenter
        rotation:picker.popup.visible?180:0
        Behavior on rotation {enabled:Theme.animated;NumberAnimation{duration:Theme.duration2;easing.type:Easing.OutCubic}}
    }
    delegate: ItemDelegate {
        id:option
        required property var modelData
        required property int index
        width:ListView.view.width;height:32;leftPadding:9;rightPadding:8
        highlighted:index===picker.highlightedIndex
        readonly property bool chosen:index===picker.currentIndex
        contentItem: Type {text:String(option.modelData);color:option.chosen?Theme.accent:Theme.ink1;medium:option.chosen}
        background: Rectangle {
            radius:4
            color:option.chosen?Theme.alpha(Theme.accent,.07):"transparent"
            HoverFill {anchors.fill:parent;radius:4;active:option.hovered||option.highlighted}
        }
    }
    popup: FleetPopup {
        y:picker.height+4;width:Math.max(picker.width,92);padding:5
        implicitHeight: Math.min(298,inner.contentHeight+10)
        contentItem: ListView {
            id:inner;clip:true;boundsBehavior:Flickable.StopAtBounds
            model:picker.delegateModel
            currentIndex:picker.highlightedIndex
            ScrollBar.vertical:ScrollBar {}
        }
        onOpened:inner.positionViewAtIndex(picker.currentIndex,ListView.Contain)
    }
}
