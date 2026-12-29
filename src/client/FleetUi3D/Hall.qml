import QtQuick
import QtQuick.Controls
import FleetStage3D 1.0
import "../FleetUi"
import "../Display.js" as D
import "DialMath.js" as Dial
import ".."

Item {
    id: stage
    readonly property alias backdrop: view
    required property var app
    required property var host
    property bool standalone: false
    property bool opening: false
    property real drawing: 1
    readonly property bool openingActive: drawing < 1
    function skipOpening() {
        if(!openingActive)return
        reveal.stop()
        drawing=1
        renderPose()
    }
    NumberAnimation {
        // The opening shader already eases the linework and lighting separately.
        id:reveal;target:stage;property:"drawing";to:1;duration:5000
        easing.type:Easing.Linear
    }
    readonly property var board: app.board
    readonly property bool running: visible && app.activeView && (standalone ? app.page===6 && app.module===7 : app.page===0)
    property bool ready: false
    property alias rigControl: rig
    readonly property bool atTop: rig.atTop
    readonly property string cameraMode: rig.mode
    property int fps: 0
    property int tier: 0
    property real internalScale: 1
    property string rendererName: ""
    property bool wantDial: standalone
    // Dissolve at the common top projection, never during seat motion.
    property real blend: standalone ? 1 : 0
    property real dial: standalone ? 1 : 0
    property string phase: "idle"
    property string destination: ""
    property var occluded: []
    property var pinned: null
    readonly property var mark: pinned || input.tower
    property int openDoor: 0
    property real door: 0
    property int spoolId: 0
    property real spool: 0
    property int bedId: 0
    property int bedSerial: 0
    property int lastRevision: -1
    readonly property bool throttled: ready && !openingActive && !Window.active && phase==="idle" && rig.settled
                                      && !Theme.transitioning && !doorTravel.running && !spoolTurn.running
                                      && !cruise && !input.pressed
    property double lastClockSample: 0
    property double previousNow: -1
    property int afterFocus: 0
    property string cruise: ""
    property int stopIndex: 0
    property real quiet: 0
    property real clock: 0
    property real driftStart: -1
    property bool built: false
    readonly property bool calm: !Theme.animated
    function prepareTop() {
        skipOpening()
        cross.stop(); formation.stop()
        wantDial=false; phase="idle"; destination=""; dial=0; blend=0
        rig.toTop(0)
        renderPose()
    }
    function toggleTop(){
        skipOpening()
        stopTour()
        if(wantDial || blend>0 || phase!=="idle"){changeScene(false,"top");return}
        if(rig.atTop)pano()
        else {destination=""; rig.toTop()}
    }
    function pano(ms) {
        skipOpening()
        destination=""
        if(phase!=="idle"){changeScene(wantDial,"pano");return}
        if(wantDial)rig.dialPose("pano",ms??1300)
        else rig.toPano(ms??1100)
    }
    function approachStation(id) {
        if(!id || standalone || phase!=="idle")return
        skipOpening()
        stopTour()
        if(wantDial)rig.dialPose("approach",1060,id,.04)
        else rig.approachMachine(id,1060)
    }
    function focusStation(id) {
        skipOpening()
        if(!id)return
        if(phase!=="idle"){afterFocus=id;return}
        if(wantDial)rig.dialPose("focus",1500,id,.05)
        else rig.focusMachine(id)
    }
    function back() {
        stopTour()
        if(pinned){pinned=null;return true}
        if(rig.mode==="focus"||rig.mode==="approach"||rig.mode==="tower"||(wantDial && rig.mode!=="pano")){pano();return true}
        if(wantDial){if(bridge.selectedDevice)bridge.selectDevice(0);else changeScene(false,"pano");return true}
        return false
    }
    function alignForPlane(){changeScene(false,"plane")}
    function changeScene(to,target) {
        if(standalone)return
        skipOpening()
        stopTour()
        cross.stop(); formation.stop()
        destination=target||"pano"; afterFocus=0; pinned=null; input.tower=null
        input.hoveredId=0; app.pointed=0
        wantDial=to
        if(to) {
            if(blend===1){unfold();return}
            phase="align"
            if(rig.atTop)handoff(true)
            else rig.toTop(850)
        } else if(blend===1 && (dial>0 || !rig.atTop)) {
            phase="fold"
            const part=Math.max(.15,dial)
            moveFormation(0,2050*part)
            rig.toTop(2000*part)
            settle()
        } else if(blend>0)handoff(false)
        else finishHall()
    }
    function handoff(to) {
        phase=to?"mixIn":"mixOut"
        cross.from=blend;cross.to=to?1:0
        cross.duration=calm?0:Math.round((to?260:280)*Math.abs(cross.to-blend))
        if(!cross.duration){blend=cross.to;if(to)unfold();else finishHall()}
        else cross.start()
    }
    function moveFormation(target,ms){
        formation.from=dial;formation.to=target
        formation.duration=calm?0:Math.round(ms)
        if(!formation.duration)dial=target
        else formation.start()
    }
    function unfold(){
        phase="unfold"
        const part=Math.max(.15,1-dial)
        moveFormation(1,3100*part)
        rig.dialPose("pano",3400*part,0,.10)
        settle()
    }
    function finishHall(){
        phase="idle"
        const dest=destination;destination=""
        if(dest==="plane"){
            if(rig.atTop)host.settlePlane()
            else {destination="plane";rig.toTop(620)}
        } else if(dest==="top"){if(!rig.atTop)rig.toTop(620)}
        else if(afterFocus){const id=afterFocus;afterFocus=0;focusStation(id)}
        else rig.toPano(1100)
    }
    function settle(){
        if(!rig.settled || formation.running || cross.running)return
        if(phase==="align" && rig.atTop)handoff(true)
        else if(phase==="fold" && rig.atTop && dial===0)handoff(false)
        else if(phase==="unfold" && dial===1){
            phase="idle";destination=""
            if(afterFocus){const id=afterFocus;afterFocus=0;focusStation(id)}
        } else if(phase==="idle" && destination==="plane" && rig.atTop) {
            destination="";host.settlePlane()
        }
    }
    function manual(){
        skipOpening()
        stopTour();quiet=0
        if(!standalone && host.stage==="align")host.manualView()
        destination=""
    }
    function touch(id,part){
        if(!id||rig.mode!=="focus"||rig.focusedId!==id||wantDial||rig.focusDistance>9)return
        if(part==="spool"){spoolId=id;spoolTurn.restart();return}
        if(part==="bed"){bedId=id;bedSerial++;return}
        if(part!=="door")return
        // Reverse the intended motion, including a second click during the
        // first half of the swing. Always depart from the displayed angle.
        const closing=openDoor===id && doorTravel.to===1
        doorTravel.stop()
        if(openDoor!==id){openDoor=id;door=0}
        doorTravel.to=closing?0:1
        const remaining=Math.abs(doorTravel.to-door)
        if(calm||remaining<.001){door=doorTravel.to;renderPose();return}
        doorTravel.duration=Math.round(820*Math.sqrt(remaining))
        doorTravel.start()
    }
    NumberAnimation {id:cross; target:stage;property:"blend";onFinished:if(stage.wantDial)stage.unfold();else stage.finishHall()}
    NumberAnimation {id:formation;target:stage;property:"dial";onFinished:stage.settle()}
    NumberAnimation {id:doorTravel;target:stage;property:"door";easing.type:Easing.OutBack;easing.overshoot:.48}
    NumberAnimation {id:spoolTurn;target:stage;property:"spool";from:0;to:1;duration:stage.calm?0:1300;easing.type:Easing.OutCubic}
    function renderPose() {
        if(!built||width<=0||height<=0)return
        if(board.loaded && lastRevision!==board.revision) {
            lastRevision=board.revision
            const rows=[]
            for(let i=1;i<=100;i++){
                const d=board.machine(i)
                rows.push([d.device_state,d.active_fault_mask,d.unacknowledged_count,d.highest_unacknowledged,
                           d.offline,d.data_stale||d.awaiting_first_beat,(D.val(d,8)||0)/100,
                           (D.val(d,3)||0)/100,D.val(d,10)||0,D.val(d,0)||0,D.val(d,1)||0])
            }
            view.devices(rows,lastRevision,board.preview)
        }
        if(previousNow!==board.now) {previousNow=board.now;lastClockSample=clock}
        if(!openingActive && app.prefs.drift && !calm && !wantDial && rig.settled && rig.mode==="pano"){
            if(driftStart<0)driftStart=clock
            rig.driftPanorama(clock-driftStart)
        } else driftStart=-1
        view.present(rig.pose(),{shift:(host.leftInset-host.rightInset)/width,blend:blend,morph:dial,
            standalone:standalone,opening:drawing,throttled:throttled,changing:openingActive||phase!=="idle"||!rig.settled||Theme.transitioning,quality:app.prefs.quality,
            k:Theme.k,focus:rig.focusedId,selected:standalone?0:bridge.selectedDevice,hovered:input.hoveredId,
            doorId:openDoor,door:door,spoolId:spoolId,spool:spool,bedId:bedId,bedSerial:bedSerial,
            row:mark?.row??-1,col:mark?.col??-1,pinned:!!pinned,now:board.now+(calm||board.paused?0:Math.min(999,(clock-lastClockSample)*1000)),animated:!calm})
    }
    Component.onCompleted: {
        built=true
        if(standalone){
            dial=calm?1:0
            rig.dialPose("pano",0)
            if(!calm)rig.fly({el:Math.PI/3},0)
        }
        else if(opening) {
            drawing=calm?1:0
            rig.toPano(0)
        } else rig.toTop(0)
        renderPose()
    }
    CameraRig {
        id:rig;objectName:"fleetCamera"
        viewWidth: Math.max(1,stage.width);viewHeight:Math.max(1,stage.height)
        insetLeft:stage.host.leftInset;insetRight:stage.host.rightInset
        damping:stage.app.prefs.damping;inertia:stage.app.prefs.inertia
        dialWorld:stage.blend===1
        inAisle:stage.cruise==="aisle"
        autoAdvance:false; reducedMotion:stage.calm
        onClearing:id=>{stage.occluded=id&&!dialWorld?blockers(id):[];view.occlusion(stage.occluded)}
        onMoveSettled:stage.settle()
    }
    StageSurface {
        id:view;anchors.fill:parent;objectName:"nativeStage"
        onFrameReady:(renderer,level)=>{
            stage.rendererName=renderer;stage.tier=level;stage.ready=true
            if(stage.openingActive && !reveal.running)reveal.start()
            if(stage.standalone && stage.dial===0){
                stage.phase="unfold"
                stage.moveFormation(1,2600);rig.dialPose("pano",2800)
            }
        }
        onMeasured:(rate,level,factor)=>{stage.fps=rate;stage.tier=level;stage.internalScale=factor}
        onUnavailable:reason=>{stage.host.failed()}
    }
    Timer {
        interval:100; repeat:true; running:stage.running && stage.built && stage.throttled
        onTriggered:{stage.clock+=.1;stage.renderPose()}
    }
    FrameAnimation {
        running:stage.running && stage.built && !stage.throttled
        onTriggered:{
            const dt=Math.min(.07,frameTime)
            stage.clock+=dt;stage.quiet+=dt
            if(!rig.settled)rig.advance(dt)
            if(stage.wantDial && rig.mode==="pano" && rig.settled && !stage.calm &&
                (stage.cruise==="orbit" || stage.app.prefs.drift) && stage.quiet>2)
                rig.rotate(dt*(stage.cruise==="orbit"?.05:.028)*Math.min(1,(stage.quiet-2)/5))
            stage.renderPose()
        }
    }
    CameraInput {
        id:input;anchors.fill:parent;rig:rig;hidden:stage.occluded
        enabled:stage.phase==="idle"
        doorAmount:stage.openDoor===rig.focusedId?stage.door:0
        onPartClicked:(id,part)=>stage.touch(id,part)
        onPressed:mouse=>{
            if(input.overPanel(mouse.x))return
            stage.skipOpening()
            stage.stopTour()
        }
        onManipulating:stage.manual()
        onHoveredIdChanged:if(!stage.standalone)stage.app.pointed=hoveredId
        onTowerClicked:twice=>{
            if(twice)rig.dialPose("tower",1500)
            else stage.pinned=stage.pinned?.col===tower.col?null:tower
        }
        onMachineClicked:id=>{
            stage.pinned=null
            if(!stage.standalone && !(id && rig.mode==="focus" && id===rig.focusedId)){
                bridge.selectDevice(id)
                if(id)stage.approachStation(id)
                else if(rig.mode==="approach")stage.pano()
            }
        }
        onMachineDoubleClicked:id=>{
            if(!id)return
            if(!stage.standalone)bridge.selectDevice(id)
            stage.focusStation(id)
        }
    }
    function stopTour(){
        if(cruise==="aisle" && !rig.settled) rig.stopMotion()
        cruise="";quiet=0;tour.stop()
    }
    function startTour(kind) {
        stopTour();cruise=kind;stopIndex=0
        if(kind!=="queue")bridge.selectDevice(0)
        if(kind==="orbit")pano(2000)
        else tourStep()
    }
    function tourStep(){
        if(!running||!cruise)return
        const n=stopIndex++
        if(cruise==="queue") {
            const q=board.queue
            if(!q.length){stopTour();pano();return}
            const id=q[n%q.length].id
            bridge.selectDevice(id);focusStation(id);tour.interval=5600
        } else if(cruise==="zones"){
            if(n%5===4)pano(2600)
            else rig.toTop(2200,n%5)
            tour.interval=6200
        } else {
            const leg=Dial.route(n)
            rig.fly(leg.pose,leg.ms/.72);tour.interval=leg.ms
        }
        tour.restart()
    }
    Timer {id:tour;onTriggered:stage.tourStep()}
    onRunningChanged:if(!running && built)stopTour()
    onCalmChanged:if(calm && built){
        skipOpening()
        if(doorTravel.running){doorTravel.stop();door=doorTravel.to;renderPose()}
        if(phase==="idle")return
        if(standalone){formation.stop();dial=1;rig.dialPose("pano",0)}
        else changeScene(wantDial,destination)
    }
    function readout(t) {
        if(!board.preview)return ["24 小时产量 · 待接入历史数据","当前设备状态"]
        if(t){
            const id=Dial.device(t.col),row=t.row
            const stamp=(Math.floor(board.sample.now/600000)-143+row)*600000
            const code=board.sample.raster[(id-1)*144+row]
            return [D.id(id)+" 号 · "+D.time(stamp),["无数据","空闲","打印中","故障","暂停","停止中","无读数"][code]+(pinned?" · 已固定":"")]
        }
        const hr=board.sample.hours, high=hr.reduce((a,b)=>b.completed>a.completed?b:a)
        return ["24 小时完成 "+hr.reduce((s,h)=>s+h.completed,0)+" 件","产量峰值 "+new Date(high.t0).getHours()+" 时 · "+high.completed+" 件"]
    }
    Item {
        id:towerReadout
        opacity:stage.phase==="idle" && stage.wantDial ? 1:0;visible:opacity>0
        Behavior on opacity {NumberAnimation{duration:stage.calm?0:180}}
        x:stage.host.leftInset+16;y:12;width:Math.max(184,readings.width+16);height:readings.height+12
        // The tower can be directly behind the readout at close range.
        // Give the text a stable contrast without another scene capture.
        Rectangle {
            anchors.fill:parent;radius:10;color:Theme.alpha(Theme.surface,.81)
            GlassFilm {anchors.fill:parent;radius:parent.radius}
        }
        Column {
            id:readings
            x:8;y:8;spacing:5
            readonly property var textLines:stage.readout(stage.mark)
            Type {px:18;medium:true;text:parent.textLines[0]}
            Type {px:13;text:parent.textLines[1];color:Theme.ink2}
            Tool {text:"图例";px:12;onClicked:legend.open()}
        }
    }
    Row {
        opacity:Math.min(1,Math.max(0,(stage.drawing-.69)/.24))
        enabled:opacity>.5
        id:stageDock
        x:stage.host.leftInset+16;y:stage.height-height-16;spacing:8
        Rectangle {
            width:134;height:36;color:"transparent"
            Glass {anchors.fill:parent;scene:view;originX:stageDock.x+parent.x;originY:stageDock.y;radius:10;veil:.53}
            Row {x:4;y:3;spacing:2
                Tool {glyph:"home";hint:"全景 (H)";onClicked:{stage.stopTour();stage.pano()}}
                Tool {glyph:"plan";hint:"正俯视";enabled:stage.phase==="idle";onClicked:{stage.stopTour();if(stage.wantDial)rig.dialPose("dialTop",1000);else rig.toTop()}}
                Tool {glyph:"focus";hint:"设备近景";onClicked:stage.app.workshop.focusDevice();enabled:!stage.standalone}
                Tool {glyph:stage.wantDial?"nav-history":"info";hint:stage.wantDial?"产量塔近景":"图例"
                    enabled:stage.phase==="idle";onClicked:if(stage.wantDial)rig.dialPose("tower",1500);else legend.open()}
            }
        }
        Rectangle {
            width:control.width+12;height:36;color:"transparent";visible:!stage.standalone
            Glass {anchors.fill:parent;scene:view;originX:stageDock.x+parent.x;originY:stageDock.y;radius:10;veil:.53}
            Row {id:control;x:6;y:5;spacing:6
                Strip {objectName:"sceneSwitch";options:["厂房","表盘","近景"];cell:49;height:26;px:13
                    current:stage.wantDial?1:rig.mode==="focus"?2:0
                    onPicked:i=>{
                        stage.stopTour()
                        if(i===2)stage.app.workshop.focusDevice()
                        else if((i===1)!==stage.wantDial)stage.changeScene(i===1,"pano")
                        else if(stage.phase==="idle")stage.pano()
                    }}
                Tool {text:stage.cruise?"停止":"巡航";height:26;px:13;selected:!!stage.cruise;enabled:stage.phase==="idle"
                    onClicked:if(stage.cruise)stage.stopTour();else tours.open()}
            }
        }
    }
    FleetPopup {
        id:tours;x:stage.host.leftInset+158;y:stage.height-height-60;padding:6
        contentItem:Column {
            Repeater {
                model:stage.wantDial?["待处理设备","环绕产量塔"]:["待处理设备","沿过道巡航","分区俯视"]
                Tool {required property int index;required property string modelData
                    text:modelData;width:128
                    onClicked:{tours.close();stage.startTour(index===0?"queue":stage.wantDial?"orbit":index===1?"aisle":"zones")}}
            }
        }
    }
    FleetPopup {
        id:legend;x:stage.host.leftInset+16;y:stage.height-height-60;padding:16
        contentItem:Column {spacing:8
            Repeater {model:stage.wantDial?(board.preview?["每层 10 分钟，每列对应一台设备","亮部为打印时段，红色为故障时段","金点表示任务完成","外圈刻度表示 24 小时，柱高表示每小时产量"]:["当前表盘展示实时设备状态","24 小时产量塔待接入历史栅格"]):
                ["红色灯塔      物理故障","机位外框      未确认告警","长虚线          心跳离线","短点线          数据过期或等待首拍"]
                Type {required property var modelData;text:modelData}}
        }
    }
}
