import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D

Rectangle {
    id:p
    required property var app
    property var board:app.board
    property int period:3
    property int scope:0
    property int device:1
    property double updated:0
    property var result:bridge.preview?({}):bridge.results.statistics||({})
    readonly property bool unsupportedScope:!bridge.preview&&scope>0&&scope<=4
    readonly property bool missingBatch:!bridge.preview&&period===2&&!D.hasBatch(board.batch)
    readonly property bool blockedLive:unsupportedScope||missingBatch
    function matchesResult(res){
        if(!res||res.state!=="Ready")return false
        const f=res.filter||{}
        const wantDev=scope===5?device:0
        if(Number(f.deviceId||0)!==wantDev)return false
        if(period===2)return String(f.batchId||"")===board.batch
        return !f.batchId
    }
    readonly property int sourceIndex:scope===5?4+device:scope
    property var hours:bridge.preview ? board.sample.periods[sourceIndex].map((a,i)=>({
        t0:board.sample.hours[i].t0,completed:a[0],canceled:a[1],consumed_mg:a[2],faults:a[3],printing_ms:a[4],
        observed_ms:a[5],util:a[5]?a[4]/a[5]:0,fault_by:a[6]})).slice(-[1,8,5,24][period]):[]
    property var summary:bridge.preview?(period===3&&scope===0?board.sample.stats:aggregate()):(blockedLive||!matchesResult(result)?({}):(result.details||({})))
    readonly property var included: board.alarms.filter(a=>(scope===0||(scope===5?device===a.deviceId:scope-1===D.zone(a.deviceId)))
        && (period===2?a.batchId===board.batch:+a.raisedUtcMs>=updated-[1,8,5,24][period]*3600000))
    property var durations: included.filter(a=>a.phase===1&&+a.endedUtcMs>+a.raisedUtcMs&&+a.raisedUtcMs>=updated-[1,8,5,24][period]*3600000)
    property var recovery:durations.map(a=>(a.endedUtcMs-a.raisedUtcMs)/1000).sort((a,b)=>a-b)
    property int pad:app.margin
    readonly property real util:+summary.observedMs>0?summary.printingMs/summary.observedMs:-1
    readonly property real total:(+summary.completedJobs||0)+(+summary.canceledJobs||0)
    property var ratios:calculateStations()
    color:Theme.surface
    function aggregate(){
        const sum=k=>hours.reduce((x,h)=>x+(+h[k]||0),0)
        const ids={HotendOverTemperature:1,BedOverTemperature:2,NozzleClog:4,FilamentRunout:8,HeaterFailure:16,MotorStall:32}
        const top=Object.keys(ids).map(k=>({fault:ids[k],count:hours.reduce((n,h)=>n+(h.fault_by[k]||0),0)}))
            .filter(a=>a.count).sort((a,b)=>b.count-a.count).slice(0,5)
        return {printingMs:sum("printing_ms"),observedMs:sum("observed_ms"),completedJobs:sum("completed"),canceledJobs:sum("canceled"),faultEvents:sum("faults"),consumedMg:sum("consumed_mg"),topFaults:top}
    }
    function calculateStations(){
        if(!bridge.preview)return []
        const data=board.sample.raster,n=[6,48,29,144][period]
        return Array.from({length:100},(_,i)=>{
            const row=data.slice((i+1)*144-n,(i+1)*144).filter(x=>x!==0&&x!==6)
            return row.length?row.filter(x=>x===2).length*100/row.length:0
        })
    }
    function visit(ctx) {
        if(ctx.deviceId){scope=5;device=ctx.deviceId}
        updated=board.now
        if(!bridge.preview){
            if(unsupportedScope||missingBatch)return
            const f={toUtcMs:String(Date.now())}
            if(scope===5)f.deviceId=device
            if(period===2)f.batchId=board.batch
            else f.fromUtcMs=String(Date.now()-[1,8,24,24][period]*3600000)
            bridge.query("statistics",f)
        }
    }
    // Keep the last displayed number as the origin when another filter
    // interrupts an animation. A missing reading must never count as zero.
    component Reading:Type {
        id:reading
        required property var target
        property string leading:""
        property string unit:""
        property int digits:0
        property bool durationValue:false
        property bool initialized:false
        readonly property bool valid: target!=null && Number.isFinite(+target) && +target>=0
        property real amount:0
        function retarget() {
            animation.stop()
            if(!valid)return
            if(!initialized || !visible || !Theme.animated)amount=+target
            else if(amount!==+target){animation.to=+target;animation.start()}
            initialized=true
        }
        Component.onCompleted:retarget()
        onTargetChanged:if(initialized || valid)Qt.callLater(retarget)
        NumberAnimation {id:animation;target:reading;property:"amount";duration:330;easing.type:Easing.InOutCubic}
        numeric:true
        px:13
        color:Theme.ink2
        text:leading+(!valid?"—":durationValue?D.duration(amount):amount.toFixed(digits)+unit)
    }
    component Hours:Reading {
        // Keep small values visible when a single printer ran for minutes.
        digits:amount>0 && amount<1 ? 2:0
        unit:" 小时"
    }
    component MainReading:Reading {color:Theme.ink1;medium:true;px:28}
    component Head:Type {medium:true;px:14;height:22}
    component Note:Type {color:Theme.ink2;px:13}
    component Hair:Rectangle {height:1;color:Theme.line;width:parent.width}
    component Plot:Timeline {
        start:p.hours[0]?.t0||0;end:p.updated; height:82
        Type {anchors.centerIn:parent;color:Theme.ink3;visible:!p.hours.length;text:"暂无分时统计"}
    }
    PageBar {
        id:head;title:"统计";summary:bridge.preview?"模拟预览":""
        actions:Row {spacing:8;Type {height:30;color:Theme.ink3;text:"截至 "+D.time(p.updated)}
            Tool {glyph:"refresh";text:"刷新";onClicked:p.visit({})}}
        filters:Row {spacing:12
            FieldBox {label:"时间段";Strip {options:["1 小时","8 小时","本批次","24 小时"];current:p.period;onPicked:i=>{p.period=i;p.visit({})}}}
            FieldBox {label:"范围";Strip {options:["全场","A 区","B 区","C 区","D 区","单台"];current:p.scope;cell:50;onPicked:i=>{p.scope=i;p.visit({})}}}
            FieldBox {label:"设备";visible:p.scope===5;Picker {model:Array.from({length:100},(_,i)=>D.id(i+1));currentIndex:p.device-1;onActivated:i=>{p.device=i+1;p.visit({})}}}
        }
    }
    Flickable {
        id:area;anchors.top:head.bottom;anchors.bottom:parent.bottom;anchors.left:parent.left;anchors.right:parent.right;anchors.margins:p.pad
        contentWidth:width;contentHeight:Math.max(534,height);clip:true;boundsBehavior:Flickable.StopAtBounds
        interactive:contentHeight>height
        ScrollBar.vertical:ScrollBar {}
        Item {
            id:band;width:parent.width;height:Math.floor(parent.height*.29)
            Column {
                width:band.width*.15;spacing:7
                Head {text:"设备利用率"}
                MainReading {objectName:"statUtil";px:p.app.narrow?36:44;target:p.util*100;digits:1;unit:"%"}
                Hours {leading:"打印   ";target:p.summary.printingMs==null?null:+p.summary.printingMs/3600000}
                Hours {leading:"观测   ";target:p.summary.observedMs==null?null:+p.summary.observedMs/3600000}
            }
            Item {x:parent.width*.15;width:parent.width*.39;height:parent.height-8
                BarHeading {text:"分时利用率";chart:hoursBars}
                Plot {id:hoursBars;objectName:"statByHour";y:28;width:parent.width;height:Math.max(60,parent.height-34);maximum:100;values:p.hours.map(h=>100*(h.util||0));suffix:"%"}}
            Item {x:parent.width*.56;width:parent.width*.44;height:parent.height-8
                BarHeading {chart:unitBars;text:"单机利用率 · "+(bridge.preview?"抽样估算":"按设备查询")}
                Timeline {id:unitBars;objectName:"statMachines";y:28;maximum:100;width:parent.width;height:parent.height-30;values:p.ratios
                    focusFrom:p.scope===5?p.device-1:Math.max(0,(p.scope-1)*25)
                    focusTo:p.scope===5?p.device-1:p.scope?p.scope*25-1:99
                    caption:i=>D.id(i+1)+"   "+p.ratios[i].toFixed(1)+"%"
                    onChosen:i=>p.app.go(0,{deviceId:i+1})}
                Row {anchors.bottom:parent.bottom;x:unitBars.firstPx/unitBars.dpr
                    width:unitBars.pitchPx*unitBars.count/unitBars.dpr;visible:bridge.preview
                    Repeater {model:4;Reading {required property int index;width:parent.width/4;px:width<96?12:13;leading:"ABCD"[index]+(width<96?" 区 ":" 区   ");target:p.ratios.length?p.ratios.slice(index*25,index*25+25).reduce((a,b)=>a+b,0)/25:null;digits:1;unit:"%"} }}
            }
        }
        Hair {y:band.height}
        Item {
            id:middle;y:band.height+1;height:parent.height*.42;width:parent.width
            Column {
                y:14;width:parent.width*.32;spacing:9
                BarHeading {chart:jobsBars;text:"任务完成率";px:14;color:Theme.ink1;medium:true}
                MainReading {id:completion;target:p.total?100*p.summary.completedJobs/p.total:null;digits:1;unit:"%"}
                Rectangle {width:parent.width;height:7;radius:2;color:Theme.line2
                    Rectangle {height:7;width:parent.width*(completion.valid?completion.amount/100:0);color:Theme.fill;radius:2}}
                Row {width:parent.width
                    Reading {width:parent.width/2;leading:"完成 ";target:p.summary.completedJobs}
                    Reading {width:parent.width/2;horizontalAlignment:Text.AlignRight;leading:"已取消 ";target:p.summary.canceledJobs}}
                Plot {id:jobsBars;objectName:"statJobs";width:parent.width;height:Math.max(35,middle.height-166);values:p.hours.map(v=>v.completed);suffix:" 件"}
                Reading {visible:middle.height>211;leading:"单件平均耗材   ";target:+p.summary.completedJobs>0?p.summary.consumedMg/p.summary.completedJobs/1000:null;unit:" g"}
            }
            Rectangle {x:parent.width*.335;height:parent.height;width:1;color:Theme.line}
            Column {
                x:parent.width*.355;y:14;width:parent.width*.323;spacing:10
                BarHeading {chart:materialBars;text:"耗材";px:14;color:Theme.ink1;medium:true}
                MainReading {target:p.summary.consumedMg==null?null:p.summary.consumedMg/1e6;digits:1;unit:" kg"}
                Plot {id:materialBars;objectName:"statMaterial";width:parent.width;height:Math.max(45,middle.height-140);values:p.hours.map(v=>v.consumed_mg/1e6);suffix:" kg"}
                Reading {visible:middle.height>185;leading:"打印时每小时平均耗材   ";target:+p.summary.printingMs>0?p.summary.consumedMg*3600/p.summary.printingMs:null;unit:" g"}
            }
            Rectangle {x:parent.width*.70;height:parent.height;width:1;color:Theme.line}
            Column {
                x:parent.width*.72;y:14;width:parent.width*.28;spacing:9
                Head {text:"故障"}
                MainReading {target:p.summary.faultEvents;unit:" 次"}
                Item {
                    width:parent.width
                    height:Math.max(0,middle.height-y-8)
                    readonly property real pitch:Math.min(28,height/5)
                    Repeater {
                        model:[1,2,4,8,16,32]
                        Item {
                            id:issue
                            required property int modelData
                            readonly property var faults:p.summary.topFaults||[]
                            readonly property int rank:faults.findIndex(f=>f.fault===modelData)
                            readonly property int count:rank<0?0:faults[rank].count
                            property real level:count/Math.max(1,+faults[0]?.count||1)
                            property real emphasis:hover.hovered?1:0
                            width:parent.width;height:parent.pitch
                            y:Math.max(0,rank)*height
                            opacity:rank<0?0:1
                            visible:opacity>0
                            Behavior on y {enabled:Theme.animated;NumberAnimation{duration:280;easing.type:Easing.InOutCubic}}
                            Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:160}}
                            Behavior on level {enabled:Theme.animated;NumberAnimation{duration:330;easing.type:Easing.InOutCubic}}
                            Behavior on emphasis {enabled:Theme.animated;NumberAnimation{duration:120}}
                            HoverHandler {id:hover}
                            Icon {x:0;anchors.verticalCenter:parent.verticalCenter;name:D.faultIcon(issue.modelData);size:16}
                            Note {x:24;width:86;height:parent.height;text:D.faultName(issue.modelData)}
                            Rectangle {
                                x:116;anchors.verticalCenter:parent.verticalCenter
                                height:8+1.5*issue.emphasis;radius:2
                                width:Math.max(0,issue.width-167)*issue.level
                                color:Theme.mix(Theme.fill,Theme.accent,issue.emphasis)
                            }
                            Reading {target:issue.count;medium:true;width:44;height:parent.height;color:Theme.ink1
                                anchors.right:parent.right;horizontalAlignment:Text.AlignRight}
                        }
                    }
                }
            }
        }
        Hair {y:middle.y+middle.height}
        Item {x:0;y:middle.y+middle.height+15;width:parent.width;height:parent.height-y
            Column {width:parent.width*.16;spacing:9
                Head{text:"告警恢复时间"}
                MainReading {px:23;durationValue:true;target:p.recovery.length?p.recovery[Math.floor(p.recovery.length/2)]:null}
                Note {text:"中位数 · 已恢复告警"}
            }
            Canvas {
                id:scatter;x:parent.width*.17;width:parent.width*.59;height:parent.height-20
                property var samples:p.durations
                onSamplesChanged:requestPaint()
                onVisibleChanged:if(visible)requestPaint()
                Connections {target:Theme;function onKChanged(){if(scatter.visible)scatter.requestPaint()}}
                onPaint:{
                    const c=getContext("2d");c.reset();c.font='13px "Fleet Han"';c.fillStyle=Theme.ink2
                    const arr=[...new Set(samples.map(a=>a.ruleId))].slice(0,5)
                    arr.forEach((rid,i)=>{
                        const y=(i+.5)*height/arr.length
                        c.fillStyle=Theme.ink2;c.fillText(D.ruleName(p.board.rule(rid,0)),0,y+4)
                        c.strokeStyle=Theme.line;c.beginPath();c.moveTo(135,y);c.lineTo(width,y);c.stroke()
                        for(const a of samples.filter(e=>e.ruleId===rid)){
                            const ratio=Math.max(0,Math.min(1,Math.log((a.endedUtcMs-a.raisedUtcMs)/1000)/Math.log(3600)))
                            c.fillStyle=[Theme.info,Theme.warn,Theme.fault][a.severity];c.beginPath();c.arc(138+ratio*(width-142),y,2.7,0,6.284);c.fill()
                        }
                    })
                }
            }
            Column {x:parent.width*.8;spacing:8
                Repeater {model:["已恢复","未恢复","未确认"]
                    Row {required property int index;required property string modelData;spacing:8
                        Reading {medium:true;width:45;px:14;color:Theme.ink1;target:[p.durations.length,p.included.filter(a=>a.phase===0).length,p.included.filter(a=>!a.acknowledged).length][index]}
                        Note{text:modelData}}}}
        }
        MessagePane {
            empty:p.blockedLive||(p.result.state==="Ready"&&!!p.result.empty)||(!bridge.preview&&!p.matchesResult(p.result)&&p.result.state!=="Loading"&&p.result.state!=="Error")
            status:p.blockedLive?"":p.result.state||""
            error:p.blockedLive?"":p.result.error||""
            label:p.unsupportedScope?"当前统计页仅支持全场与单台；分区实况请查看「更多 → 车间热力」":p.missingBatch?"当前无有效运行批次":"暂无统计数据"
            onRetry:p.visit({})
            anchors.topMargin:0
        }
    }
}
