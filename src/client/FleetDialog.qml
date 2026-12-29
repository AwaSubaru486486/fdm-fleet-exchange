import QtQuick
import QtQuick.Controls
import "FleetUi"

Dialog {
    id:dialog
    font.family:Theme.family; font.pixelSize:14
    padding:14
    background:FleetSurface {radius:10}
    header:Type {
        visible:dialog.title.length>0
        text:dialog.title;medium:true;px:16
        leftPadding:14;rightPadding:14;topPadding:15;bottomPadding:4
    }
    footer: DialogButtonBox {
        visible:count>0; padding:12;spacing:8
        background:Item {}
        delegate: Button {
            id:action
            implicitHeight:32
            implicitWidth:Math.max(88,implicitContentWidth+20)
            readonly property bool affirmative:DialogButtonBox.buttonRole===DialogButtonBox.AcceptRole
            background:Rectangle {
                radius:6
                color:action.affirmative?(action.hovered?Theme.accent2:Theme.accent):action.hovered?Theme.cell2:Theme.raised
                border.color:action.visualFocus?Theme.accent:action.affirmative?"transparent":Theme.controlEdge
                Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
            }
            contentItem:Type {text:action.text;medium:action.affirmative;horizontalAlignment:Text.AlignHCenter
                color:action.affirmative?Theme.inkOnAccent:Theme.ink1}
        }
    }
    onAboutToShow:{
        for(const [role,label] of [[Dialog.Ok,"确定"],[Dialog.Cancel,"取消"],[Dialog.Close,"关闭"]]) {
            const action=standardButton(role)
            if(action)action.text=label
        }
    }
    Overlay.modal:Rectangle {color:Theme.alpha("#080705",.45-.21*Theme.k)}
    enter:Transition { NumberAnimation {property:"opacity";from:0;to:1;duration:Theme.animated?Theme.duration2:0;easing.type:Easing.OutCubic} }
    exit:Transition { NumberAnimation {property:"opacity";to:0;duration:Theme.animated?Theme.duration1:0} }
}
