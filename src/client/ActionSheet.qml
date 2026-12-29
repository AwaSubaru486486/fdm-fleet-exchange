import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D

FleetDialog {
    id: sheet
    required property var app
    property int kind:0
    property int number:0
    property var target: ({})
    property var args: ({})
    property int bit:0
    property string origin:""
    property bool submitting:false
    readonly property var d:app.board.machine(number)
    readonly property var bits:[1,8,16,32]
    readonly property var choices: bits.filter(f=>kind===1 ? !(d?.active_fault_mask&f) : !!(d?.active_fault_mask&f))
    objectName:"deviceAction"
    anchors.centerIn:parent
    modal:true;focus:true
    width:430
    title:D.id(number)+"  "+D.command(kind)
    function targetInFlight(k,id,detail){
        void bridge.inFlightRevision
        if(app.board.preview)return false
        return bridge.commandInFlight(id,k,detail===undefined||detail===null?"":String(detail))
    }
    function begin(k,id,p,from){
        if(visible||!app.board.canControl)return
        const checkDetail=k<=2?(p.fault||0):k===4?(app.board.machine(id)?.job_id||""):""
        if(targetInFlight(k,id,checkDetail)){app.toast("同目标指令执行中，等待设备状态更新");return}
        kind=k;number=id;args=p;origin=from;submitting=false
        target={deviceId:id,batchId:app.board.batch}
        bit=p.fault||choices[0]||0
        if(k===4)args={jobId:d?.job_id||"0"}
        layers.value=p.layers||120;seconds.value=p.seconds||45;grams.value=Math.round((p.mg||220000)/1000)
        if(from==="commands" && (k===2 || k===3)){submit();return}
        open()
    }
    function submit(){
        if(submitting || !app.board.canControl || !d || target.batchId!==app.board.batch){
            app.toast("操作目标已变更，请重新核对");close();return
        }
        const detail=kind<=2?bit:kind===4?(args.jobId||""):""
        if(targetInFlight(kind,number,detail)){
            app.toast("同目标指令执行中，等待设备状态更新");close();return
        }
        submitting=true
        const p={layers:layers.value,seconds:seconds.value,mg:grams.value*1000,fault:bit,jobId:args.jobId}
        let ok=false
        if(kind===4 && (d.job_id!==p.jobId||d.offline||d.data_stale||!+p.jobId))app.toast("任务或设备状态已变更")
        else if((kind===1||kind===2)&&!choices.includes(bit))app.toast("故障状态已变更")
        else if(kind===3 && d.device_state!==1)app.toast("仅空闲设备可插入任务")
        else if(app.board.preview)ok=app.board.simulate(kind,number,p)
        else {
            if(kind===1)ok=bridge.requestInjectFault(target,bit)
            if(kind===2)ok=bridge.requestClearFault(target,bit)
            if(kind===3)ok=bridge.requestInsertJob(target,p.layers,p.seconds,p.mg)
            if(kind===4)ok=bridge.requestCancelJob(target,p.jobId)
            if(!ok)app.toast(bridge.message)
        }
        if(ok && app.board.preview)app.toast("模拟预览 · "+D.command(kind)+"已完成")
        close()
    }
    contentItem:Column {
        spacing:12
        Type {visible:sheet.kind===1||sheet.kind===2;text:"故障类型";color:Theme.ink2}
        Picker {
            visible:sheet.kind===1||sheet.kind===2;enabled:sheet.origin!=="commands"
            width:390;model:sheet.choices.map(v=>D.faultName(v));currentIndex:sheet.choices.indexOf(sheet.bit)
            onActivated:i=>sheet.bit=sheet.choices[i]
        }
        Row {visible:sheet.kind===3;Type{width:160;height:34;text:"总层数"}FleetSpin{id:layers;editable:true;from:1;to:5000}}
        Row {visible:sheet.kind===3;Type{width:160;height:34;text:"每层时长（秒）"}FleetSpin{id:seconds;editable:true;from:1;to:3600}}
        Row {visible:sheet.kind===3;Type{width:160;height:34;text:"预计耗材（克）"}FleetSpin{id:grams;editable:true;from:1;to:4000}}
        Label {
            width:390;wrapMode:Text.Wrap;color:Theme.ink2;font.pixelSize:14
            text:sheet.kind===4?"取消任务 "+sheet.args.jobId+" 后无法恢复。":sheet.kind===1?"故障注入后设备将暂停正常运行。":sheet.kind===2?"清除所选故障标记。":"计划工艺时长 "+D.duration(layers.value*seconds.value)
        }
        Type {visible:!!sheet.d?.offline;text:"设备心跳离线，请核实现场状态。";color:Theme.warn}
    }
    footer:DialogButtonBox {
        background:Item {}
        padding:12; spacing:8
        Tool {text:"返回";outline:true;onClicked:sheet.close()}
        Tool {text:D.command(sheet.kind);primary:true;enabled:!sheet.submitting&&sheet.app.board.canControl&&!sheet.targetInFlight(sheet.kind,sheet.number,sheet.kind<=2?sheet.bit:sheet.kind===4?(sheet.args.jobId||""):"");onClicked:sheet.submit()}
    }
}
