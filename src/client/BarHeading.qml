import QtQuick
import "FleetUi"

// The readout has its own lane, on the same baseline as the chart title.
// If space is tight, omit the optional time before touching the title.
Item {
    id:header
    objectName:chart?.objectName?chart.objectName+"Heading":""
    required property var chart
    property string text:""
    property alias px:label.px
    property alias medium:label.medium
    property alias color:label.color
    implicitHeight:22
    implicitWidth:parent?parent.width:0
    readonly property real available:Math.max(0,width-(label.text.length?label.implicitWidth+12:0))
    readonly property bool isClick:chart?.interaction==="click"
    clip:true
    Type {
        id:label; objectName:"barTitle"
        width:parent.width;height:parent.height;px:13;color:Theme.ink2
        text:header.text
    }
    Row {
        objectName:"barOutput"
        anchors.right:parent.right;height:parent.height;spacing:10
        visible:!!header.chart?.readoutVisible && header.available>=amount.implicitWidth
        Type {
            color:Theme.ink3;px:12;height:parent.height
            text:header.chart?.readoutTime||""
            visible:text.length>0&&header.available>=implicitWidth+amount.implicitWidth+12
        }
        Rectangle {
            id:amount
            implicitWidth:number.implicitWidth+(header.isClick?16:0)
            height:parent.height;radius:6
            color:header.isClick?Theme.plate:"transparent"
            border.color:header.isClick?Theme.controlEdge:"transparent"
            Type {
                id:number
                anchors.centerIn:parent;px:13;numeric:true;medium:true
                color:header.isClick?Theme.ink1:Theme.accent
                text:header.chart?.readoutText||""
            }
        }
    }
}
