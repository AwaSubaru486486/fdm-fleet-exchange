import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Rectangle {
    id: rail
    required property var app
    required property var host
    readonly property var board:app.board
    readonly property bool compact:host.narrow
    readonly property real progress:host.railProgress
    readonly property real detail:host.detailsOpacity
    readonly property bool started:bridge.preview||bridge.health.state!==0
    color:"transparent";clip:true
    Glass {
        objectName:"railGlass"
        flushEdge:Qt.LeftEdge
        anchors.fill:parent;scene:rail.host.sceneLoader.item?.backdrop??null
        // Keep the capture texture allocated while the rail opens and closes.
        captureWidth:Theme.layoutLeft;originX:rail.x;originY:rail.y
    }
    component Hairline:Rectangle {width:parent.width;height:1;color:Theme.line}
    Item {
        id:summary;width:248
        height:(rail.started?84:120)*rail.progress
        opacity:rail.detail;clip:true;enabled:opacity>.75
        Type { x:16;y:17;px:20;medium:true;width:218;text:!rail.started?"模拟器已停止":rail.board.pending?rail.board.pending+" 台待处理":"运行概况" }
        Type { x:16;y:50;color:Theme.ink2;text:!rail.started?"等待启动或续接":rail.board.printing+" 台在打印，"+rail.board.idle+" 台空闲" }
        Tool {x:16;y:78;text:"启动 / 续接";primary:true;glyph:"play";visible:!rail.started;enabled:bridge.health.canStart&&!bridge.busy;onClicked:bridge.startSimulator()}
    }
    Column {
        id:areas;width:parent.width;y:summary.height;visible:app.prefs.zones
        Repeater {
            model:4
            Rectangle {
                id:area
                required property int index
                objectName:"railZone"+index
                width:areas.width;height:42+20*rail.progress;color:"transparent"
                property var info:rail.board.zones[index]||({})
                HoverFill {anchors.fill:parent;radius:8;active:areaZone.containsMouse}
                Hairline {}
                Item {
                    x:12+4*rail.progress;y:11-3*rail.progress;width:216;height:21
                    Type {text:"ABCD"[area.index];height:21;medium:true}
                    Type {x:14;text:"区";height:21;medium:true;opacity:rail.detail}
                    Row {
                        x:16+Math.max(0,area.width-158)*.95;height:21;spacing:7
                        Type {text:String(area.info.fault||0);visible:!!area.info.fault;height:21;color:Theme.fault;medium:true}
                        Type {text:"故障";visible:!!area.info.fault;height:21;opacity:rail.detail;color:Theme.fault}
                        Type {visible:!!area.info.offline;text:area.info.offline+" 离线";height:21;color:Theme.warn;opacity:rail.detail}
                        Type {visible:!area.info.fault&&!area.info.offline;text:(area.info.printing||0)+" 台在打印";height:21;color:Theme.ink3;opacity:rail.detail}
                    }
                }
                Row {
                    x:16;y:35;height:18;spacing:1.6;opacity:rail.detail
                    Repeater {
                        model:25
                        Rectangle {
                            required property int index
                            property var device:rail.board.machine(area.index*25+index+1)
                            width:7;height:18;color:Theme.line
                            border.color:device?.device_id===bridge.selectedDevice?Theme.accent:"transparent"
                            Rectangle {
                                width:parent.width;anchors.bottom:parent.bottom
                                height:parent.device?.active_fault_mask||parent.device?.offline?18:18*Math.max(0,D.val(parent.device,8)||0)/100
                                color:parent.device?.active_fault_mask?Theme.fault:parent.device?.offline?Theme.warn:Theme.fill
                            }
                        }
                    }
                }
                MouseArea {id:areaZone;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:rail.host.openZone(area.index)}
            }
        }
    }
    Item {
        id: queueHead; width:parent.width; y:areas.y+(areas.visible?areas.height:0)
        height:6+38*rail.progress;visible:app.prefs.queue;clip:true
        Hairline{}
        Type {opacity:rail.detail;x:16;y:14;text:"待处理";medium:true}
        Type {opacity:rail.detail;x:185;width:47;horizontalAlignment:Text.AlignRight;y:14;text:rail.board.pending+" 台";color:Theme.ink3}
    }
    ListView {
        id: queue;objectName:"railQueue"
        visible:app.prefs.queue;clip:true;width:parent.width;y:queueHead.y+queueHead.height
        height:Math.max(0,parent.height-y-36)
        model:rail.board.queue
        ScrollBar.vertical:ScrollBar{policy:ScrollBar.AsNeeded}
        delegate:Item {
            id:q
            required property var modelData
            required property int index
            width:queue.width; height:32+4*rail.progress
            HoverFill {anchors.fill:parent;radius:7;active:bridge.selectedDevice===q.modelData.id||tap.containsMouse;intensity:.085}
            Hairline{}
            Rectangle {visible:bridge.selectedDevice===q.modelData.id;width:2;height:parent.height;color:Theme.accent}
            Icon {
                name:q.y+q.height/2>queue.contentY && q.y+q.height/2<queue.contentY+queue.height?q.modelData.icon:"";size:14+2*rail.progress;x:5+11*rail.progress
                anchors.verticalCenter:parent.verticalCenter
                color:q.modelData.sev>=0?[Theme.info,Theme.warn,Theme.fault][q.modelData.sev]:q.modelData.fault?Theme.fault:q.modelData.off?Theme.warn:Theme.ink2
            }
            Type {x:22+18*rail.progress;width:35;text:D.id(q.modelData.id);numeric:true;medium:true;height:parent.height;px:14}
            Type {opacity:rail.detail;x:76;width:110;text:q.modelData.title;height:parent.height;px:13}
            Type {
                opacity:rail.detail;x:190;width:45;horizontalAlignment:Text.AlignRight
                property int sec:Math.max(0,(rail.board.now-q.modelData.stamp)/1000)
                text:q.modelData.stamp?(sec>=3600?Math.floor(sec/3600)+" 时":sec>=60?Math.floor(sec/60)+" 分":sec+" 秒"):""
                height:parent.height;px:12;color:Theme.ink3
            }
            MouseArea {id:tap;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:rail.host.selectFromPanel(q.modelData.id)}
        }
    }
    Hairline {y:parent.height-36}
    Tool {objectName:"railToggle";anchors.right:parent.right;anchors.rightMargin:6;y:parent.height-33; glyph:rail.compact?"panel-right":"panel-left"; hint:rail.compact?"展开左栏":"收窄左栏"; onClicked:app.prefs.left=rail.compact?1:2}
    Rectangle {anchors.right:parent.right; y:12;height:parent.height-24;width:1;color:Theme.alpha(Theme.line,.38)}
}
