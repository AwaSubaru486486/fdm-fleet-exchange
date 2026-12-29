import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Item {
    id:heat
    required property var app
    readonly property var board:app.board
    property int metric:0
    property bool byArea:false
    property real areaMix:byArea?1:0
    Behavior on areaMix {enabled:Theme.animated;NumberAnimation{duration:300;easing.type:Easing.InOutCubic}}
    function fade(value) {
        const k=Math.min(1,Math.max(0,value/.81))
        return k*k*(3-2*k)
    }
    property int frame:143
    property bool playing:false
    property int speed:1
    readonly property var extResult:bridge.preview?({}):board.extensionResult
    readonly property var extReport:bridge.preview?null:board.extensionReport
    readonly property double liveStamp:D.numOrNull(extReport?.window?.to_utc_ms)??D.numOrNull(board.extensionMeta?.toUtcMs)??board.now
    property double at:bridge.preview?(board.now-(143-frame)*600000):liveStamp
    readonly property int pad:app.margin
    readonly property int side:width<1120?230:280
    property var dataPoints:[]
    function refreshPoints(){
        if(visible && enabled && board?.loaded)dataPoints=compute()
    }
    Component.onCompleted:refreshPoints()
    onVisibleChanged:if(visible)refreshPoints()
    onEnabledChanged:if(enabled)refreshPoints()
    onMetricChanged:refreshPoints()
    onFrameChanged:refreshPoints()
    Connections {target:heat.board;function onRevisionChanged(){if(bridge.preview)heat.refreshPoints()}}
    Connections {target:bridge;function onResultsChanged(){if(!bridge.preview)heat.refreshPoints()}}
    property var sorted:dataPoints.filter(r=>r.value!==null).sort((a,b)=>metric===0?Math.abs(b.value)-Math.abs(a.value):metric===3?b.value-a.value:a.value-b.value).slice(0,8)
    function zoneSummary(idx){
        if(bridge.preview||!extReport?.zone_summaries)return null
        const id="ABCD"[idx]
        return extReport.zone_summaries.find(z=>z.zone_id===id)||null
    }
    function zoneMean(idx,vals){
        if(!bridge.preview){
            const zs=zoneSummary(idx)
            if(!zs)return null
            if(metric===0)return D.numOrNull(zs.mean_hotend_deviation_c)
            if(metric===1)return D.numOrNull(zs.mean_utilization_pct)
            if(metric===2)return D.numOrNull(zs.mean_filament_remaining_g)
            return D.numOrNull(zs.alarm_count)
        }
        return vals.length?vals.reduce((a,b)=>a+(metric?b:Math.abs(b)),0)/(metric===3?1:vals.length):null
    }
    function compute() {
        const rev=board.revision,out=[]
        if(!bridge.preview){
            if(!extReport)return []
            const map=D.byDeviceId(extReport.heat_map)
            for(let i=1;i<=100;i++){
                const row=map[i]
                let v=null
                if(row){
                    if(metric===0)v=D.numOrNull(row.hotend_deviation_c)
                    else if(metric===1)v=D.numOrNull(row.utilization_pct)
                    else if(metric===2)v=D.numOrNull(row.filament_remaining_g)
                    else v=D.numOrNull(row.alarm_count)
                }
                out.push({id:i,value:v})
            }
            return out
        }
        for(let i=1;i<=100;i++){
            const d=board.machine(i)
            let v=d&&!d.offline&&!d.data_stale?D.val(d,metric===2?10:0):null
            if(frame<143&&bridge.preview){
                const sample=board.sample.series[i-1].findLast ? board.sample.series[i-1].findLast(r=>r[0]<=at) : board.sample.series[i-1].filter(r=>r[0]<=at).pop()
                v=sample && !((sample[10]>>((metric===2?10:0)*2))&3)?sample[metric===2?9:2]/(metric===2?1000:100):null
            }
            if(metric===1) {
                const r=bridge.preview?board.sample.raster.slice((i-1)*144+Math.max(0,frame-6),(i-1)*144+frame+1).filter(n=>n>0&&n<6):[]
                v=r.length?100*r.filter(n=>n===2).length/r.length:null
            }
            if(metric===3)v=board.alarms.filter(a=>a.deviceId===i&&a.raisedUtcMs<=at&&a.raisedUtcMs>at-3600000).length
            out.push({id:i,value:v})
        }
        const a=out.map(r=>r.value).filter(v=>v!==null).sort((x,y)=>x-y)
        const median=a.length?(a[Math.floor(a.length/2)]+a[Math.floor((a.length-1)/2)])/2:0
        if(metric===0)for(const r of out)if(r.value!==null)r.value-=median
        return out
    }
    function label(v) {return v===null?"缺测":(metric===0&&v>0?"+":"")+v.toFixed(metric===0?1:0)+["","%"," g",""][metric]}
    // Measurement colours are independent of navigation and control colours.
    readonly property color dataBase:Theme.mix("#282420","#FBFAF8",Theme.k)
    readonly property color noData:Theme.mix("#0F0E0C","#EAE7E1",Theme.k)
    function tint(v) {
        if(v===null)return noData
        const k=metric===0?Math.min(1,Math.abs(v)/8):metric===1?v/100:metric===2?1-Math.min(1,v/2000):Math.min(1,v/5)
        return Theme.mix(dataBase,metric===0&&v<0?"#93cbee":"#f0b182",k)
    }
    Row {id:tools;x:heat.pad;y:16;spacing:compact?12:16
        readonly property bool compact:grid.width<555
        Strip {options:["热端偏差","利用率","余料","告警密度"];cell:tools.compact?70:76;current:heat.metric;onPicked:i=>heat.metric=i}
        Strip {options:["按台","按区"];cell:tools.compact?50:56;current:heat.byArea?1:0;onPicked:i=>heat.byArea=i===1}
        Type {height:30;color:Theme.ink3;px:13;text:bridge.preview?"每 10 分钟 1 帧":"数字孪生 · 10 秒报告窗"}
    }
    Grid {
        id:grid;x:heat.pad;y:63;width:heat.width-heat.side-2*x;height:heat.height-y-100
        columns:2;columnSpacing:22;rowSpacing:14
        Repeater {model:4
            Item {
                id:zone;required property int index
                width:(grid.width-22)/2;height:(grid.height-14)/2
                readonly property var values:heat.dataPoints.slice(index*25,index*25+25).map(r=>r.value).filter(v=>v!==null)
                readonly property var mean:heat.zoneMean(index,values)
                Type {text:"ABCD"[zone.index]+" 区";medium:true;px:13}
                Type {anchors.right:parent.right;px:13;color:Theme.ink2;text:(heat.metric===3?"合计 ":"平均 ")+heat.label(zone.mean)}
                Grid {
                    opacity:heat.fade(1-heat.areaMix)
                    visible:opacity>0
                    enabled:!heat.byArea
                    y:22;width:parent.width;height:parent.height-y;columns:5;spacing:2
                    Repeater {model:25
                        Rectangle {
                            id:cell;required property int index
                            readonly property var d:heat.dataPoints[zone.index*25+index]
                            readonly property real value:d?.value||0
                            width:(zone.width-8)/5;height:(zone.height-30)/5;radius:2
                            property color dataColor:heat.tint(d?.value??null)
                            Behavior on dataColor {enabled:Theme.animated && !Theme.transitioning;ColorAnimation{duration:135}}
                            color:Theme.mix(heat.noData,dataColor,1-heat.areaMix)
                            border.color:Theme.alpha(Theme.accent,touch.containsMouse?1:0)
                            Behavior on border.color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
                            readonly property color textColor:color.r>.6||color.b>.68?"#211b15":Theme.ink1
                            readonly property int inset:width<65?2:5
                            Type {
                                id:number;x:cell.inset;height:parent.height;color:cell.textColor
                                opacity:.79*heat.fade((.5-heat.areaMix)*2);px:cell.width<65?10:12
                                text:D.id(cell.d?.id||0)
                            }
                            Type {
                                x:number.x+number.width+2;width:Math.max(1,cell.width-x-cell.inset)
                                horizontalAlignment:Text.AlignRight;fontSizeMode:Text.HorizontalFit;minimumPixelSize:9
                                font.variableAxes:({wght:Theme.weightMedium,wdth:cell.width<65?Theme.widthNarrow:Theme.widthNormal})
                                height:parent.height;color:cell.textColor;opacity:heat.fade((.5-heat.areaMix)*2)
                                medium:true;px:parent.width<83?11:13;text:heat.label(cell.d?.value??null)
                            }
                            MouseArea {id:touch;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:if(cell.d?.id)heat.app.go(3,{deviceId:cell.d.id})}
                        }
                    }
                }
                Rectangle {
                    opacity:heat.fade(heat.areaMix)
                    visible:opacity>0;enabled:heat.byArea
                    y:22;width:parent.width;height:parent.height-y;radius:4
                    property color dataColor:heat.tint(zone.mean)
                    Behavior on dataColor {enabled:Theme.animated && !Theme.transitioning;ColorAnimation{duration:135}}
                    color:Theme.mix(heat.noData,dataColor,heat.areaMix)
                    Type {anchors.centerIn:parent;opacity:heat.fade((heat.areaMix-.5)*2);text:heat.label(zone.mean);px:32;medium:true;color:parent.color.r>.6?"#211b15":Theme.ink1}
                    TapHandler{onTapped:heat.byArea=false}
                }
            }}
    }
    MessagePane {
        x:heat.pad;y:grid.y;width:grid.width;height:grid.height
        empty:!bridge.preview&&!heat.extReport
        status:!bridge.preview&&!heat.extReport?(heat.extResult.state||""):""
        error:!bridge.preview&&!heat.extReport?(heat.extResult.error||""):""
        label:heat.extResult.message||"等待数字孪生热力报告"
    }
    BarHeading {chart:playback;x:heat.pad+track.x;y:grid.y+grid.height+3;width:playback.width;height:20}
    Row {
        x:heat.pad;y:grid.y+grid.height+18;width:grid.width;spacing:14
        Column {id:playTools;spacing:5
            Tool {text:heat.playing?"暂停":"回放";glyph:"play";outline:true;enabled:bridge.preview;onClicked:{if(heat.frame===143)heat.frame=0;heat.playing=!heat.playing}}
            Strip {options:["慢","快"];cell:36;height:24;current:heat.speed-1;onPicked:i=>heat.speed=i+1}}
        Column {
            id:track;width:parent.width-playTools.width-parent.spacing;topPadding:14
            Timeline {id:playback;objectName:"heatPlayback";width:parent.width;height:31;bottomGutter:1;values:bridge.preview?heat.board.sample.hours.map(h=>h.util||0):[];maximum:1;tone:Theme.bedline;onChosen:i=>heat.frame=i*6}
            FleetSlider {width:parent.width;from:0;to:143;stepSize:1;value:heat.frame;enabled:bridge.preview;onMoved:{heat.frame=value;heat.playing=false}}
        }
    }
    Timer {interval:heat.speed===1?530:160;running:heat.playing&&heat.visible&&heat.app.page===6;repeat:true
        onTriggered:{if(heat.frame<143)heat.frame++;else heat.playing=false}}
    Rectangle {x:parent.width-heat.side;width:1;height:parent.height;color:Theme.line}
    Column {
        x:parent.width-heat.side+16;y:17;width:heat.side-32;spacing:Math.max(5,Math.min(14,(heat.height-312)/11))
        Type {text:D.time(heat.at);px:19;medium:true}
        Rectangle {
            objectName:"heatScale"
            width:parent.width;height:10;radius:2
            gradient:Gradient {
                orientation:Gradient.Horizontal
                GradientStop {position:0;color:heat.tint(heat.metric===0?-8:heat.metric===2?2000:0)}
                GradientStop {position:.5;color:heat.tint([0,50,1000,2.5][heat.metric])}
                GradientStop {position:1;color:heat.tint([8,100,0,5][heat.metric])}
            }
        }
        Item {
            width:parent.width;height:18
            Type {color:Theme.ink2;px:13;text:["−8 °C","0%","2 kg","0 条"][heat.metric]}
            Type {anchors.horizontalCenter:parent.horizontalCenter;color:Theme.ink2;px:13;visible:heat.metric===0;text:"0"}
            Type {anchors.right:parent.right;color:Theme.ink2;px:13;text:["+8 °C","100%","0 g","5 条以上"][heat.metric]}
        }
        Type {medium:true;text:["热端偏差绝对值排名","低利用率设备","余料较低设备","告警数量排名"][heat.metric]}
        Repeater {model:8
            Item {required property int index;width:parent.width;height:26
                readonly property var reading:heat.sorted[index]||({id:1,value:null})
                opacity:index<heat.sorted.length?1:0
                enabled:index<heat.sorted.length
                Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:145}}
                HoverHandler {id:entry;cursorShape:Qt.PointingHandCursor}
                HoverFill {anchors.fill:parent;anchors.margins:-3;active:entry.hovered}
                Type {height:parent.height;text:D.id(reading.id);medium:true}
                Type {height:parent.height;x:40;color:Theme.ink3;px:13;text:D.place(reading.id)}
                Type {height:parent.height;anchors.right:parent.right;text:heat.label(reading.value)}
                TapHandler {onTapped:heat.app.go(3,{deviceId:reading.id})}
            }}
    }
}
