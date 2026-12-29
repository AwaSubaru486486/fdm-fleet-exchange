import QtQuick
import "Display.js" as D
import "FleetUi"

// One projection for all views. The bridge owns the actual
// measurements. Its rows can arrive in any order. Slot 0 always means 001.
Item {
    id: board
    visible: false
    property bool preview: bridge.preview
    readonly property var sample: preview ? bridge.previewData : ({})
    property double now: preview ? sample.now : Date.now()
    property int speed: 100
    property bool paused: false
    property int scenario: 0
    readonly property var scenarios:["正常运行","通信中断，状态待核实","模拟器异常退出","存储降级","遥测通道中断","控制通道中断","冷启动"]
    readonly property bool previewCtrl:preview&&[0,3,4].includes(scenario)
    readonly property bool previewDataOk:preview&&[0,3,5].includes(scenario)
    function setScenario(n) {
        if (!preview || n<0 || n>=scenarios.length) return
        scenario=n
        paused=false
        alarms=sample.alarms;commands=sample.commands;rules=sample.rules
        speed=100;now=sample.now;changeSerial=0
        reset()
        for (let i=0;i<100;i++) {
            if (n===6) machines.set(i,D.deviceRow(null,i+1))
            else if (n===1||n===2||n===4||n===5) machines.set(i,{
                offline:n===5||n===1||machines.get(i).offline,
                data_stale:n!==5||machines.get(i).data_stale, awaiting_first_beat:false
            })
        }
        if(n===6){alarms=[];commands=[];processTime=0}
        resetClock()
        selectedSeries();summarize()
    }
    // Run the isolated preview clock without starting any controller or database.
    function advancePreview(seconds, realSeconds){
        if(paused || !preview)return
        now+=(realSeconds??1)*1000
        if(!previewDataOk)return
        const step=seconds??speed/100
        processTime+=step*1000
        if(seconds===undefined)displayProcessTime=processTime
        for(let i=0;i<100;i++){
            const d=machines.get(i)
            if(d.device_state!==2||d.offline||d.data_stale||+d.sample_seq===0)continue
            const progress=D.val(d,8), remaining=D.val(d,9)
            if(progress===null||remaining===null)continue
            const newRemaining=Math.max(0,remaining-step)
            const next=remaining?Math.min(100,progress+(100-progress)*step/remaining):100
            const head=D.val(d,0),bed=D.val(d,1),grams=D.val(d,10),flow=D.val(d,5)
            const updated={progress_centi_pct:Math.round(next*100),remaining_time_s:newRemaining,
                sample_real_utc_ms:String(now),recv_real_utc_ms:String(now),process_time_ms:String(processTime)}
            if(d.total_layers>0)updated.current_layer=Math.max(1,Math.ceil(next*d.total_layers/100))
            if(grams!==null&&flow!==null)updated.filament_remaining_mg=Math.max(0,Math.round(grams*1000-flow*1000*step/60))
            if(head!==null)updated.hotend_temperature_centi_c=Math.round(head*100+9*Math.sin(processTime/1970+i))
            if(bed!==null)updated.bed_temperature_centi_c=Math.round(bed*100+3*Math.cos(processTime/1430+i))
            if(!newRemaining){updated.device_state=1;updated.job_id="0";updated.field_states=d.field_states|(3<<24)}
            machines.set(i,updated)
            if(bridge.selectedDevice===i+1 && selectedCurve.t.length){
                selectedCurve={t:selectedCurve.t.slice(-239).concat([now]),
                    hot:selectedCurve.hot.slice(-239).concat([D.val(d,0)]),bed:selectedCurve.bed.slice(-239).concat([D.val(d,1)])}
            }
        }
        summarize()
    }
    property var fleet: machines
    property int printing: 0
    property int idle: 0
    property int unacked: 0
    property int pending: 0
    property var queue: []
    property var zones: []
    property var alarms: []
    property var commands: []
    property var rules: []
    property var selectedCurve: ({t:[],hot:[],bed:[]})
    property bool loaded: false
    property int revision: 0
    property double processTime: 0
    // Keep the readout independent of the 100-device refresh. Carry partial
    // process seconds through rate changes instead of restarting a timer.
    property double displayProcessTime: 0
    property double localTime: Date.now()
    property double lastTick: -1
    property double partialProcess: 0
    property double partialSample: 0
    property real clockRate: 0
    readonly property real requestedRate: preview ? (paused || !previewDataOk ? 0 : speed/100)
                                                  : (bridge.health.dataReady ? factor/100 : 0)
    function resetClock(){
        lastTick=bridge.elapsedMs()
        clockRate=requestedRate
        partialSample=partialProcess=0
        displayProcessTime=processTime
    }
    function tick(){
        if(lastTick<0)return
        const stamp=bridge.elapsedMs(),elapsed=stamp-lastTick
        lastTick=stamp
        localTime=Math.floor(Date.now()/1000)*1000
        partialProcess+=elapsed*clockRate
        const steps=Math.floor(partialProcess/1000)
        partialProcess-=steps*1000
        if(preview) {
            displayProcessTime+=steps*1000
            if(!paused)partialSample+=elapsed
            const samples=Math.floor(partialSample/1000)
            if(samples>0){
                partialSample-=samples*1000
                advancePreview((displayProcessTime-processTime)/1000,samples)
            }
        } else {
            // Follow received telemetry only. Never invent newer measurements
            // on a stalled or disconnected feed. Re-anchor on batch changes.
            if(!displayProcessTime || displayProcessTime>processTime ||
                    processTime-displayProcessTime>Math.max(1,clockRate)*2000)
                displayProcessTime=processTime
            else if(steps)displayProcessTime=Math.min(processTime,displayProcessTime+steps*1000)
            now=localTime
        }
    }
    onRequestedRateChanged: { tick();clockRate=requestedRate }
    property int changeSerial: 0
    readonly property string batch: preview ? sample.batchId : bridge.health.batchId
    readonly property bool canControl: preview ? !paused&&previewCtrl&&scenario!==3 : bridge.ready && bridge.health.canDispatch && !bridge.busy
    readonly property bool canChangeSpeed: {
        void bridge.inFlightRevision
        return canControl && (preview || !bridge.commandInFlight(0,5,""))
    }
    readonly property int factor: preview ? speed : bridge.health.speed
    readonly property var stats: preview ? sample.stats : bridge.results.statistics?.details || ({})
    readonly property var extensionResult: preview ? ({}) : (bridge.results.extension || ({}))
    readonly property var extensionReport: preview ? null : (extensionResult.state === "Ready" ? (extensionResult.details || null) : extensionResult.state === "Loading" ? (extensionResult.lastDetails || null) : null)
    readonly property var extensionMeta: preview ? null : (extensionResult.state === "Ready" ? ({generation: extensionResult.generation || "", fromUtcMs: extensionResult.fromUtcMs || "", toUtcMs: extensionResult.toUtcMs || "", elapsedMs: extensionResult.elapsedMs || ""}) : extensionResult.state === "Loading" ? (extensionResult.lastMeta || null) : null)
    ListModel { id: machines }
    function machine(id) { return loaded && id > 0 && id <= 100 ? machines.get(id-1) : null }
    function rule(id,device) {
        return rules.find(r=>r.ruleId===id && r.deviceId===device)
            || rules.find(r=>r.ruleId===id && !r.deviceId)
    }
    function alarmTitle(a) { return a ? D.ruleName(rule(a.ruleId,a.deviceId)) : "—" }
    function reset() {
        loaded=false
        for(let i=0;i<100;i++) {
            const dev=preview ? sample.devices[i] : D.deviceRow(null,i+1)
            if(i<machines.count) machines.set(i,dev)
            else machines.append(dev)
        }
        loaded=true
        processTime=preview?+machines.get(0).process_time_ms:0
        resetClock()
        summarize()
    }
    function reload(first,last) {
        if(preview || !loaded)return
        for(let i=first;i<=last;i++) {
            const row=bridge.devices.get(i)
            if(row.deviceId<1 || row.deviceId>100)continue
            machines.set(row.deviceId-1,D.deviceRow(row,row.deviceId))
            if(+row.processMs>processTime) processTime=+row.processMs
        }
        Qt.callLater(summarize)
    }
    function summarize() {
        if(!loaded)return
        const z=[], q=[]
        let total=0,pr=0,idleCount=0,urgent=0,offlineCount=0
        for(let k=0;k<4;k++)z.push({fault:0,offline:0,printing:0,unacked:0})
        for(let j=0;j<100;j++)if(machines.get(j).offline)offlineCount++
        for(let i=0;i<100;i++) {
            const d=machines.get(i), area=z[Math.floor(i/25)]
            const fault=d.active_fault_mask, n=d.unacknowledged_count, sev=d.highest_unacknowledged
            if(d.device_state===2){pr++;area.printing++}
            if(d.device_state===1)idleCount++
            if(fault)area.fault++
            if(d.offline)area.offline++
            total+=n
            area.unacked+=n
            const priority=Math.max(fault?3:0,n?sev+1:0,d.offline?2:d.data_stale&&!d.awaiting_first_beat?1:0)
            if(!priority || (offlineCount>50 && priority<3))continue
            const a=alarms.find(r=>r.deviceId===i+1 && r.batchId===batch && !r.acknowledged)
            const f=D.faults(d)
            if(priority>1)urgent++
            q.push({id:i+1,level:priority,stamp:a?+a.raisedUtcMs:0,icon:f.length?f[0].icon:d.offline?"link-off":d.data_stale?"clock":"nav-alarms",
                title:f.length?f[0].label+(f.length>1?" +"+(f.length-1):d.offline?" 离线":""):d.offline?"离线":a?alarmTitle(a):d.data_stale?"数据过期":"未确认告警",
                sev:n?sev:-1,fault:!!fault,off:d.offline})
        }
        q.sort((a,b)=>b.level-a.level || (a.stamp||Infinity)-(b.stamp||Infinity) || a.id-b.id)
        if(JSON.stringify(z)!==JSON.stringify(zones))zones=z
        if(JSON.stringify(q)!==JSON.stringify(queue))queue=q
        pending=urgent;unacked=total;printing=pr;idle=idleCount;revision++
    }
    function selectedSeries() {
        const id=bridge.selectedDevice
        if(preview) {
            const c=id?sample.curves[id-1]:null
            selectedCurve=c?{t:c.hot.map((v,i)=>c.utc+i*1000),hot:c.hot,bed:c.bed}:{t:[],hot:[],bed:[]}
            return
        }
        const t=[],hot=[],bed=[]
        for(let i=0;i<bridge.curve.rowCount();i++){
            const p=bridge.curve.get(i)
            if(p.gapBefore && t.length){t.push(+p.sampleUtcMs-1);hot.push(null);bed.push(null)}
            t.push(+p.sampleUtcMs);hot.push(p.hotend.valid?p.hotend.value/100:null);bed.push(p.bed.valid?p.bed.value/100:null)
        }
        selectedCurve={t,hot,bed}
    }
    function liveCommands() {
        if(preview)return
        const list=[],seen={}
        for(let i=bridge.commands.rowCount()-1;i>=0;i--){
            const c=bridge.commands.get(i)
            list.push(c)
            if(c.cmdId!=="0")seen[c.batchId+"|"+c.cmdId]=true
        }
        for(const c of (bridge.results.commands?.rows || []))if(!seen[c.batchId+"|"+c.cmdId])list.push(c)
        commands=list
    }
    function acknowledge(a) {
        if(!a||a.acknowledged)return false
        if(!preview)return bridge.acknowledge(a.batchId,a.eventId)
        alarms=alarms.map(r=>r.batchId===a.batchId&&r.eventId===a.eventId?Object.assign({},r,{acknowledged:true}):r)
        const d=machine(a.deviceId)
        if(d && a.batchId===batch) {
            const other=alarms.filter(r=>r.batchId===batch&&r.deviceId===a.deviceId&&!r.acknowledged)
            machines.set(a.deviceId-1,{unacknowledged_count:other.length,highest_unacknowledged:other.reduce((m,r)=>Math.max(m,r.severity),0)})
        }
        summarize()
        return true
    }
    function simulate(kind,id,params) {
        if(!preview||!canControl)return false
        const d=machine(id)
        if(kind===5)speed=params.speed
        else if(!d)return false
        else if(kind<=2){
            const mask=kind===1 ? d.active_fault_mask|params.fault : d.active_fault_mask & ~params.fault
            machines.set(id-1,{active_fault_mask:mask,device_state:mask?4:d.job_id!=="0"?2:1})
        } else if(kind===3)machines.set(id-1,{device_state:2,job_id:String(1001+changeSerial),current_layer:1,
                    total_layers:params.layers,progress_centi_pct:0,remaining_time_s:params.layers*params.seconds,field_states:d.field_states & ~(3<<24)})
        else if(kind===4)machines.set(id-1,{device_state:d.active_fault_mask?4:1,job_id:"0",current_layer:0,
                    total_layers:0,progress_centi_pct:0,remaining_time_s:0,field_states:d.field_states|(3<<24)})
        commands=[{cmdType:kind,deviceId:id,issuedUtcMs:String(now),cmdId:"P"+(++changeSerial),batchId:batch,
            lifecycle:2,archiveStatus:-1,execStatus:1,hasEvidence:true,params:params,detail:"模拟预览，未写入设备"}].concat(commands)
        summarize()
        return true
    }
    Component.onCompleted: {
        if(preview){alarms=sample.alarms;commands=sample.commands;rules=sample.rules}
        reset()
        if(!preview) reload(0,bridge.devices.rowCount()-1)
    }
    Timer { interval:board.clockRate>1?24:60;running:true;repeat:true;onTriggered:board.tick() }
    Connections {
        target:bridge.devices
        function onModelReset(){board.reset()}
        function onRowsInserted(parent,first,last){board.reload(first,last)}
        function onDataChanged(start,end,roles){board.reload(start.row,end.row)}
    }
    Connections {
        target:bridge.commands
        function onRowsInserted(){Qt.callLater(board.liveCommands)}
        function onDataChanged(){Qt.callLater(board.liveCommands)}
    }
    Connections {
        target:bridge.curve
        function onRowsInserted(){Qt.callLater(board.selectedSeries)}
        function onModelReset(){Qt.callLater(board.selectedSeries)}
    }
    Connections {
        target:bridge
        function onSelectionChanged(){board.selectedSeries()}
        function onResultsChanged(){
            if(board.preview)return
            const r=bridge.results
            if(r.alarms?.state==="Ready" && board.lastAlarms!==r.alarms.generation){
                board.lastAlarms=r.alarms.generation
                board.alarms=r.alarms.rows.slice().sort((a,b)=>b.raisedUtcMs-a.raisedUtcMs)
                Qt.callLater(board.summarize)
            }
            if(r.rules?.state==="Ready" && board.lastRules!==r.rules.generation){
                board.lastRules=r.rules.generation
                board.rules=r.rules.rows
                Qt.callLater(board.summarize)
            }
            if(r.commands?.state==="Ready")board.liveCommands()
        }
    }
    property string lastAlarms: ""
    property string lastRules: ""
}
