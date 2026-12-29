import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Item {
    id:p
    required property var app
    readonly property var board:app.board
    property var coeff:[220,12,45,.8,.55]
    property int idleMinutes:20
    property var readings:load()
    property var output:compute()
    function load(){
        if(!bridge.preview)return []
        const result=[]
        for(let i=0;i<100;i++){
            const s=board.sample.series[i],a=[]
            let j=0
            for(let n=0;n<144;n++){
                const t=board.sample.now-(143-n)*600000
                while(j+1<s.length&&s[j+1][0]<=t)j++
                const x=s[j]
                a.push(x&&Math.abs(x[0]-t)<720000 && !(x[10]&48)?[x[4]/10000,x[12]]:null)
            }
            result.push(a)
        }
        return result
    }
    function compute(){
        const hours=Array(24).fill(0),devs=[],groups=[0,0,0,0]
        let valid=0,saved=0
        for(const samples of readings){
            let idle=0,kwh=0
            for(let i=0;i<samples.length;i++){
                const s=samples[i]
                if(!s){idle=0;continue}
                const k=(coeff[1]+coeff[0]*s[0]+(s[1]===2?coeff[2]:0))/6000
                if(s[1]===1)idle++;else idle=0
                if(idle>idleMinutes/10)saved+=coeff[0]*s[0]/6000
                valid++;kwh+=k;hours[Math.floor(i/6)]+=k;groups[s[1]===2?0:s[1]===1?1:s[1]===4?2:3]+=k
            }
            devs.push(kwh)
        }
        return {hours:hours,groups:groups,valid:valid,total:hours.reduce((a,b)=>a+b,0),saved:saved,peak:devs.indexOf(Math.max(...devs))+1}
    }
    Flickable {
        width:parent.width-p.app.side;height:parent.height;contentHeight:main.height+30;clip:true
        ScrollBar.vertical:ScrollBar{}
        Column {
            id:main;x:p.app.margin;y:18;width:parent.width-x*2;spacing:19
            BarHeading {chart:energy;text:"近 24 小时用电量 · 估算";medium:true;px:16;color:Theme.ink1;height:24}
            Row {spacing:25
                Type {text:p.output.total.toFixed(1)+" kWh";px:42;medium:true;numeric:true}
                Column {spacing:4;Type{text:"电费    "+(p.output.total*p.coeff[3]).toFixed(2)+" 元";px:16}
                    Type{text:"碳排放    "+(p.output.total*p.coeff[4]).toFixed(1)+" kg 二氧化碳";color:Theme.ink2}}}
            Row {width:parent.width;Repeater{model:p.output.groups;Rectangle {required property var modelData;required property int index;height:10;width:Math.max(0,main.width*modelData/Math.max(.01,p.output.total));color:[Theme.fill,Theme.bedline,Theme.fault,Theme.warn][index]}}}
            Flow {width:parent.width;spacing:main.width<580?10:24;Repeater {model:["打印","空闲","故障","暂停 / 停止中"]
                Type {required property int index;required property string modelData;text:modelData+"  "+p.output.groups[index].toFixed(1)+" kWh";color:Theme.ink2}}}
            Timeline {id:energy;objectName:"energyHours";interaction:"click";width:parent.width;height:180;values:p.output.hours;start:p.board.now-86400000;end:p.board.now;suffix:" kWh"}
            Rectangle {height:1;width:parent.width;color:Theme.line}
            Row {spacing:16;Type {text:"空闲阈值";height:30}
                FleetSlider {value:p.idleMinutes;from:0;to:120;stepSize:10;onMoved:p.idleMinutes=value}
                Type {text:p.idleMinutes+" 分钟";height:30;color:Theme.ink2}}
            Type {text:"预计可节电  "+p.output.saved.toFixed(2)+" kWh    ·    "+(p.output.saved*p.coeff[3]).toFixed(2)+" 元";medium:true;px:20}
            Type {text:"用电量最高设备   "+D.id(p.output.peak)+"      样本覆盖率   "+(100*p.output.valid/14400).toFixed(1)+"%";color:Theme.ink2}
        }
        MessagePane{empty:!bridge.preview;label:"暂无分时功率样本"}
    }
    Rectangle {x:parent.width-p.app.side;height:parent.height;width:1;color:Theme.line}
    Flickable {
        anchors.right:parent.right;width:p.app.side;height:parent.height;clip:true
        contentWidth:width;contentHeight:controls.height+36
        interactive:contentHeight>height;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        Column {
            id:controls;x:20;y:18;width:p.app.side-40;spacing:16
            Type {text:"系数";medium:true;px:16}
            Repeater {model:["加热额定功率","待机功率","运动功率","电价","碳排放因子"]
                FieldBox {id:f;required property int index;required property string modelData;label:f.modelData
                    Row {spacing:12
                        FleetField {width:158;height:32;text:String(p.coeff[f.index]);validator:DoubleValidator {bottom:0;top:10000;locale:"C";decimals:3}
                            onEditingFinished:{let c=p.coeff.slice();if(acceptableInput)c[f.index]=+text;p.coeff=c;text=String(c[f.index])}}
                        Type {text:["W","W","W","元/kWh","kg/kWh"][f.index];height:32;color:Theme.ink3}
                    }
                }}
            Tool {text:"恢复默认值";glyph:"undo";outline:true;onClicked:p.coeff=[220,12,45,.8,.55]}
        }
    }
}
