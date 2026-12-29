import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D

Rectangle {
    id:m
    required property var app
    readonly property int index:app.module
    readonly property var loadedModule:modules.count>index ? (modules.itemAt(index)?.item ?? null) : null
    readonly property int margin:app.margin
    readonly property int rail:width<=1440?176:208
    readonly property bool pinned:app.pins.includes(index)
    readonly property var urls:["Heat.qml","Refill.qml","Shift.qml","Predict.qml","Wire.qml","Bench.qml","Energy.qml","Dial.qml"]
    readonly property var extResult:bridge.preview?({}):app.board.extensionResult
    readonly property var extReport:bridge.preview?null:app.board.extensionReport
    readonly property var extMeta:bridge.preview?null:app.board.extensionMeta
    readonly property string headerNote:{
        if(bridge.preview)return index===4?"模拟帧":index===6||index===3?"前端估算":""
        if(index===0||index===1||index===5){
            if(extReport){
                const cov=extReport.coverage||{}
                const obs=D.numOrNull(cov.observed_devices)??0
                const hint=D.numOrNull(cov.configured_devices_hint)??100
                const toMs=D.reportTime(extReport)
                return "数字孪生 · 覆盖 "+obs+"/"+hint+(toMs!==null?" · 墙钟截至 "+D.time(toMs):"")+(extResult.state==="Loading"?" · 更新中":"")
            }
            if(extResult.state==="Loading")return "数字孪生 · 正在分析"
            if(extResult.state==="Error")return extResult.error||"扩展不可用"
            return extResult.message||"扩展未启用"
        }
        return ""
    }
    color:Theme.surface
    ListView {
        id:menu
        x:8;y:16;width:m.rail-16;height:parent.height-32;clip:true;interactive:contentHeight>height
        model:m.app.extras
        currentIndex:m.index
        property Item pointed:null
        SlidingWash {
            parent:menu.contentItem;objectName:"moduleSelection"
            readonly property Item entry:menu.pointed || menu.currentItem
            z:-1;width:menu.width;height:34;vertical:true
            destination:entry ? entry.y+entry.height-height : -1
            intensity:menu.pointed ? .065 : Theme.glassOpacity
        }
        delegate:Item {
            id:entry
            required property int index
            required property string modelData
            property bool divide:index===5||index===7
            property bool chosen:m.index===index
            width:ListView.view.width
            height:divide?56:34
            Rectangle {x:10;y:10;width:parent.width-20;height:1;color:Theme.line2;visible:entry.divide}
            Rectangle {
                objectName:"moreModule"+entry.index
                y:parent.height-height;height:34;width:parent.width;radius:4
                color:"transparent"
                opacity:click.pressed?.84:1
                Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:Theme.duration1}}
                Icon {x:11;y:9;name:m.app.extraIcons[entry.index];color:entry.chosen?Theme.accent:Theme.ink3}
                Type {x:36;height:parent.height;text:entry.modelData;medium:true;color:entry.chosen||click.containsMouse?Theme.ink1:Theme.ink2}
                Rectangle {visible:m.app.pins.includes(entry.index);width:5;height:5;radius:3;color:Theme.ink3;anchors.right:parent.right;anchors.rightMargin:13;y:15}
                MouseArea {
                    id:click;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                    onContainsMouseChanged:if(containsMouse)menu.pointed=entry;else if(menu.pointed===entry)menu.pointed=null
                    onClicked:m.app.openModule(entry.index)
                }
            }
        }
    }
    Rectangle {x:rail;width:1;height:parent.height;color:Theme.line2}
    Item {
        x:m.rail+1;width:parent.width-x;height:parent.height
        Type {id:title;x:m.margin;px:22;medium:true;height:64;text:m.app.extras[m.index]}
        Type {anchors.right:parent.right; anchors.rightMargin:m.margin+140;px:13;color:Theme.ink3;height:64
            text:m.headerNote}
        Tool {anchors.right:parent.right;anchors.rightMargin:m.margin;y:17
            glyph:m.pinned?"minus":"plus";text:m.pinned?"取消固定":"固定到顶栏";onClicked:m.app.pin(m.index)}
        Rectangle {y:63;height:1;width:parent.width;color:Theme.line}
        Item {
            anchors.fill:parent;anchors.topMargin:64;clip:true
            Repeater {
                id:modules
                model:m.urls
                Loader {
                    required property int index
                    required property string modelData
                    objectName:"moreContent"+index
                    readonly property bool shown:index===m.index
                    width:parent.width;height:parent.height
                    opacity:shown?1:0;visible:opacity>0;enabled:shown;z:shown?2:1
                    y:shown?0:6
                    Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:185}}
                    Behavior on y {enabled:Theme.animated;NumberAnimation{duration:210;easing.type:Easing.OutCubic}}
                    function load(){if(shown&&!source.toString())setSource(modelData,{app:m.app})}
                    onShownChanged:if(shown)Qt.callLater(load)
                    Component.onCompleted:load()
                }
            }
        }
    }
}
