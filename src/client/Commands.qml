import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Rectangle {
    id:p
    required property var app
    readonly property var board:app.board
    color:Theme.surface
    property int device:0
    property int filterDevice:0
    property int range:2
    property int type:0
    property int life:0
    property int outcome:0
    property int kind:1
    property int fault:1
    property int rate:1000
    property string selected:""
    property int hovered:0
    readonly property var d:board.machine(device)
    readonly property var current:rows.find(c=>key(c)===selected)||rows[0]||null
    readonly property var result:bridge.preview?({}):bridge.results.commands||({})
    readonly property double floorTime:Math.floor(board.now/60000)*60000-[1,6,24,24][range]*3600000
    readonly property var rows:board.commands.filter(c=>(!filterDevice||c.deviceId===filterDevice)&&(!type||type===c.cmdType)
        &&(range===3?c.batchId===board.batch:!+c.issuedUtcMs||c.issuedUtcMs>=floorTime)
        &&(!life||c.lifecycle===[-1,1,2,3,0][life])
        &&(!outcome||(outcome===1?c.execStatus===1&&c.hasEvidence:outcome===2?c.hasEvidence&&[2,3].includes(c.execStatus):!c.hasEvidence)))
    function key(c){return c.batchId+"|"+(c.cmdId==="0"?c.requestId:c.cmdId)}
    function visit(ctx){
        if(ctx.deviceId){device=filterDevice=ctx.deviceId}
        else if(!device)device=bridge.selectedDevice
        if(!bridge.preview)bridge.query("commands",{fromUtcMs:String(Date.now()-86400000)})
    }
    function valid(id){
        const v=board.machine(id)
        if(!v)return false
        if(kind===3)return v.device_state===1
        if(kind===4)return !!+v.job_id&&!v.offline&&!v.data_stale&&!D.status(v,12)
        return kind===1?(v.active_fault_mask&57)!==57:!!(v.active_fault_mask&57)
    }
    function allowed(bit){return !!d && (kind===1?!(d.active_fault_mask&bit):!!(d.active_fault_mask&bit))}
    function inFlight(k,id,detail){
        void bridge.inFlightRevision
        if(bridge.preview)return false
        return bridge.commandInFlight(k===5?0:id,k,detail===undefined||detail===null?"":String(detail))
    }
    function syncFault(){
        if(!allowed(fault))fault=[1,8,16,32].find(bit=>allowed(bit))||0
    }
    onDeviceChanged:syncFault()
    onKindChanged:syncFault()
    PageBar {
        id:bar; title:"指令";margin:p.app.margin
        summary:p.rows.length+" 条，待核实 "+p.rows.filter(r=>r.lifecycle===1).length+"，结果未知 "+p.rows.filter(r=>r.lifecycle===3).length
        filters:Row {
            spacing:12
            FieldBox {label:"设备";Picker {width:92;model:["全部"].concat(Array.from({length:100},(_,i)=>D.id(i+1)));currentIndex:p.filterDevice;onActivated:i=>p.filterDevice=i}}
            FieldBox {label:"时间段";Strip {options:["1 小时","6 小时","24 小时","本批次"];current:p.range;onPicked:i=>p.range=i}}
            FieldBox {label:"指令";Picker{model:["全部","注入故障","清除故障","插入任务","取消任务","切换倍速"];onActivated:i=>p.type=i}}
            FieldBox {label:"进度";Strip {options:["全部","待核实","已结束","未知","未发出"];current:p.life;cell:58;onPicked:i=>p.life=i}}
            FieldBox {label:"结果";Picker {model:["全部","已执行","已拒绝","无执行证据"];onActivated:i=>p.outcome=i}}
        }
    }
    Item {
        width:parent.width-p.app.side;y:bar.height;height:parent.height-y
        ReadTable {
            width:parent.width;height:parent.height-detail.height;rows:p.rows
            selectedKey:p.current?p.key(p.current):"";keyOf:r=>p.key(r);freeze:true
            columns:[["指令号",9,r=>+r.cmdId],["下发",11,r=>+r.issuedUtcMs],["设备",7],["指令",35],["进度",11],["结果",11],["凭据",10],["落库",11]]
            cells:r=>[r.cmdId==="0"?"未登记":r.cmdId,D.time(r.issuedUtcMs),r.deviceId?D.id(r.deviceId):"全场",
                {text:D.command(r.cmdType)+(r.params?.fault?"  "+D.faultName(r.params.fault):r.params?.jobId&&r.params.jobId!=="0"?"  "+r.params.jobId:""),icon:D.commandIcon(r.cmdType)},
                {text:D.lifecycle(r.lifecycle),icon:["life-NotSent","life-SentPending","life-Concluded","life-UnknownStopped"][r.lifecycle],tone:r.lifecycle===1?"info":r.lifecycle===3?"warn":"ink2"},
                D.exec(r),{text:r.hasEvidence?"有证据":"无证据",icon:r.hasEvidence?"check":"help",tone:r.hasEvidence?"ink1":"ink3"},
                {text:bridge.preview&&r.archiveStatus===-1?"模拟":D.archive(r.archiveStatus),icon:"database",tone:r.archiveStatus===2?"fault":"ink2"}]
            onChosen:r=>p.selected=p.key(r)
            onCellAction:(r,c)=>{if(c===2&&r.deviceId)p.app.go(0,{deviceId:r.deviceId})}
            MessagePane {empty:!p.rows.length;status:p.rows.length?"":p.result.state||"";error:p.result.error||"";label:"当前条件下无指令";onRetry:p.visit({})}
        }
        Item {
            id:detail;anchors.bottom:parent.bottom;height:!p.current?0:Math.min(216,parent.height*.4)
            width:parent.width;visible:height>0
            Rectangle {width:parent.width;height:1;color:Theme.line2}
            Row {x:16;y:12;spacing:10
                Item {width:18;height:24;Icon {anchors.centerIn:parent;name:D.commandIcon(p.current?.cmdType);size:18}}
                Type {text:D.command(p.current?.cmdType);px:16;medium:true;height:24}
                Type {height:24;color:Theme.ink3;text:p.current?.deviceId?D.id(p.current.deviceId)+"   "+D.place(p.current.deviceId):"全场"}
            }
            Tool {anchors.right:parent.right;anchors.rightMargin:16;y:8;text:"复用参数";glyph:"copy";px:13;outline:true;height:26
                enabled:!!p.current && p.current.lifecycle!==1
                onClicked:{
                    p.device=p.current.deviceId;p.kind=p.current.cmdType
                    const a=p.current.params||{}
                    if(a.fault)p.fault=a.fault
                    if(a.totalLayers)layers.value=a.totalLayers
                    if(a.layerDurationS)seconds.value=a.layerDurationS
                    if(a.estimatedMg)grams.value=a.estimatedMg/1000
                    if(a.speed)p.rate=a.speed
                }}
            Row {
                x:16;y:48;width:parent.width-32
                Repeater {
                    model:p.current?[["登记",p.current.cmdId==="0"?"未登记":"指令 "+p.current.cmdId],["发出",p.current.lifecycle?"已发出":"未发出"],["回执",p.current.hasEvidence?"有执行证据":"无执行证据"],["执行结果",D.exec(p.current)],["落库",bridge.preview&&p.current.archiveStatus===-1?"模拟预览":D.archive(p.current.archiveStatus)]]:[]
                    Column {required property var modelData;required property int index;width:parent.width/5;spacing:6
                        Item {width:parent.width;height:10
                            Rectangle {y:4;width:index===4?0:parent.width;height:2;color:Theme.line2}
                            Rectangle {height:10;width:10;radius:5;color:index===4&&p.current?.archiveStatus===2?Theme.fault:Theme.ink2}}
                        Type {text:modelData[0];color:Theme.ink3;px:13}
                        Type {text:modelData[1];medium:true; width:parent.width-3}
                    }
                }
            }
            Rectangle {width:parent.width-32;x:16;y:126;height:1;color:Theme.line}
            Type {x:16;y:136;width:parent.width-32;color:Theme.ink2;text:p.current?"批次   "+p.current.batchId.slice(0,8)+"      下发时间   "+D.time(p.current.issuedUtcMs)+"      执行时间   "+D.time(p.current.evidence?.timeUtcMs):""}
            Type {x:16;y:163;visible:parent.height>184;width:parent.width-32;color:Theme.ink3;text:p.current?.detail||p.current?.evidence?.summary||""}
        }
    }
    Item {
        width:p.app.side;anchors.right:parent.right;y:bar.height;height:parent.height-y
        Rectangle {width:1;height:parent.height;color:Theme.line2}
        Flickable {
            x:17;y:16;width:parent.width-32;height:parent.height-92;contentHeight:form.height+12;clip:true
            ScrollBar.vertical:ScrollBar{}
            Column {
                id:form;width:parent.width;spacing:p.height<720?8:12
                Grid {
                    width:parent.width;columns:2;spacing:6
                    Repeater {model:4
                        Tool {required property int index;width:(form.width-6)/2;text:D.command(index+1);glyph:D.commandIcon(index+1);selected:index+1===p.kind;outline:true;onClicked:p.kind=index+1}}
                }
                Tool {width:parent.width;glyph:"cmd-SetSpeedMultiplier";text:"切换全场倍速";outline:true;selected:p.kind===5;onClicked:p.kind=5}
                Rectangle {width:parent.width;height:1;color:Theme.line}
                Row {visible:p.kind!==5;width:parent.width
                    Type {width:parent.width-118;height:30;text:"目标设备";medium:true}
                    Picker {width:118;model:["选择设备"].concat(Array.from({length:100},(_,i)=>D.id(i+1)));currentIndex:p.device;onActivated:i=>p.device=i}}
                Grid {
                    visible:p.kind!==5;columns:2;spacing:12
                    Repeater {
                        model:4
                        Row {
                            id:area
                            required property int index
                            Type {text:"ABCD"[area.index];width:14;height:70;color:Theme.ink3;px:13}
                            Grid {columns:5;spacing:3
                                Repeater {model:25
                                    Rectangle {
                                        required property int index
                                        property int number:area.index*25+index+1
                                        property var station:p.board.machine(number)
                                        width:Math.floor(((form.width-12)/2-26)/5);height:11;radius:2
                                        color:station?.active_fault_mask?Theme.faultFill:station?.offline?Theme.warn:station?.device_state===2?Theme.fill:Theme.line2
                                        opacity:p.valid(number)?1:.35
                                        border.width:1;border.color:Theme.alpha(Theme.accent,p.device===number||hover.containsMouse?1:0)
                                        Behavior on border.color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
                                        MouseArea {id:hover;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                                            onEntered:p.hovered=parent.number;onExited:p.hovered=0;onClicked:p.device=parent.number}
                                    }
                                }
                            }
                        }
                    }
                }
                Type {visible:p.kind!==5;px:13;color:Theme.ink2;text:(p.hovered||p.device)?D.id(p.hovered||p.device)+"   "+D.place(p.hovered||p.device)+"   "+D.state(p.board.machine(p.hovered||p.device)):"请选择目标设备"}
                Rectangle {visible:p.kind!==5;width:parent.width;height:1;color:Theme.line}
                Type {text:p.kind===5?"全场倍速":p.kind<=2?"故障类型":p.kind===3?"任务参数":"取消任务";medium:true}
                Grid {visible:p.kind<=2;columns:2;spacing:6
                    Repeater {model:[1,8,16,32]
                        Tool {required property int modelData;width:(form.width-6)/2;text:D.faultName(modelData);glyph:D.faultIcon(modelData);outline:true;selected:p.fault===modelData;enabled:!p.device||p.allowed(modelData);onClicked:p.fault=modelData}}}
                Strip {visible:p.kind===5;options:["1×","10×"];current:p.rate===100?0:1;cell:128;onPicked:i=>p.rate=i?1000:100}
                Column {width:parent.width;visible:p.kind===3;spacing:8
                    Row {Type{width:132;height:32;text:"总层数"}FleetSpin{id:layers;editable:true;from:1;to:5000;value:120}}
                    Row {Type{width:132;height:32;text:"每层时长（秒）"}FleetSpin{id:seconds;editable:true;from:1;to:3600;value:45}}
                    Row {Type{width:132;height:32;text:"预计耗材（克）"}FleetSpin{id:grams;editable:true;from:1;to:4000;value:220}}
                    Type {color:Theme.ink2;text:"计划工艺时长   "+D.duration(layers.value*seconds.value)}}
                Type {visible:p.kind===4;text:p.d&&+p.d.job_id?"任务号  "+p.d.job_id:"无运行中任务"}
            }
        }
        Rectangle {y:parent.height-72;width:parent.width;height:1;color:Theme.line}
        Tool {
            id:submit;objectName:"sendCommand"
            readonly property bool targetInFlight:p.inFlight(p.kind,p.device,p.kind<=2?p.fault:p.kind===4?(p.d?.job_id||""):"")
            x:16;y:parent.height-61;width:parent.width-32;primary:enabled;outline:!enabled
            text:(p.kind===5?"":p.device?D.id(p.device)+"   ":"")+D.command(p.kind)
            enabled:!targetInFlight&&p.board.canControl&&(p.kind===5?p.rate!==p.board.factor:p.valid(p.device)&&(p.kind>2||p.allowed(p.fault)))
            onClicked:{if(p.kind===5)p.app.speedTo(p.rate);else p.app.action(p.kind,p.device,{fault:p.fault,layers:layers.value,seconds:seconds.value,mg:grams.value*1000},"commands")}
        }
        Type {x:16;y:parent.height-25;width:parent.width-32;px:13;color:Theme.ink3;text:!p.board.canControl?"当前控制通道不可用":submit.targetInFlight?"指令执行中，等待设备状态更新":p.kind!==5&&!p.device?"请选择目标设备":!submit.enabled?"当前状态不符合执行条件":""}
    }
}
