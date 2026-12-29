import QtQuick
import QtQuick.Controls
import QtCore
import "FleetUi"
import "Display.js" as D

Rectangle {
    id:p
    required property var app
    property var board:app.board
    color:Theme.canvas
    readonly property var types:["未确认告警","故障设备","离线设备",bridge.preview?"余料不足 500 g":"需补料预警","车间总览","待处理","最近告警","即将完成","交班清单","设备温度","指令记录","设备利用率","耗材","已完成任务","故障排名","时钟","便签","控制台状态"]
    readonly property var layouts:[
        [[0,0,0,2,2],[1,2,0,2,2],[2,0,2,2,2],[3,2,2,2,2],[4,4,0,4,4],[5,8,0,4,4],[6,0,4,4,4],[7,4,4,4,4],[8,8,4,4,4]],
        [[11,0,0,6,4],[12,6,0,6,4],[13,0,4,4,4],[14,4,4,4,4],[10,8,4,4,4]],
        [[4,0,0,6,5],[9,6,0,6,5],[15,0,5,3,3],[17,3,5,4,3],[16,7,5,5,3]]]
    property int preset:0
    property var tiles:saved.layouts[preset]||layouts[preset]
    property var undo:[]
    property int chosen:18
    property int tileSerial:0
    readonly property real col:(grid.width+12)/12
    readonly property real unit:Math.max(66,(grid.height+12)/8)
    // Rank once per complete fleet update. Keep the current delegates (and
    // scroll position) alive as long as the order has not changed.
    property var doneSoon:[]
    property var counts:[0,0,0,bridge.preview?0:null]
    readonly property string refillCountText:counts[3]===null?"—":String(counts[3])
    function remainingText(seconds){
        return board.preview?D.duration(seconds):"墙钟约 "+D.duration(D.wallSeconds(seconds,board.factor))
    }
    function updateTiles(){
        if(!visible || !board.loaded)return
        const finish=[],totals=[board.unacked,0,0,0]
        if(!board.preview){
            const ext=board.extensionReport
            // Low stock and empty spools are observations, even with no ETA.
            const urgent=ext?.zone_summaries.reduce((sum,z)=>sum+Number(z.refill_urgent_count),0)
            totals[3]=(urgent>0||ext?.refill_forecast.some(D.calculableRefill))?urgent:null
        }
        for(let id=1;id<=100;id++){
            const d=board.machine(id)
            if(!d)continue
            const grams=D.val(d,10)
            if(d.active_fault_mask)totals[1]++
            if(d.offline)totals[2]++
            if(bridge.preview && grams!==null && grams<500)totals[3]++
            if(!d.offline && !d.data_stale && d.device_state===2 && D.val(d,9)!==null)finish.push(d)
        }
        finish.sort((a,b)=>a.remaining_time_s-b.remaining_time_s || a.device_id-b.device_id)
        if(finish.length!==doneSoon.length || finish.some((d,i)=>d.device_id!==doneSoon[i].device_id))
            doneSoon=finish
        if(totals.some((n,i)=>n!==counts[i]))counts=totals
    }
    Component.onCompleted:updateTiles()
    onVisibleChanged:if(visible && board)updateTiles()
    Connections {target:p.board;function onRevisionChanged(){p.updateTiles()}}
    Connections {target:bridge;function onResultsChanged(){if(!bridge.preview)p.updateTiles()}}
    Settings {
        id:saved;category:bridge.preview?"previewBench":"liveBench"
        property var layouts:({})
        property string memo:""
        property var checks:["检查离线设备","核对耗材余量","复核待确认告警"]
        property var completed:[]
    }
    function commit(list,record=true){
        if(record)undo=undo.slice(-12).concat([tiles])
        saved.layouts=Object.assign({},saved.layouts,{[preset]:list})
    }
    function move(i,x,y,w,h) {
        const a=tiles.map(v=>v.slice())
        if(!a[i])return
        const t=a[i]
        t[3]=Math.max(2,Math.min(12,w));t[4]=Math.max(2,h)
        t[1]=Math.min(12-t[3],Math.max(0,x));t[2]=Math.max(0,y)
        const order=a.map((v,k)=>k).filter(n=>n!==i).sort((l,r)=>a[l][2]-a[r][2])
        const placed=[t]
        for(const k of order) {
            const v=a[k]
            let overlap
            while((overlap=placed.find(q=>q[1]<v[1]+v[3]&&q[1]+q[3]>v[1]&&q[2]<v[2]+v[4]&&q[2]+q[4]>v[2])))
                v[2]=overlap[2]+overlap[4]
            placed.push(v)
        }
        commit(a)
    }
    Row {
        id:tasks;x:p.app.margin;y:10;spacing:8
        Strip {options:["值班","统计","设备监控"];current:p.preset;cell:77;onPicked:i=>{p.preset=i;p.undo=[]}}
        Tool {text:"撤销";glyph:"undo";enabled:p.undo.length>0;onClicked:{p.commit(p.undo[p.undo.length-1],false);p.undo=p.undo.slice(0,-1)}}
        Tool {text:"恢复布局";outline:true;onClicked:p.commit(p.layouts[p.preset])}
        Tool {objectName:"benchAdd";text:"添加部件";glyph:"plus";primary:true;onClicked:add.open()
            FleetMenu {id:add;objectName:"benchMenu";y:32;height:Math.min(476,p.height-68)
                Repeater {model:p.types
                    FleetMenuItem{required property string modelData;required property int index;text:modelData
                        onTriggered:{const y=Math.max(0,...p.tiles.map(v=>v[2]+v[4]));p.commit(p.tiles.concat([[index,0,y,4,3]]));Qt.callLater(()=>grid.contentY=Math.max(0,grid.contentHeight-grid.height))}}}}}
    }
    Flickable {
        id:grid;x:p.app.margin;y:54;width:parent.width-x*2;height:parent.height-y-12;contentWidth:width
        contentHeight:Math.max(height,Math.max(0,...p.tiles.map(v=>v[2]+v[4]))*p.unit-12)
        clip:true;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar{}
        Repeater {
            model:p.tiles
            Rectangle {
                id:tile
                required property int index
                required property var modelData
                property int kind:modelData[0]
                x:modelData[1]*p.col+moveDrag.translation.x
                y:modelData[2]*p.unit+moveDrag.translation.y
                width:Math.max(100,modelData[3]*p.col-12+resize.translation.x)
                height:Math.max(100,modelData[4]*p.unit-12+resize.translation.y)
                z:moveDrag.active||resize.active?4:1
                color:hover.hovered?Theme.plate:Theme.surface;radius:7;clip:true
                Behavior on color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
                border.color:moveDrag.active||resize.active?Theme.accent:hover.hovered?Theme.line2:Theme.line
                Behavior on border.color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
                HoverHandler {id:hover}
                Item {
                    width:parent.width;height:32
                    Type {x:12;height:32;width:parent.width-42;color:Theme.ink2;px:13;text:p.types[tile.kind]}
                    DragHandler {id:moveDrag;target:null;cursorShape:Qt.SizeAllCursor
                        onActiveChanged:if(!active)Qt.callLater(p.move,tile.index,Math.round(tile.x/p.col),Math.round(tile.y/p.unit),tile.modelData[3],tile.modelData[4])}
                    Tool {anchors.right:parent.right;glyph:"close";hint:"移除此部件";opacity:hover.hovered?1:0;enabled:opacity>0;onClicked:p.commit(p.tiles.filter((v,i)=>i!==tile.index))}
                }
                Item {
                    id:body;x:12;y:36;width:parent.width-24;height:parent.height-y-10;clip:true
                    Type {visible:tile.kind<4;anchors.verticalCenter:parent.verticalCenter;text:tile.kind===3?p.refillCountText:String(p.counts[tile.kind]??0);medium:true;numeric:true;px:40;color:tile.kind<=1?Theme.fault:Theme.warn}
                    Loader {anchors.fill:parent;sourceComponent:tile.kind===4?map:tile.kind===8?checklist:tile.kind===9?temp:tile.kind===16?memo:
                            tile.kind>=11&&tile.kind<=13?chart:tile.kind===15?clock:tile.kind>=5?entries:null
                        property int kind:tile.kind}
                }
                Item {
                    anchors.bottom:parent.bottom;anchors.right:parent.right;width:18;height:18
                    HoverHandler {cursorShape:Qt.SizeFDiagCursor}
                    DragHandler {id:resize;cursorShape:Qt.SizeFDiagCursor;target:null
                        onActiveChanged:if(!active)Qt.callLater(p.move,tile.index,tile.modelData[1],tile.modelData[2],Math.round((tile.width+12)/p.col),Math.round((tile.height+12)/p.unit))}
                }
            }
        }
    }
    Component {id:map
        Grid {
            id:m;columns:10;spacing:2
            Repeater {model:100
                Rectangle {
                    required property int index
                    readonly property int idNumber:Math.floor(index/50)*50+Math.floor(index%10/5)*25+(Math.floor(index/10)%5)*5+index%5+1
                    property var d:p.board.machine(idNumber)
                    width:(m.width-18)/10;height:(m.height-18)/10;radius:2
                    color:d?.active_fault_mask?Theme.faultFill:d?.offline?Theme.warn:d?.device_state===2?Theme.fill:Theme.line
                    TapHandler {onTapped:p.app.go(0,{deviceId:parent.idNumber})}
                }}
        }}
    Component {id:entries
        ListView {
            id:lines
            property int k:parent.kind
            clip:true
            model:k===5?p.board.queue:k===6?p.board.alarms:k===7?p.doneSoon:k===10?p.board.commands:k===14?p.board.stats.topFaults||[]:
                [{label:"控制通道",value:bridge.preview?"模拟":bridge.health.ctrlReady?"已握手":"未握手"},{label:"数据通道",value:bridge.preview?"模拟":bridge.health.dataReady?"已握手":"未握手"},{label:"存储",value:bridge.preview?"模拟":bridge.health.storageDegraded?"降级":"正常"}]
            delegate:Item {
                required property var modelData
                readonly property var r:modelData
                readonly property int idNumber:r.id||r.deviceId||r.device_id||0
                height:29;width:lines.width
                HoverHandler {id:entryHover;cursorShape:parent.idNumber?Qt.PointingHandCursor:Qt.ArrowCursor}
                HoverFill {anchors.fill:parent;radius:5;active:entryHover.hovered}
                Type {width:46;px:13;height:29;text:parent.idNumber?D.id(parent.idNumber):"";medium:true}
                Type {
                    x:parent.idNumber?46:0;width:parent.width-x-2;height:29;px:13
                    color:parent.r.fault&&lines.k===5?Theme.fault:Theme.ink2
                    text:lines.k===5?parent.r.title:lines.k===6?p.board.alarmTitle(parent.r):lines.k===7?p.remainingText(parent.r.remaining_time_s):
                         lines.k===10?D.command(parent.r.cmdType)+"    "+D.lifecycle(parent.r.lifecycle):lines.k===14?D.faultName(parent.r.fault)+"    "+parent.r.count:parent.r.label+"   "+parent.r.value
                }
                TapHandler {onTapped:if(parent.idNumber)p.app.go(0,{deviceId:parent.idNumber})}
            }
        }}
    Component {id:clock;Type {text:D.time(p.board.now);px:30;medium:true;numeric:true}}
    Component {id:memo;TextArea {text:saved.memo;color:Theme.ink1;placeholderTextColor:Theme.ink3;font.family:Theme.family;font.pixelSize:14;padding:8
        background:Rectangle{color:Theme.sunk;border.color:parent.activeFocus?Theme.accent:Theme.controlEdge;radius:6}
        placeholderText:"添加便签";wrapMode:TextEdit.Wrap;onTextChanged:if(activeFocus)saved.memo=text}}
    Component {id:chart
        Timeline {
            id:widgetBars
            property int k:parent.kind
            objectName:"benchBars"+k
            drawTop:22;bottomGutter:2
            suffix:k===11?"%":k===12?" kg":" 件"
            BarHeading {chart:widgetBars;height:20}
            values:bridge.preview?p.board.sample.hours.map(h=>k===11?h.util*100:k===12?h.consumed_mg/1e6:h.completed):[]}}
    Component {id:temp
        Column {spacing:8
            Picker {model:Array.from({length:100},(_,i)=>D.id(i+1));currentIndex:p.chosen-1;onActivated:i=>p.chosen=i+1}
            MiniChart {width:parent.width;height:Math.max(90,parent.height-40);property var c:bridge.preview?p.board.sample.curves[p.chosen-1]:null
                times:c?c.hot.map((v,i)=>c.utc+1000*i):[];series:[{label:"热端",values:c?.hot||[],colorRole:"hot",unit:"°C",span:10},{label:"热床",values:c?.bed||[],colorRole:"bedline",unit:"°C",span:8}]}
        }}
    Component {id:checklist
        Item {
            ListView {width:parent.width;height:parent.height-36;model:saved.checks;clip:true
                delegate:FleetCheck {required property int index;required property string modelData
                    width:ListView.view.width;text:modelData;checked:saved.completed.includes(index)
                    onToggled:saved.completed=checked?saved.completed.concat([index]):saved.completed.filter(i=>i!==index)}}
            FleetField {objectName:"newHandoff";anchors.bottom:parent.bottom;width:parent.width;placeholderText:"新增交班事项";onAccepted:if(text.trim()){saved.checks=saved.checks.concat([text.trim()]);clear()}}
        }}
}
