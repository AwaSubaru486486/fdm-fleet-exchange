import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import "FleetUi"
import "Display.js" as D
Rectangle {
    id:p
    required property var app
    readonly property var board:app.board
    color:Theme.surface
    property int scope:0
    property int range:2
    property int severity:0
    property int phase:0
    property int ack:1
    property string rid:""
    property string selection:""
    property bool grouped:false
    property int timeBin:-1
    property var checked: []
    property var ackQueue:[]
    property bool ackRunning:false
    property var list:filtered()
    property var current:list.find(a=>key(a)===selection)||list[0]||null
    property var baseList:board.alarms
    property double anchor:Math.floor(board.now/60000)*60000+60000
    property double since:anchor-[1,6,24,24][range]*3600000
    property var counts:bins()
    property var result:bridge.preview?({}):bridge.results.alarms||({})
    readonly property bool writable:bridge.preview?p.board.scenario!==3:bridge.ready&&!bridge.busy&&!bridge.health.storageDegraded
    function key(a){return a.batchId+"|"+a.eventId}
    function filtered() {
        const out=baseList.filter(a=>(scope===0||scope===a.deviceId)
            && (range===3?a.batchId===board.batch:+a.raisedUtcMs>=since)
            && (!severity||a.severity===severity-1)&&(!phase||(phase===3?a.phase>=2:a.phase===phase-1))
            && (!ack||a.acknowledged===(ack===2))&&(!rid||a.ruleId===rid)
            && (timeBin<0||binIndex(a)===timeBin))
        if(grouped)out.sort((a,b)=>a.deviceId-b.deviceId)
        return out
    }
    function filter() {
        const f={}
        if(scope)f.deviceId=scope
        if(range===3)f.batchId=board.batch
        else f.fromUtcMs=String(since)
        if(severity)f.severity=severity-1
        return f
    }
    function bins(){
        const arr=Array(96).fill(0)
        for(const a of baseList) {const i=binIndex(a);if(i>=0&&i<96&&(!scope||a.deviceId===scope))arr[i]++}
        return arr
    }
    function binIndex(a){return Math.floor((a.raisedUtcMs-since)/(anchor-since)*96)}
    function visit(ctx) {
        if(ctx.deviceId!==undefined){scope=ctx.deviceId;ack=1;range=2;phase=0;severity=0;rid=ctx.ruleId||"";timeBin=-1}
        if(!bridge.preview&&bridge.results.alarms?.state!=="Loading")bridge.query("alarms",{})
    }
    function processQueue() {
        if(!ackRunning||bridge.busy&&!bridge.preview)return
        if(!ackQueue.length || !writable){ackRunning=false;return}
        const a=ackQueue[0]
        ackQueue=ackQueue.slice(1)
        if(board.acknowledge(a)){checked=checked.filter(k=>k!==key(a));if(bridge.preview)Qt.callLater(processQueue)}
        else {ackRunning=false;app.toast(bridge.message)}
    }
    Connections {target:bridge;function onChanged(){if(p.ackRunning&&!bridge.busy)Qt.callLater(p.processQueue)}}
    function acknowledge(rows) {
        if(ackRunning||!writable)return
        ackQueue=rows.filter(a=>!a.acknowledged)
        if(ackQueue.length>1)many.open()
        else {ackRunning=true;processQueue()}
    }
    FleetDialog {
        id:many;title:"批量确认告警";anchors.centerIn:parent;width:380;modal:true
        contentItem: Label {color:Theme.ink1;wrapMode:Text.Wrap;text:"确认所选 "+p.ackQueue.length+" 条告警？此操作不可撤销，设备故障状态保持不变。"}
        standardButtons:Dialog.Ok|Dialog.Cancel
        onAccepted:{p.ackRunning=true;p.processQueue()}
    }
    FileDialog {
        id:save;title:"导出告警记录";fileMode:FileDialog.SaveFile;defaultSuffix:"csv";nameFilters:["CSV (*.csv)"]
        onAccepted:{
            if(bridge.preview){bridge.exportPreview(selectedFile,"alarms",p.list);p.app.toast(bridge.message)}
            else bridge.exportAlarmsCsv(p.filter(),decodeURIComponent(selectedFile.toString().replace(/^file:\/\/\//,"")))
        }
    }
    PageBar {
        id:bar;title:"告警";margin:p.app.margin
        summary:p.result.state==="Error"?"刷新失败 · 保留上次查询结果":p.list.length+" 条，待确认 "+p.list.filter(a=>!a.acknowledged).length+"，未恢复 "+p.list.filter(a=>!a.phase).length
        actions:Row {
            // Centre the entire 32 px row on the header, including its outline.
            anchors.verticalCenter:parent.verticalCenter
            spacing:8
            component AlarmAction: Tool {
                width:136
                height:32
                medium:true
                outline:!primary
            }
            AlarmAction {
                objectName:"ackSelected";text:"确认所选 "+p.checked.length+" 条";primary:true
                visible:p.checked.length>0;enabled:p.writable&&!p.ackRunning
                onClicked:p.acknowledge(p.list.filter(a=>p.checked.includes(p.key(a))))
            }
            AlarmAction {
                objectName:"groupAlarms";text:"按设备分组";glyph:"layers";selected:p.grouped
                onClicked:p.grouped=!p.grouped
            }
            AlarmAction {
                objectName:"exportAlarms";text:"本地导出 CSV";glyph:"download"
                enabled:p.list.length>0&&(bridge.preview||bridge.ready&&!bridge.health.storageDegraded)
                Accessible.description:bridge.preview?"导出筛选后的模拟样本":"按设备、时间段和级别导出，包含全部确认及恢复状态"
                onClicked:save.open()
            }
        }
        filters:Row {
            spacing:12
            FieldBox {label:"设备";Picker {width:96;model:["全部"].concat(Array.from({length:100},(_,i)=>D.id(i+1)));currentIndex:p.scope;onActivated:i=>p.scope=i}}
            FieldBox {label:"时间段";Strip {options:["1 小时","6 小时","24 小时","本批次"];current:p.range;onPicked:i=>{p.timeBin=-1;p.range=i}}}
            FieldBox {label:"级别";Picker {width:90;model:["全部","提示","警告","严重"];currentIndex:p.severity;onActivated:i=>p.severity=i}}
            FieldBox {label:"物理状态";Strip {options:["全部","未恢复","已恢复","已失效"];cell:59;current:p.phase;onPicked:i=>p.phase=i}}
            FieldBox {label:"人工确认";Strip {objectName:"acknowledgement";options:["全部","待确认","已确认"];cell:60;current:p.ack;onPicked:i=>p.ack=i}}
            FieldBox {label:"规则";Picker {objectName:"alarmRulePicker";model:["全部"].concat(p.board.rules.map(r=>D.ruleName(r)));width:154;currentIndex:p.rid?p.board.rules.findIndex(r=>r.ruleId===p.rid)+1:0;onActivated:i=>p.rid=i?p.board.rules[i-1].ruleId:""}}
        }
    }
    Item {
        id:tableArea;x:0;y:bar.height;width:p.width-p.app.side;height:p.height-y
        BarHeading {chart:distribution;x:p.app.margin;y:2;width:distribution.width;height:20;text:p.timeBin<0?"告警分布":"已筛选时间区间 · 再次点击取消";px:13;color:Theme.ink3}
        Timeline {id:distribution;objectName:"alarmDistribution";x:p.app.margin;y:23;width:parent.width-2*x;height:62;values:p.counts;tone:Theme.warn;start:p.since;end:p.anchor;suffix:" 条";onChosen:i=>p.timeBin=p.timeBin===i?-1:i}
        ReadTable {
            id:table;width:parent.width;y:87;height:parent.height-y;freeze:true
            rows:p.list;selected:false;selectedKey:p.current?p.key(p.current):""
            keyOf:r=>p.key(r)
            columns:[["",3],["级别",9,r=>r.severity],["设备",7,r=>r.deviceId],["告警",23],["触发限值",16],["触发",12,r=>+r.raisedUtcMs],["历时",11],["物理状态",12],["人工",8]]
            cells:r=>[{text:"",checkable:!r.acknowledged,checked:p.checked.includes(p.key(r))},
                    {dot:true,text:D.severity(r.severity),tone:["info","warn","fault"][r.severity]},
                    {text:D.id(r.deviceId),strong:true},p.board.alarmTitle(r),
                    D.limit(Object.assign({},p.board.rule(r.ruleId,r.deviceId)||{},{threshold:r.threshold})),D.time(r.raisedUtcMs),
                    D.duration(((+r.endedUtcMs||p.board.now)-r.raisedUtcMs)/1000),{text:D.phase(r.phase),tone:r.phase===0?"fault":r.phase===1?"ok":"ink3"},
                    {text:r.acknowledged?"已确认":"确认",tone:r.acknowledged?"ink3":"ink1"}]
            onChosen:r=>p.selection=p.key(r)
            onCellAction:(r,c)=>{
                if(c===0&&!r.acknowledged){const k=p.key(r);p.checked=p.checked.includes(k)?p.checked.filter(x=>x!==k):p.checked.concat([k])}
                if(c===2)p.app.go(0,{deviceId:r.deviceId})
                if(c===8&&!r.acknowledged)p.acknowledge([r])
            }
            MessagePane {empty:!p.list.length;status:!p.list.length?p.result.state||"":"";
                error:p.result.error||"";label:"当前条件下无告警";onRetry:p.visit({})}
        }
    }
    Rectangle {
        anchors.right:parent.right;y:bar.height;height:parent.height-y;width:p.app.side;color:Theme.surface
        Rectangle {height:parent.height;width:1;color:Theme.line2}
        property var a:p.current
        Column {
            visible:p.current!==null
            x:17;y:18;width:parent.width-34;spacing:16
            Row {spacing:10
                Item {width:16;height:24
                    PulseDot {anchors.centerIn:parent;size:9;spread:5;tone:[Theme.info,Theme.warn,Theme.fault][p.current?.severity]||Theme.ink3}}
                Column {Type {text:p.board.alarmTitle(p.current);medium:true;px:16;height:24;width:p.app.side-68}
                    Type {color:Theme.ink2;px:13;text:p.current?D.id(p.current.deviceId)+"   "+D.place(p.current.deviceId):""}}}
            Rectangle {width:parent.width;height:1;color:Theme.line}
            Repeater {model:["物理","人工"]
                Column {required property int index;required property string modelData;width:parent.width;spacing:6
                    Row {spacing:10;Type {text:modelData;px:13;color:Theme.ink3}
                        Rectangle {width:parent.parent.width-44;height:1;y:9;color:index?Theme.warn:p.current?.phase?Theme.ok:Theme.fault
                            Rectangle {width:8;height:8;radius:4;color:parent.color;y:-4}
                            Rectangle {width:8;height:8;radius:4;color:Theme.surface;border.color:parent.color;y:-4;anchors.right:parent.right}}}
                    Row {width:parent.width
                        Type {width:130;text:index?"":D.time(p.current?.raisedUtcMs);medium:true}
                        Type {width:parent.width-130;horizontalAlignment:Text.AlignRight;text:index?(p.current?.acknowledged?"已确认":"待确认"):D.phase(p.current?.phase);color:index?Theme.warn:p.current?.phase?Theme.ink2:Theme.fault}}}}
            Rectangle {width:parent.width;height:1;color:Theme.line}
            Type {text:"触发信息";medium:true}
            Repeater {
                model:p.current?[["触发限值",D.limit(Object.assign({},p.board.rule(p.current.ruleId,p.current.deviceId)||{},{threshold:p.current.threshold}))],["规则版本","第 "+p.current.ruleVersion+" 版"],["提醒次数",p.current.reminderCount],["批次",p.current.batchId.slice(0,8)],["告警编号",p.current.eventId]]:[]
                Row {required property var modelData;width:parent.width;Type {width:102;text:modelData[0];color:Theme.ink3}
                    Type {text:modelData[1];width:parent.width-102;horizontalAlignment:Text.AlignRight}}
            }
        }
        Row {x:16;y:parent.height-43;spacing:8;visible:!!p.current
            Tool {text:p.current?.acknowledged?"已确认":"确认告警";primary:true;width:p.app.side-162;enabled:!!p.current&&!p.current.acknowledged&&p.writable;onClicked:p.acknowledge([p.current])}
            Tool {text:"查看历史";glyph:"nav-history";outline:true;width:122;onClicked:p.app.historyFor(p.current)}}
    }
}
