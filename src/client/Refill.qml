import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Item {
    id:p
    required property var app
    readonly property var board:app.board
    readonly property int sidebar:app.side
    readonly property int tableWidth:Math.max(0,width-sidebar-36)
    readonly property var columns:{
        const widths=tableWidth<520?[48,62,72,0,80,63]:[66,86,88,0,100,84]
        // Leave room for the scrollbar. Only the forecast track flexes.
        widths[3]=Math.max(0,tableWidth-6-widths.reduce((a,b)=>a+b,0))
        return widths
    }
    property int crew:1
    property int minutes:6
    property int threshold:500
    property bool all:false
    readonly property var extResult:bridge.preview?({}):board.extensionResult
    readonly property var extReport:bridge.preview?null:board.extensionReport
    // Recompute after a complete fleet update. Watching every role of 100
    // mutable rows would rebuild the whole list for each individual sample.
    property var forecast:[]
    function refreshForecast(){
        if(visible && enabled && board?.loaded)forecast=compute()
    }
    Component.onCompleted:refreshForecast()
    onVisibleChanged:if(visible)refreshForecast()
    onEnabledChanged:if(enabled)refreshForecast()
    Connections {target:p.board;function onRevisionChanged(){if(bridge.preview)p.refreshForecast()} function onFactorChanged(){if(!bridge.preview)p.refreshForecast()}}
    onExtReportChanged:if(!board.preview)refreshForecast()
    readonly property double referenceMs:board.preview?board.now:(D.reportTime(extReport)??0)
    readonly property bool hasForecast:board.preview||forecast.some(r=>!r.dry&&Number.isFinite(r.early))
    readonly property string demandText:hasForecast?counts.reduce((a,b)=>a+b,0)+" 盘  /  8 小时":"—  /  无有效预测"
    readonly property string thresholdText:{
        if(board.preview||!forecast.length)return "规则阈值不可用"
        const groups=new Map(),values=new Set()
        for(const d of forecast){
            const source=d.thresholdSource==="device_override"?"单机覆盖":d.thresholdSource==="fleet_default"?"全场规则":"扩展默认"
            const label=source+"  "+D.thresholdLabel(d.thresholdMg)
            values.add(d.thresholdMg)
            if(!groups.has(label))groups.set(label,[])
            groups.get(label).push(d.id)
        }
        const lines=[]
        for(const [label,ids] of groups){
            lines.push(label+" · "+(label.startsWith("单机")?ids.map(id=>D.id(id)).join("、"):ids.length+" 台"))
        }
        return (values.size>1?"多阈值（按设备）\n":"")+lines.join("\n")
    }
    property var rows:board.preview?forecast.filter(d=>all||d.dry||d.early<=8||d.short)
                                   :forecast.filter(d=>all||d.dry||d.below||d.short||d.early<=8)
    property var counts:!hasForecast?[]:Array.from({length:8},(_,i)=>forecast.filter(r=>
        (board.preview||!r.dry)&&r.early>=i&&(r.early<i+1||(!board.preview&&i===7&&r.early===8))).length)
    function intervalVisible(r){return Number.isFinite(r.early)&&(board.preview||(!r.dry&&r.early<=8))}
    function intervalColor(r){return r.short||(!board.preview&&r.below)?Theme.warn:Theme.fill}
    function taskColor(r){
        if(board.preview)return r.short?Theme.warn:Theme.ink2
        return r.dry?Theme.fault:(r.short||r.below||r.warning)?Theme.warn:Theme.ink2
    }
    function trackX(hours,span,marker){
        return Math.max(0,Math.min(span-marker,span*hours/8))
    }
    function exhaustionTime(r){
        if(r.dry)return "已断料"
        if(board.preview)return !r.rate?"—":D.time(board.now+r.early*360000000/board.factor)
        return Number.isFinite(r.early)?D.time(referenceMs+r.early*3600000):"—"
    }
    function compute(){
        const out=[]
        if(!board.preview){
            if(!extReport)return []
            const zoneMap=D.byDeviceId(extReport.zones)
            const toWallHours=procSec=>D.wallSeconds(procSec,board.factor)/3600
            for(const rf of (extReport.refill_forecast||[])){
                const id=D.numOrNull(rf.device_id)
                if(!id)continue
                const z=zoneMap[id]
                const grams=D.numOrNull(rf.remaining_g)
                const thresholdG=D.numOrNull(rf.threshold_g)
                const rate=D.numOrNull(rf.consumption_rate_g_per_process_h)
                const etaEmptyProcS=D.numOrNull(rf.eta_to_empty_process_s)
                const etaThreshProcS=D.numOrNull(rf.eta_to_threshold_process_s)
                const status=String(rf.status||"uncalculable")
                const dry=status==="dry"
                const below=status==="below_threshold"
                const warning=status==="warning"
                const calc=D.calculableRefill(rf)
                const early=dry?0:(calc?toWallHours(etaEmptyProcS):Infinity)
                const threshH=etaThreshProcS!==null?toWallHours(etaThreshProcS):Infinity
                out.push({id:id,grams:grams,thresholdG:thresholdG,thresholdMg:rf.threshold_mg,thresholdSource:String(rf.threshold_source||""),
                    rate:rate,rateSource:String(rf.rate_source||""),early:early,late:early,threshH:threshH,
                    short:!!rf.short_for_current_job,stale:!!(z?.offline||z?.data_stale),offline:!!z?.offline,
                    dry:dry,below:below,warning:warning,status:status,reason:String(rf.uncalculable_reason||""),
                    remaining:null})
            }
            return out.sort((a,b)=>(b.dry-a.dry)||(b.below-a.below)||(b.short-a.short)||(a.early-b.early)||(a.id-b.id))
        }
        let sum=0,count=0
        for(let i=0;i<100;i++){
            const d=board.machine(i+1)
            const grams=D.val(d,10)
            if(!d||grams===null)continue
            const sample=bridge.preview?board.sample.useRates[i]:null
            const rate=sample?(sample[1]>600000?sample[0]*3600/sample[1]:0):60*(D.val(d,5)||0)
            if(sample){sum+=sample[0]*3600;count+=sample[1]}
            else if(rate>0){sum+=rate;count++}
            out.push({id:i+1,grams:grams,rate:rate,short:false,stale:d.data_stale||d.offline,
                dry:grams===0||!!(d.active_fault_mask&8),duty:sample&&sample[3]?Math.min(1,Math.max(.1,sample[2]/sample[3])):1,
                remaining:D.val(d,9)})
        }
        for(const r of out){
            if(!r.rate&&count)r.rate=sum/count
            r.early=r.rate?r.grams/r.rate:Infinity
            r.late=r.early/r.duty
            r.short=r.remaining!==null&&r.remaining/3600>r.early
        }
        return out.sort((a,b)=>a.early-b.early)
    }
    Row {x:18;y:17;spacing:0
        Repeater {model:p.board.preview?["设备","余料","用料 g/h","预计断料区间","最早断料","当前任务"]:["设备","余料","g/工艺h","预计断料（墙钟）","墙钟时刻","当前任务"]
            Type {required property int index;required property string modelData;width:p.columns[index];text:modelData;px:13;color:Theme.ink3}}}
    ListView {
        x:18;width:p.tableWidth;y:48;clip:true;height:parent.height-y;model:p.rows
        ScrollBar.vertical:ScrollBar{}
        delegate:Rectangle {
            id:r;required property var modelData
            width:ListView.view.width;height:38;color:Theme.surface
            HoverFill {anchors.fill:parent;active:area.containsMouse}
            Rectangle{width:parent.width;height:1;color:Theme.line}
            Row {height:parent.height
                Type {height:38;width:p.columns[0];text:D.id(r.modelData.id);medium:true}
                Type {height:38;width:p.columns[1];text:r.modelData.grams!==null?Math.round(r.modelData.grams)+" g":"—";color:r.modelData.grams!==null&&r.modelData.grams<(bridge.preview?p.threshold:r.modelData.thresholdG)?Theme.warn:Theme.ink1}
                Type {height:38;width:p.columns[2];text:r.modelData.rate?r.modelData.rate.toFixed(1):"—";color:Theme.ink2}
                Item {
                    width:p.columns[3];height:38;clip:true
                    Repeater {model:8;Rectangle{required property int index;x:parent.width*index/8;height:38;width:1;color:Theme.line}}
                    Rectangle {
                        visible:p.intervalVisible(r.modelData);y:14;height:10;radius:2
                        x:p.board.preview?Math.min(1,r.modelData.early/8)*parent.width:p.trackX(r.modelData.early,parent.width,3)
                        width:Math.max(3,Math.min(1,(r.modelData.late||0)/8)*parent.width-x)
                        color:p.intervalColor(r.modelData)
                    }
                    Rectangle {width:2;height:14;y:12;color:Theme.ink1
                        visible:bridge.preview?(r.modelData.grams>p.threshold&&r.modelData.rate>0):(Number.isFinite(r.modelData.threshH)&&r.modelData.threshH>0&&r.modelData.threshH<=8)
                        x:bridge.preview?(parent.width*(r.modelData.grams-p.threshold)/Math.max(1,r.modelData.rate*8)):p.trackX(r.modelData.threshH,parent.width,2)}
                }
                Type {height:38;width:p.columns[4]
                    text:p.exhaustionTime(r.modelData)
                    color:r.modelData.dry?Theme.fault:Theme.ink1}
                Type {height:38;width:p.columns[5]
                    text:bridge.preview?(r.modelData.stale?"读数过期":r.modelData.short?"余料不足":!r.modelData.remaining?"无任务":"充足")
                        :(r.modelData.dry?"空仓断料":r.modelData.short?"余料不足":r.modelData.below?"低于阈值":r.modelData.offline?"离线":r.modelData.stale?"读数过期":r.modelData.status==="uncalculable"?(r.modelData.reason||"暂不可算"):r.modelData.warning?"即将低料":"充足")
                    color:p.taskColor(r.modelData);px:13}
            }
            MouseArea {id:area;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:p.app.go(0,{deviceId:r.modelData.id})}
        }
        MessagePane {
            empty:!p.rows.length
            status:!bridge.preview&&!p.extReport?(p.extResult.state||""):""
            error:!bridge.preview&&!p.extReport?(p.extResult.error||""):""
            label:!bridge.preview&&!p.extReport?(p.extResult.message||"等待数字孪生补料预测"):(!p.hasForecast?"无有效预测样本":p.forecast.length?"未来八小时无补料需求":"暂无有效耗材读数")
        }
    }
    Rectangle {x:parent.width-p.sidebar;width:1;height:parent.height;color:Theme.line}
    Flickable {
        anchors.right:parent.right;width:p.sidebar;height:parent.height;clip:true
        contentWidth:width;contentHeight:controls.height+40
        interactive:contentHeight>height;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        Column {id:controls;x:18;y:20;width:parent.width-36;spacing:15
            Type {text:"预计补料需求";medium:true;px:16}
            Type {text:p.demandText;medium:true;px:24}
            BarHeading {chart:demand;text:"每小时换料能力  "+Math.floor(p.crew*60/p.minutes)+" 盘";px:14;height:24}
            Timeline {id:demand;objectName:"refillHours";interaction:"click";width:parent.width;height:124;values:p.counts;start:p.referenceMs;end:p.referenceMs+8*3600000;limit:p.crew*60/p.minutes;maximum:Math.max(p.crew*60/p.minutes,...p.counts);suffix:" 盘"}
            Rectangle {width:parent.width;height:1;color:Theme.line}
            Row {Type {text:"换料人数";width:136;height:34}FleetSpin {from:1;to:20;editable:true;value:p.crew;onValueModified:p.crew=value}}
            Row {Type {text:"单盘耗时 / 分钟";width:136;height:34}FleetSpin {from:1;to:60;editable:true;value:p.minutes;onValueModified:p.minutes=value}}
            Row {visible:p.board.preview;Type {text:"补料阈值 / 克";width:136;height:34}FleetSpin {from:50;to:1500;stepSize:50;editable:true;value:p.threshold;onValueModified:p.threshold=value}}
            Type {visible:!p.board.preview;width:parent.width;wrapMode:Text.Wrap;elide:Text.ElideNone;text:p.thresholdText}
            FleetCheck {text:"显示全部设备";checked:p.all;onToggled:p.all=checked}
        }
    }
}
