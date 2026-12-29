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
    property int device:7
    property int comparison:0
    property int range:1
    readonly property bool browsing:!live||plotMouse.containsMouse||plotMouse.pressed
    property int extra:4
    property string batch:""
    property double end:0
    property double start:0
    property bool live:true
    property int cursor:-1
    property var backStack:[]
    property var historyResult:bridge.preview?({}):bridge.results.history||({})
    property var loadedSnapshot:({generation:"",deviceId:0,batchId:"",window:-1,fromUtcMs:0,toUtcMs:0,rows:[]})
    property var frozenExport:null
    readonly property bool snapshotMatches:bridge.preview||(historyResult.state==="Ready"
        &&loadedSnapshot.generation===historyResult.generation&&loadedSnapshot.window===range
        &&loadedSnapshot.deviceId===device&&loadedSnapshot.batchId===batch
        &&loadedSnapshot.fromUtcMs===Math.round(start)&&loadedSnapshot.toUtcMs===Math.round(end)
        &&loadedSnapshot.rows.length===historyResult.rows.length)
    readonly property int shownDevice:bridge.preview?device:(snapshotMatches?loadedSnapshot.deviceId:0)
    readonly property string shownBatch:bridge.preview?batch:(snapshotMatches?loadedSnapshot.batchId:"")
    readonly property double shownStart:bridge.preview?start:(snapshotMatches&&loadedSnapshot.fromUtcMs>0?loadedSnapshot.fromUtcMs:start)
    readonly property double shownEnd:bridge.preview?end:(snapshotMatches&&loadedSnapshot.toUtcMs>0?loadedSnapshot.toUtcMs:end)
    property var previewRows:[]
    property var other:[]
    property var activeRows:bridge.preview?previewRows:(snapshotMatches?loadedSnapshot.rows:[])
    readonly property var point:activeRows[cursor<0?activeRows.length-1:cursor]
    readonly property var availableBatches:[...new Set([board.batch,batch,...board.alarms.map(a=>a.batchId)].filter(b=>b&&!/^0+$/.test(b)))]
    property var events:snapshotMatches?board.alarms.filter(a=>a.deviceId===shownDevice && (!shownBatch||a.batchId===shownBatch)&&+a.raisedUtcMs>=shownStart&&+a.raisedUtcMs<=shownEnd):[]
    function convert(a,id){
        return {device_id:id,sample_real_utc_ms:String(a[0]),sample_seq:a[1],hotend_temperature_centi_c:a[2],bed_temperature_centi_c:a[3],
                heater_power_centi_pct:a[4],fan_speed_centi_pct:a[5],feed_rate_centi_mm_s:a[6],material_flow_mg_per_min:a[7],
                progress_centi_pct:a[8],filament_remaining_mg:a[9],field_states:a[10],active_fault_mask:a[11],device_state:a[12],batch:a[13]}
    }
    function sampleRows(id){
        const pts=board.sample.series[id-1].filter(a=>a[0]>=start&&a[0]<=end&&(!batch||a[13]===batch)).map(a=>convert(a,id))
        return pts.sort((a,b)=>+a.sample_real_utc_ms-b.sample_real_utc_ms)
    }
    function filter(){
        const f={deviceId:device,fromUtcMs:String(Math.round(start)),toUtcMs:String(Math.round(end))}
        if(batch)f.batchId=batch
        return f
    }
    function refresh(){
        cursor=-1
        if(bridge.preview){previewRows=sampleRows(device);other=comparison?sampleRows(comparison):[]}
        else bridge.query("history",filter())
    }
    function setTime(i){
        range=i;live=true;backStack=[]
        end=board.now;start=end-[15,60,360,1440][i]*60000
        refresh()
    }
    function zoom(amount,at){
        if(!activeRows.length||!end)return
        const span=end-start,len=Math.max(4000,Math.min(86400000,span*amount))
        live=false;backStack=backStack.slice(-20).concat([{a:start,b:end}])
        end=Math.min(board.now,start+at*span+(1-at)*len);start=end-len
        refresh()
    }
    function freezeExport(){
        if(!snapshotMatches||!activeRows.length)return false
        if(!board.preview&&!bridge.freezeHistory(loadedSnapshot.generation))return false
        frozenExport=board.preview?{rows:activeRows}:loadedSnapshot
        return true
    }
    function finishExport(url){
        if(!frozenExport)return false
        const snapshot=frozenExport
        frozenExport=null
        if(!board.preview)return bridge.exportFrozenHistory(snapshot.generation,url)
        const rows=snapshot.rows.map(r=>{
            const out=Object.assign({},r)
            D.fields.forEach(f=>{if(D.status(r,f.n))out[f.prop]=""})
            return out
        })
        const accepted=bridge.exportPreview(url,"history",rows)
        app.toast(bridge.message)
        return accepted
    }
    function visit(ctx) {
        if(ctx.deviceId)device=ctx.deviceId
        if(ctx.alarm) {
            batch=ctx.alarm.batchId;comparison=0;live=false;range=-1;backStack=[]
            const rf=!bridge.preview?bridge.results.history?.filter:null
            if(rf&&+rf.fromUtcMs>=0&&+rf.toUtcMs>+rf.fromUtcMs){start=+rf.fromUtcMs;end=+rf.toUtcMs}
            else {start=Math.max(0,+ctx.alarm.raisedUtcMs-600000);end=Math.min(board.now,+ctx.alarm.raisedUtcMs+600000)}
            if(bridge.preview)refresh()
            else sync()
        } else if(!end||ctx.deviceId){batch="";setTime(1)}
        else if(live)setTime(range)
    }
    property string lastQuery:""
    function sync(){
        const r=bridge.results.history
        if(!r||r.state!=="Ready"||r.generation===lastQuery)return
        const f=r.filter||{}
        if(+f.deviceId!==device||(f.batchId||"")!==batch||
                +f.fromUtcMs!==Math.round(start)||+f.toUtcMs!==Math.round(end))return
        lastQuery=r.generation
        const rows=r.rows.map(v=>Object.assign(D.deviceRow(v,v.deviceId),{batch:v.batchId,gapBefore:!!v.gapBefore}))
        // Only sort the mapped display rows. The bridge retains 04's original CSV order.
        rows.sort((a,b)=>Number(a.sample_real_utc_ms)-Number(b.sample_real_utc_ms))
        loadedSnapshot={generation:r.generation,deviceId:device,batchId:batch,window:range,
                        fromUtcMs:+f.fromUtcMs,toUtcMs:+f.toUtcMs,rows:rows}
    }
    Connections {target:bridge;function onResultsChanged(){if(!bridge.preview)p.sync()}}
    Timer {interval:5000;repeat:true;running:p.live&&p.app.page===3&&!plotMouse.containsMouse&&!plotMouse.pressed
        onTriggered:if(p.historyResult.state!=="Loading")p.setTime(p.range)}
    FleetDialog {
        id:custom;anchors.centerIn:parent;modal:true;title:"自定时间段";width:396
        onOpened:{a.text=Qt.formatDateTime(new Date(p.start),"yyyy-MM-dd hh:mm:ss");b.text=Qt.formatDateTime(new Date(p.end),"yyyy-MM-dd hh:mm:ss")}
        contentItem:Column {
            spacing:8
            Type {text:"起始时间"}
            FleetField {id:a;width:360;selectByMouse:true}
            Type {text:"结束时间"}
            FleetField {id:b;width:360;selectByMouse:true}
            Type {visible:!custom.valid;color:Theme.warn;text:"请设置正确的时间段"}
        }
        readonly property double lo:Date.fromLocaleString(Qt.locale(),a.text,"yyyy-MM-dd hh:mm:ss").getTime()
        readonly property double hi:Date.fromLocaleString(Qt.locale(),b.text,"yyyy-MM-dd hh:mm:ss").getTime()
        readonly property bool valid:lo>0&&hi>lo
        footer:DialogButtonBox {
            background:Item{}
            Tool {text:"取消";onClicked:custom.close()}
            Tool {text:"查询";primary:true;enabled:custom.valid;onClicked:{
                p.range=-1;p.live=false;p.start=custom.lo;p.end=custom.hi;p.refresh();custom.close()
            }}
        }
    }
    FileDialog {
        id:save;title:"导出遥测";fileMode:FileDialog.SaveFile;defaultSuffix:"csv";nameFilters:["CSV (*.csv)"]
        onAccepted:p.finishExport(selectedFile)
        onRejected:{
            if(!bridge.preview)bridge.discardFrozenHistory()
            p.frozenExport=null
        }
    }
    PageBar {
        id:header;title:"历史";summary:p.historyResult.state==="Error"?"查询失败":p.activeRows.length+" 个采样点"+(bridge.preview?" · 模拟抽样":"")
        actions:Row {
            spacing:10
            Tool {objectName:"followNow";text:p.live?"实时跟随":"回到实时";selected:!p.browsing;outline:true;glyph:"heartbeat";onClicked:{if(p.live)p.live=false;else{p.batch="";p.setTime(p.range<0?1:p.range)}}}
            Tool {text:"导出";outline:true;glyph:"download";enabled:p.activeRows.length>0&&(bridge.preview||bridge.ready&&!bridge.health.storageDegraded&&p.historyResult.state==="Ready"&&p.snapshotMatches);onClicked:if(p.freezeExport())save.open()}
        }
        filters:Row {spacing:12
            FieldBox {label:"设备";Picker {width:166;model:Array.from({length:100},(_,i)=>D.id(i+1)+"   "+D.place(i+1));currentIndex:p.device-1;onActivated:i=>{p.device=i+1;p.refresh()}}}
            FieldBox {label:"对比";Picker {enabled:bridge.preview;model:["无"].concat(Array.from({length:100},(_,i)=>D.id(i+1)));currentIndex:p.comparison;onActivated:i=>{p.comparison=i===p.device?0:i;p.refresh()}}}
            FieldBox {label:"时间段";Strip {objectName:"historyRanges";options:["15 分","1 小时","6 小时","24 小时","自定"];current:p.range<0?4:p.range;onPicked:i=>{if(i===4)custom.open();else p.setTime(i)}}}
            FieldBox {label:"批次";Picker {width:164;model:["不限"].concat(p.availableBatches.map(b=>b.slice(0,8)+(b===p.board.batch?" · 当前":"")));currentIndex:p.availableBatches.indexOf(p.batch)+1;onActivated:i=>{p.batch=p.availableBatches[i-1]||"";p.live=false;p.refresh()}}}
            FieldBox {label:"附加读数";Picker {model:["无","加热功率","风扇转速","进给速度","挤出流量","进度","剩余耗材"];currentIndex:[-1,2,3,4,5,8,10].indexOf(p.extra);onActivated:i=>{p.extra=[-1,2,3,4,5,8,10][i];plot.requestPaint()}}}
        }
    }
    Item {
        id:charts; x:0;y:header.height;width:parent.width-(p.app.narrow?244:272);height:parent.height-y
        property real split:.64
        Type {x:p.app.margin;y:12;text:D.time(p.shownStart)+"  至  "+D.time(p.shownEnd)+"   ·   "+D.duration((p.shownEnd-p.shownStart)/1000);color:Theme.ink2;px:13}
        Row {anchors.right:parent.right;anchors.rightMargin:12;y:7;spacing:5
            Tool {text:"后退";glyph:"undo";height:24;px:13;enabled:p.backStack.length>0;onClicked:{const v=p.backStack[p.backStack.length-1];p.backStack=p.backStack.slice(0,-1);p.start=v.a;p.end=v.b;p.refresh()}}
            Tool {text:"全时段";glyph:"expand";height:24;px:13;onClicked:p.setTime(p.range<0?1:p.range)}}
        Canvas {
            id:plot
            visible:p.snapshotMatches&&(bridge.preview||current?.generation===p.loadedSnapshot.generation)
            renderStrategy:Canvas.Threaded
            x:p.app.margin;y:40;width:parent.width-2*x;height:Math.max(150,parent.height*charts.split-80)
            objectName:"historyCanvas"
            readonly property var lines:p.extra<0?[0,1]:[0,1,p.extra]
            readonly property int gutter:94
            readonly property real area:Math.max(1,width-gutter-28)
            readonly property real rh:(height-62)/lines.length
            property var samples:p.activeRows
            property var compare:p.other

            // A layer is a set of genuine samples. Only camera coordinates,
            // axis bounds and layer opacity change while the time range moves.
            // In particular, no resampling ever bridges two batches or a gap.
            property var current:null
            property var coverage:null
            property var fading:[]
            property real progress:1
            property double fromEnd:0
            property double fromSpan:1
            property var fromBounds:[]
            readonly property double displayedEnd:current ? fromEnd+(current.end-fromEnd)*progress : p.end
            readonly property double displayedSpan:current ?
                (progress>=1?current.span:fromSpan*Math.pow(current.span/fromSpan,progress)) : Math.max(1,p.end-p.start)
            readonly property double displayedStart:displayedEnd-displayedSpan
            onSamplesChanged:Qt.callLater(rebuild)
            onCompareChanged:Qt.callLater(rebuild)
            onLinesChanged:Qt.callLater(rebuild)
            Component.onCompleted:Qt.callLater(rebuild)
            onProgressChanged:requestPaint()
            onVisibleChanged:if(visible)requestPaint()
            onWidthChanged:requestPaint()
            onHeightChanged:requestPaint()
            Connections {
                target:Theme
                function onKChanged(){if(plot.visible)plot.requestPaint()}
                function onAnimatedChanged(){
                    if(!Theme.animated){rangeMotion.stop();plot.progress=1;plot.fading=[];plot.coverage=null;plot.requestPaint()}
                }
            }
            NumberAnimation {
                id:rangeMotion;target:plot;property:"progress";from:0;to:1
                duration:390;easing.type:Easing.InOutCubic
                onFinished:{plot.fading=[];plot.coverage=null;plot.requestPaint()}
            }
            function xAt(t){return gutter+(t-displayedStart)*area/displayedSpan}
            function boundsAt(j) {
                const b=current?.bounds[j]||[0,1],a=fromBounds[j]||b
                return [a[0]+(b[0]-a[0])*progress,a[1]+(b[1]-a[1])*progress]
            }
            function snapshot(){
                const bounds=lines.map(()=>[Infinity,-Infinity])
                const lanes=lines.map(()=>[])
                const second=lines.map(()=>[])
                const maxGap=bridge.preview?1200000:5000
                function prepare(rows,paths){
                    let prev=null
                    for(const pt of rows){
                        const t=+pt.sample_real_utc_ms
                        const broken=prev && (prev.batch!==pt.batch||pt.gapBefore||t-prev.sample_real_utc_ms>maxGap)
                        for(let j=0;j<lines.length;j++){
                            const v=D.val(pt,lines[j])
                            if(broken)paths[j].push(t,null)
                            if(v==null||!Number.isFinite(v)){paths[j].push(t,null);continue}
                            paths[j].push(t,v)
                            const b=bounds[j]
                            b[0]=Math.min(v,b[0]);b[1]=Math.max(v,b[1])
                        }
                        prev=pt
                    }
                }
                prepare(samples,lanes);prepare(compare,second)
                for(const b of bounds){
                    if(!Number.isFinite(b[0])){b[0]=0;b[1]=1}
                    const pad=Math.max(1,(b[1]-b[0])*.2)
                    b[0]-=pad;b[1]+=pad
                }
                const intervals=[]
                for(let i=0;i<samples.length;++i){
                    const pt=samples[i], next=samples[i+1], t=+pt.sample_real_utc_ms
                    const stop=next && !next.gapBefore && next.batch===pt.batch && +next.sample_real_utc_ms-t<=maxGap ?
                        +next.sample_real_utc_ms:t
                    const fault=!!pt.active_fault_mask,n=intervals.length
                    if(n && intervals[n-2]===t && intervals[n-1]===fault)intervals[n-2]=stop
                    else intervals.push(t,stop,fault)
                }
                const commands=p.snapshotMatches?p.board.commands.filter(b=>b.deviceId===p.shownDevice&&(!p.shownBatch||b.batchId===p.shownBatch)&&+b.issuedUtcMs>=p.shownStart&&+b.issuedUtcMs<=p.shownEnd)
                    .map(b=>+b.issuedUtcMs):[]
                return {generation:p.loadedSnapshot.generation,end:p.shownEnd,span:Math.max(1,p.shownEnd-p.shownStart),bounds:bounds,lines:lines,
                        primary:lanes,secondary:second,intervals:intervals,alarms:p.events.map(a=>+a.raisedUtcMs),
                        commands:commands,device:p.shownDevice,batch:p.shownBatch,comparison:p.comparison}
            }
            function rebuild(){
                if(!bridge.preview && !p.snapshotMatches){
                    rangeMotion.stop();current=null;fading=[];coverage=null;progress=1;requestPaint();return
                }
                if(!p.shownEnd || !(p.shownEnd>p.shownStart))return
                const next=snapshot()
                const previous=current
                rangeMotion.stop()
                const a=displayedEnd,b=displayedSpan,axes=lines.map((_,j)=>boundsAt(j))
                const transition=previous && previous.primary[0].length && Theme.animated && p.visible
                    && (bridge.preview || previous.generation===p.loadedSnapshot.generation)
                const active=[]
                // Preview windows are slices of one immutable series. If one
                // slice covers both viewports, draw it once at full opacity.
                // This keeps common portions of the trace from dimming.
                const hadCoverage=!!coverage,prior=coverage||previous
                const shared=transition && bridge.preview && !fading.length &&
                    prior.device===next.device && prior.comparison===next.comparison &&
                    prior.batch===next.batch && prior.lines.join()===next.lines.join()
                const covers=data=>data.end>=Math.max(next.end,a) &&
                    data.end-data.span<=Math.min(next.end-next.span,a-b)
                coverage=shared ? (covers(next)?next:covers(prior)?prior:null) : null
                if(transition&&!coverage){
                    if(hadCoverage)active.push({data:prior,mix:1})
                    else {
                        for(const layer of fading){
                            const mix=layer.mix*(1-progress)
                            if(mix>.02)active.push({data:layer.data,mix:mix})
                        }
                        if(progress>.02)active.push({data:previous,mix:progress})
                    }
                }
                // Bound the number of layers even under continuous wheel input.
                fading=active.sort((x,y)=>y.mix-x.mix).slice(0,3)
                fromEnd=transition?a:next.end
                fromSpan=transition?b:next.span
                fromBounds=transition?axes:next.bounds
                current=next
                progress=transition?0:1
                if(transition)rangeMotion.start()
                requestPaint()
            }
            function paintLayer(c,data,opacity,axes){
                if(opacity<=.001)return
                c.globalAlpha=opacity
                c.lineJoin="bevel"
                const left=displayedStart,right=displayedEnd,scale=area/displayedSpan
                for(let j=0;j<lines.length;j++){
                    const y=j*rh,b=axes[j]
                    const slope=(rh-13)/(b[1]-b[0])
                    function draw(path,col){
                        if(!path?.length)return
                        c.strokeStyle=col;c.lineWidth=1.5;c.beginPath()
                        let connected=false
                        for(let i=0;i<path.length;i+=2){
                            if(path[i]<left && i+2<path.length && path[i+2]<left)continue
                            if(path[i]>right && i>=2 && path[i-2]>right)break
                            const sample=path[i+1]
                            if(sample===null){connected=false;continue}
                            const x=gutter+(path[i]-left)*scale,v=y+5+(b[1]-sample)*slope
                            if(!connected)c.moveTo(x,v)
                            else c.lineTo(x,v)
                            // Bound stroke tessellation for dense, rapidly alternating telemetry.
                            if(i>0 && i%48===0){c.stroke();c.beginPath();c.moveTo(x,v)}
                            connected=true
                        }
                        c.stroke()
                    }
                    c.save();c.beginPath();c.rect(gutter,y,area,rh);c.clip()
                    draw(data.primary[j],[Theme.hot,Theme.bedline,Theme.ink2][j])
                    draw(data.secondary[j],Theme.info)
                    c.restore()
                }
                const yy=height-52
                c.save();c.beginPath();c.rect(gutter,yy,area,33);c.clip()
                for(let i=0;i<data.intervals.length;i+=3){
                    const x=xAt(data.intervals[i]),endX=xAt(data.intervals[i+1])
                    if(endX<gutter||x>gutter+area)continue
                    c.fillStyle=data.intervals[i+2]?Theme.fault:Theme.fill
                    c.fillRect(x,yy,Math.max(1,endX-x),6)
                }
                c.fillStyle=Theme.warn
                for(const stamp of data.alarms)c.fillRect(xAt(stamp),yy+13,4,7)
                c.fillStyle=Theme.ink2
                for(const stamp of data.commands)c.fillRect(xAt(stamp),yy+26,3,6)
                c.restore()
            }
            onPaint:{
                const c=getContext("2d")
                c.reset()
                if(!current)return
                const axes=lines.map((_,j)=>boundsAt(j))
                for(let j=0;j<lines.length;j++){
                    const n=lines[j],y=j*rh,b=axes[j]
                    c.strokeStyle=Theme.line;c.lineWidth=1
                    for(let a=0;a<=4;a++){c.beginPath();c.moveTo(gutter,y+a*rh/4);c.lineTo(width-28,y+a*rh/4);c.stroke()}
                    if(n<2){
                        const limit=+(p.board.rule(n===0?"1":"4",current.device)?.threshold||0)/100
                        if(limit>b[0]&&limit<b[1]){
                            const yy=y+5+(b[1]-limit)/(b[1]-b[0])*(rh-13)
                            c.strokeStyle=Theme.fault;c.beginPath()
                            for(let u=gutter;u<width-28;u+=8){c.moveTo(u,yy);c.lineTo(u+4,yy)}c.stroke()
                        }
                    }
                }
                for(const layer of fading)paintLayer(c,layer.data,layer.mix*(1-progress),axes)
                paintLayer(c,coverage||current,coverage?1:progress,axes)
                c.globalAlpha=1
            }
            Repeater {model:plot.lines
                Column {required property int index;required property int modelData
                    y:index*plot.rh+4;spacing:1
                    Type {text:D.fields[modelData].label;medium:true;px:13}
                    Type {text:p.point?D.read(p.point,modelData):"—";px:13;color:[Theme.hot,Theme.bedline,Theme.ink2][index]}}}
            Column {y:parent.height-58
                Repeater {model:["状态","告警","指令"];Type {required property string modelData;text:modelData;px:12;height:14;color:Theme.ink3}}}
            Repeater {model:5;Type {required property int index;x:plot.gutter+plot.area*index/4-15;y:plot.height-18;text:D.time(plot.displayedStart+index*plot.displayedSpan/4).slice(0,5);px:12;color:Theme.ink3}}
            Rectangle {height:parent.height-22;width:1;color:Theme.ink2;visible:p.cursor>=0&&!!p.point&&x>=plot.gutter&&x<=plot.gutter+plot.area;x:p.point?plot.xAt(+p.point.sample_real_utc_ms):0}
            MouseArea {
                id:plotMouse;objectName:"historyPlot";anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.CrossCursor
                property real x0:0
                onPressed:m=>{x0=m.x;p.live=false}
                onReleased:m=>{if(Math.abs(m.x-x0)>10){const shift=(x0-m.x)/plot.area*(p.end-p.start);const t=Math.min(p.board.now,p.end+shift);p.start+=t-p.end;p.end=t;p.refresh()}}
                onPositionChanged:m=>{
                    if(!p.activeRows.length||pressed)return
                    let a=0,b=p.activeRows.length-1
                    while(a<b){const mid=(a+b)>>1;if(plot.xAt(+p.activeRows[mid].sample_real_utc_ms)<m.x)a=mid+1;else b=mid}
                    p.cursor=a
                }
                onExited:p.cursor=-1
                onWheel:e=>{p.zoom(e.angleDelta.y>0?.75:1.333,Math.max(0,Math.min(1,(e.x-plot.gutter)/plot.area)));e.accepted=true}
            }
        }
        Rectangle {x:p.app.margin+94;y:plot.y+plot.height+4;width:plot.area;height:22;radius:5;color:Theme.sunk;border.color:Theme.line2
            Rectangle {anchors.verticalCenter:parent.verticalCenter;width:parent.width;height:2;color:Theme.fill}
            MouseArea{anchors.fill:parent;cursorShape:Qt.PointingHandCursor;onClicked:m=>p.zoom(.5,m.x/width)}}
        Rectangle {
            id:splitter;y:charts.height*charts.split;width:parent.width;height:1;color:Theme.line2
            MouseArea {anchors.fill:parent;anchors.margins:-4;cursorShape:Qt.SplitVCursor;onPositionChanged:m=>{if(pressed)charts.split=Math.max(.53,Math.min(.8,mapToItem(charts,m.x,m.y).y/charts.height))}}
        }
        Type {x:p.app.margin;y:splitter.y+8;text:"采样记录    "+p.activeRows.length+" 行";medium:true;px:13}
        ReadTable {
            width:parent.width;y:splitter.y+33;height:Math.max(0,parent.height-y);selected:false
            rows:p.activeRows.slice().reverse()
            columns:[["采样时刻",15],["序号",11],["状态",10],["热端 °C",11],["热床 °C",11],["功率 %",11],["风扇 %",11],["进给 mm/s",13],["流量 g/min",13],["进度 %",11],["余料 g",10]]
            cells:r=>[D.time(r.sample_real_utc_ms),r.sample_seq||"—",{text:r.device_state?D.state(r):"—",tone:r.active_fault_mask?"fault":"ink2"},...[0,1,2,3,4,5,8,10].map(i=>D.val(r,i)?.toFixed(D.fields[i].digits)??"—")]
            onChosen:r=>{p.cursor=p.activeRows.indexOf(r);p.live=false}
        }
        MessagePane {y:40;empty:!p.activeRows.length;status:!p.activeRows.length?p.historyResult.state||"":"";error:p.historyResult.error||"";onRetry:p.refresh()}
    }
    Rectangle {x:charts.width;y:header.height;width:1;height:charts.height;color:Theme.line2}
    Column {
        x:charts.width+16;width:parent.width-x-16;y:header.height+10;spacing:8
        Type {text:(p.cursor<0?"最新采样":"游标读数")+"    "+D.time(p.point?.sample_real_utc_ms);medium:true;height:25}
        Repeater {model:[0,1,2,3,4,5,8,10]
            Row {required property int modelData;width:parent.width;Type {width:85;text:D.fields[modelData].label;px:13;color:Theme.ink3}
                Type {width:parent.width-85;horizontalAlignment:Text.AlignRight;text:p.point?D.read(p.point,modelData):"—";px:13}}}
        Rectangle {width:parent.width;height:1;color:Theme.line}
        Type {text:"时段告警   "+p.events.length+" 条";medium:true;height:30}
        Repeater {model:p.events.slice(0,5)
            Column {required property var modelData;spacing:3
                Type {text:p.board.alarmTitle(modelData);px:13}
                Type {text:D.time(modelData.raisedUtcMs)+"  "+D.phase(modelData.phase);px:13;color:Theme.ink3}}}
    }
}
