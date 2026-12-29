import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
import "FleetUi/Contract.js" as C

Rectangle {
    id: panel
    required property var app
    required property var host
    readonly property var board: app.board
    property int number:1
    readonly property var d: board.machine(number)
    readonly property var alerts: board.alarms.filter(a=>a.deviceId===number&&!a.acknowledged&&a.batchId===board.batch)
    readonly property var recent:board.commands.filter(a=>a.deviceId===number).slice(0,3)
    readonly property var history:board.selectedCurve
    readonly property bool compact:height<760
    // The model delivers several per-role notifications for a single sample.
    // Refresh the visible badge once the row is complete. Command guards
    // still consult the actual row synchronously.
    property bool stale:true
    function missingSample(row){
        return !row || row.offline || row.data_stale || row.awaiting_first_beat || !Number(row.sample_seq)
    }
    onDChanged:stale=missingSample(d)
    Connections {
        target:panel.board
        function onRevisionChanged(){panel.stale=panel.missingSample(panel.d)}
    }
    clip:true;color:"transparent"
    Glass {
        objectName:"inspectorGlass"
        flushEdge:Qt.RightEdge
        anchors.fill:parent;scene:panel.host.sceneLoader.item?.backdrop??null
        originX:panel.x;originY:panel.y;veil:.60
    }
    Connections {
        target:bridge
        function onSelectionChanged(){
            if(bridge.selectedDevice&&bridge.selectedDevice!==panel.number) {
                panel.number=bridge.selectedDevice;scroll.contentY=0
                if(Theme.animated)reveal.restart()
            }
        }
    }
    NumberAnimation {id:reveal;target:content;property:"opacity";from:.62;to:1;duration:145}
    component Rule: Rectangle {height:1;width:parent.width;color:Theme.line}
    component Fact:Row {
        property string label:""
        property string glyph:""
        property string value:""
        property string note:""
        property color tone: Theme.ink1
        width:parent.width;height:panel.compact?22:25
        Item {
            width:22;height:parent.height
            Icon {anchors.verticalCenter:parent.verticalCenter;size:15;name:parent.parent.glyph
                color:parent.parent.tone===Theme.ink1?Theme.ink3:parent.parent.tone}
        }
        Type {width:71;text:parent.label;color:Theme.ink3;height:parent.height}
        Type {width:parent.width-93-(parent.note?78:0);text:parent.value;color:parent.tone;medium:true;height:parent.height}
        Type {width:77;visible:!!parent.note;text:parent.note;horizontalAlignment:Text.AlignRight;color:Theme.ink3;px:13;height:parent.height}
    }
    component LineTitle:Row {
        property string label:""
        property string caption:""
        width:parent.width;height:24
        Type {width:parent.width*.46;text:parent.label;medium:true;height:parent.height}
        Type {width:parent.width*.54;text:parent.caption;horizontalAlignment:Text.AlignRight;px:13;color:Theme.ink3;height:parent.height}
    }
    Item {
        width:parent.width;height:56
        Type {x:16;height:parent.height;px:28;medium:true;text:D.id(panel.number);numeric:true}
        Type {x:78;width:parent.width-202;height:parent.height;px:13;text:D.place(panel.number);color:Theme.ink2}
        Row {
            anchors.right:parent.right;anchors.rightMargin:8;y:13
            Tool {glyph:"focus";hint:"近景 (F)";onClicked:panel.host.focusDevice()}
            Tool {glyph:"chevron-left";hint:"上一台";onClicked:panel.host.selectFromPanel((panel.number+98)%100+1)}
            Tool {glyph:"chevron-right";hint:"下一台";onClicked:panel.host.selectFromPanel(panel.number%100+1)}
            Tool {glyph:"close";hint:"收起";objectName:"dismissInspector";onClicked:bridge.selectDevice(0)}
        }
        Rule {y:55}
    }
    Flickable {
        id:scroll;objectName:"inspectorScroll"; x:16;y:58; width:parent.width-32;height:parent.height-150
        clip:true;contentWidth:width;contentHeight:content.height+20;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar{policy:ScrollBar.AsNeeded}
        Column {
            id:content
            width:scroll.width;spacing:panel.compact?6:9
            Item{width:1;height:1}
            Type {visible:panel.stale;px:13;color:Theme.warn;width:parent.width;text:!+panel.d?.sample_seq?"等待设备首次采样":panel.d?.awaiting_first_beat?"首拍待确认":"最后采样 "+D.time(panel.d?.sample_real_utc_ms)+" · "+(panel.d?.offline?"心跳离线":"数据过期")}
            Column {
                width:parent.width
                Fact {label:"设备";glyph:C.deviceStateInfo[panel.d?.device_state??0]?.icon||"state-Offline";value:D.state(panel.d);tone:panel.d?.active_fault_mask?Theme.fault:Theme.ink1}
                Fact {label:"心跳";glyph:panel.d?.offline?"link-off":"heartbeat";value:panel.d?.offline?"离线":panel.d?.awaiting_first_beat?"待确认":!+panel.d?.sample_seq?"—":"正常";tone:panel.d?.offline?Theme.warn:Theme.ink1}
                Fact {label:"数据";glyph:panel.stale?"clock":C.sampleSourceInfo[panel.d?.source??0]?.icon||"src-Live";value:!+panel.d?.sample_seq?"暂无读数":panel.d?.data_stale?"过期":"实时";note:!+panel.d?.sample_seq?"":D.time(panel.d?.recv_real_utc_ms)}
                Fact {label:"物理故障";glyph:D.faults(panel.d)[0]?.icon||"check";value:D.faults(panel.d).map(f=>f.label).join("、")||"无";tone:panel.d?.active_fault_mask?Theme.fault:Theme.ink1}
                Fact {label:"未确认";glyph:"help";value:panel.d?.unacknowledged_count?D.severity(panel.d.highest_unacknowledged):"无";note:panel.d?.unacknowledged_count?panel.d.unacknowledged_count+" 条":"";tone:panel.d?.unacknowledged_count?[Theme.info,Theme.warn,Theme.fault][panel.d.highest_unacknowledged]:Theme.ink1}
            }
            Rule {}
            LineTitle {label:"温度";caption:panel.history.t.length?D.duration((panel.history.t[panel.history.t.length-1]-panel.history.t[0])/1000):"暂无样本"}
            MiniChart {
                width:parent.width;height:panel.compact?146:176
                times:panel.history.t
                formatTime:ms=>D.time(ms)
                series:[{label:"热端",unit:"°C",digits:1,colorRole:"hot",values:panel.history.hot,span:10,limit:panel.limit(0)},
                        {label:"热床",unit:"°C",digits:1,colorRole:"bedline",values:panel.history.bed,span:8,limit:panel.limit(1)}]
                onCursorMoved:t=>cursorTime=t
            }
            Rule {}
            LineTitle {label:"任务";caption:D.status(panel.d,12)===3?"无任务":D.read(panel.d,12)}
            LineTitle {label:D.read(panel.d,8)+" · "+(panel.d?.current_layer||0)+"/"+(panel.d?.total_layers||0)+" 层";caption:"剩余 "+D.read(panel.d,9)}
            Rectangle {
                width:parent.width;height:4;radius:2;color:Theme.line
                Rectangle {width:parent.width*(D.val(panel.d,8)||0)/100;height:parent.height;color:Theme.fillTop;radius:2}
            }
            LineTitle {label:"剩余耗材";caption:D.read(panel.d,10)}
            Rectangle {
                width:parent.width;height:4;radius:2;color:Theme.line
                Rectangle {width:parent.width*Math.min(1,(D.val(panel.d,10)||0)/2000);height:parent.height;color:width<parent.width*.25?Theme.warn:Theme.fill}
                Rectangle {x:parent.width*.25;width:1;height:9;y:-2;color:Theme.ink2}
            }
            Rule {}
            Row {width:parent.width;Type {width:parent.width-86;text:"未确认告警";medium:true;height:26}
                Tool {width:86;height:26;px:13;text:"全部 "+panel.alerts.length+" 条"; onClicked:panel.app.go(1,{deviceId:panel.number})} }
            Repeater {
                model:panel.alerts.slice(0,3)
                Row {
                    required property var modelData
                    width:parent.width;height:38;spacing:9
                    Item {width:13;height:20
                        PulseDot {anchors.centerIn:parent;size:7;spread:4;tone:[Theme.info,Theme.warn,Theme.fault][modelData.severity]}}
                    Column {
                        width:parent.width-85
                        Type {width:parent.width;text:panel.board.alarmTitle(modelData)}
                        Type {width:parent.width;color:Theme.ink3;px:13;text:D.time(modelData.raisedUtcMs)+"  "+D.phase(modelData.phase)}
                    }
                    Tool { text:"确认";height:24;width:48;px:13;outline:true;enabled:bridge.preview||bridge.ready&&!bridge.busy&&!bridge.health.storageDegraded;onClicked:panel.board.acknowledge(modelData) }
                }
            }
            Rule {}
            Row {width:parent.width;Type {text:"最近指令";width:parent.width-60;medium:true;height:26} Tool {text:"全部";width:60;px:13;height:26;onClicked:panel.app.go(2,{deviceId:panel.number})}}
            Repeater {
                model:panel.recent
                Type {required property var modelData;width:parent.width;px:13;color:Theme.ink2;text:D.time(modelData.issuedUtcMs)+"   "+D.command(modelData.cmdType)+"   "+D.lifecycle(modelData.lifecycle)+"   "+D.exec(modelData)}
            }
            Type {visible:!panel.recent.length;color:Theme.ink3;text:"暂无指令"}
            Grid {
                columns:2;width:parent.width;spacing:4
                Repeater {
                    model:6
                    Column {
                        required property int index
                        width:(content.width-4)/2
                        Type {text:D.fields[index].label;color:Theme.ink3;px:13}
                        Type {text:D.read(panel.d,index);medium:true;height:25}
                    }
                }
            }
        }
    }
    function limit(index) {
        const all=board.rules.filter(r=>r.field===index && r.kind===0 && !r.triggerBelow)
        const r=all.find(v=>v.deviceId===number)||all.find(v=>!v.deviceId)
        return r ? Number(r.threshold)/100 : null
    }
    Rule {y:parent.height-91}
    Grid {
        x:16;y:parent.height-80;width:parent.width-32;columns:2;spacing:7
        Repeater {
            model:[3,4,1,2]
            Tool {
                required property int modelData
                objectName:"inspectorAction"+modelData
                glyph:D.commandIcon(modelData);text:D.command(modelData);outline:true;height:31
                width:(panel.width-39)/2
                enabled:panel.board.canControl && !!panel.d && !(!bridge.preview && (void bridge.inFlightRevision, bridge.commandInFlight(panel.number, modelData, modelData===4?(panel.d.job_id||""):""))) && (modelData===3?panel.d.device_state===1:
                    modelData===4?!panel.missingSample(panel.d) && !!+panel.d.job_id && !D.status(panel.d,12):
                    modelData===2?!!(panel.d.active_fault_mask&57):(panel.d.active_fault_mask&57)!==57)
                onClicked:panel.app.action(modelData,panel.number)
            }
        }
    }
    Rectangle {y:12;height:parent.height-24;width:1;color:Theme.alpha(Theme.line,.4)}
}
