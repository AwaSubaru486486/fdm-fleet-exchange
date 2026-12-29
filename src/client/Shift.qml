import QtQuick
import QtQuick.Controls
import QtCore
import "FleetUi"
import "Display.js" as D

Rectangle {
    id:p
    required property var app
    readonly property var board:app.board
    property int plan:0
    property int selected:0
    readonly property var shifts:buildShifts()
    readonly property var curr:shifts[selected]
    readonly property var prev:shifts[selected+1]
    readonly property var summary:totals(curr,0)
    readonly property var prior:totals(prev,0)
    color:Theme.canvas
    function buildShifts(){
        if(!bridge.preview)return []
        const out=[],start=new Date(board.sample.now)
        start.setMinutes(0,0,0)
        const names=plan?["白班","夜班"]:["夜班","早班","中班"]
        const slots=plan?[8,20]:[0,8,16]
        for(let i=0;i<37;i++){
            const h=+start-3600000*i,d=new Date(h),index=slots.indexOf(d.getHours())
            if(index<0)continue
            const end=h+(plan?12:8)*3600000
            const matches=board.sample.hours.map((v,k)=>v.t0>=h&&v.t0<end?k:-1).filter(k=>k>=0)
            if(matches.length)out.push({name:(d.getMonth()+1)+"月"+d.getDate()+"日 "+names[index],start:h,end:end,hours:matches})
        }
        return out
    }
    function totals(s,index){
        if(!s||!bridge.preview)return []
        const a=s.hours.map(i=>board.sample.periods[index][i])
        const sum=i=>a.reduce((t,h)=>t+h[i],0),n=sum(0)+sum(1)
        return [sum(5)?100*sum(4)/sum(5):null,n?100*sum(0)/n:null,sum(0),sum(1),sum(2)/1000000,sum(3),
                 board.alarms.filter(r=>r.raisedUtcMs>=s.start && r.raisedUtcMs<s.end).length]
    }
    function fmt(v,i){
        if(v==null)return "—"
        return i<2?v.toFixed(1)+"%":i===4?v.toFixed(1)+" kg":String(v)
    }
    Settings {id:notes;category:"shift";property var values:({})}
    Column {
        x:Math.max(20,(p.width-1030)/2);y:24;width:185;spacing:15
        FieldBox {label:"班次";Picker {width:180;model:p.shifts.map(v=>v.name);currentIndex:p.selected;onActivated:i=>p.selected=i}}
        FieldBox {label:"排班";Strip {options:["三班制","两班制"];cell:87;current:p.plan;onPicked:i=>{p.selected=0;p.plan=i}}}
        Tool {text:"打印报表";glyph:"download";enabled:!!p.curr;outline:true;onClicked:bridge.printShift(paper)}
        Type {text:"A4 纵向";color:Theme.ink3;px:13}
    }
    Flickable {
        x:Math.max(20,(p.width-1030)/2)+215; width:Math.min(810,p.width-x-12);height:parent.height
        contentHeight:paper.height+40;contentWidth:paper.width;clip:true
        ScrollBar.vertical:ScrollBar{}
        Rectangle {
            id:paper
            width:794;height:1123;color:"white";y:20
            component PrintText:Type {color:"#27231f";px:14}
            Column {
                x:56;y:42;width:682;spacing:10
                Row {
                    width:parent.width
                    PrintText {px:24;medium:true;width:418;text:"车间班次报表"}
                    PrintText {width:264;horizontalAlignment:Text.AlignRight;text:"生成时间   "+D.time(p.board.now)}
                }
                PrintText {text:p.curr?p.curr.name+"    "+D.time(p.curr.start).slice(0,5)+" – "+D.time(p.curr.end).slice(0,5)+"     ·     模拟预览":""}
                Rectangle {height:2;width:682;color:"#24201d"}
                Repeater {
                    model:["","设备利用率","任务完成率","完成任务","取消任务","耗材","故障次数","告警"]
                    Column {
                        required property int index;required property string modelData
                        Row {
                            PrintText {text:modelData;width:220;height:24}
                            Repeater {model:3
                                PrintText {
                                    required property int index
                                    readonly property int n:parent.parent.index-1
                                    width:154;height:24;medium:index===0;horizontalAlignment:Text.AlignRight
                                    text:n<0?["本班","上一班","变化"][index]:index===0?p.fmt(p.summary[n],n):index===1?p.fmt(p.prior[n],n):
                                         p.prior[n]==null||p.summary[n]==null?"—":n<2?(p.summary[n]-p.prior[n]).toFixed(1)+" 个百分点":p.fmt(p.summary[n]-p.prior[n],n)
                                }}
                        }
                        Rectangle {width:682;height:1;color:"#d9d4cb"}
                    }}
                Item {height:8;width:1}
                Row {spacing:30
                    Repeater {model:2
                        Column {required property int index;spacing:10;width:325
                            PrintText {text:parent.index?"每小时完成任务":"每小时利用率";medium:true}
                            Timeline {objectName:parent.index?"shiftJobs":"shiftUtil";interaction:"quiet";paper:true
                                width:325;height:128;tone:"#a79c8e";maximum:parent.index?Math.max(1,...values):100
                                values:p.curr?p.curr.hours.map(i=>parent.index?p.board.sample.hours[i].completed:p.board.sample.hours[i].util*100):[]}}}}
                PrintText {medium:true;text:"分区统计"}
                Repeater {
                    model:5
                    Row {id:zone;required property int index;readonly property var vals:p.totals(p.curr,index)
                        PrintText {text:zone.index?"ABCD"[zone.index-1]+" 区":"分区";width:82}
                        Repeater {model:6
                            PrintText {required property int index;width:100;horizontalAlignment:Text.AlignRight
                                text:zone.index?p.fmt(zone.vals[index],index):["利用率","完成率","完成","取消","耗材","故障"][index]}}}
                }
                Rectangle {width:682;height:1;color:"#d9d4cb"}
                PrintText {medium:true;text:"待交接事项"}
                PrintText {text:"本班告警  "+(p.summary[6]??"—")+" 条    ·    统计覆盖  "+(p.curr?.hours.length??0)+" 个小时段"}
                PrintText {medium:true;text:"交接备注"}
                TextArea {id:remarks;width:682;height:116;color:"#33302a";font.pixelSize:14;wrapMode:TextEdit.Wrap
                    placeholderText:"输入交接备注";background:Rectangle{radius:6;border.color:"#d9d4cb"}
                    text:p.curr?notes.values[p.curr.name]||"":""
                    onEditingFinished:if(p.curr)notes.values=Object.assign({},notes.values,{[p.curr.name]:text})}
                PrintText {text:"交班人 ___________________                            接班人 ___________________"}
            }
        }
    }
    MessagePane {empty:!p.curr;label:"暂无班次统计数据"}
}
