import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Item {
    id:p
    required property var app
    readonly property var board:app.board
    readonly property var jobs:bridge.preview?board.sample.jobs:[]
    readonly property int cut:Math.floor(jobs.length*.7)
    readonly property var fit:calculate()
    readonly property var output:project()
    function calculate(){
        if(jobs.length<40)return {scores:[],pairs:[],x:0,y:0,b:0}
        const train=jobs.slice(0,cut),test=jobs.slice(cut)
        const mean=i=>train.reduce((v,j)=>v+j[i],0)/cut
        const x=mean(2),y=mean(3),z=mean(4)
        let xx=0,yy=0,xy=0,xz=0,yz=0
        for(const j of train){xx+=(j[2]-x)**2;yy+=(j[3]-y)**2;xy+=(j[2]-x)*(j[3]-y);xz+=(j[2]-x)*(j[4]-z);yz+=(j[3]-y)*(j[4]-z)}
        const den=xx*yy-xy*xy
        const a=den?(xz*yy-yz*xy)/den:0,b=den?(yz*xx-xz*xy)/den:0,c=z-a*x-b*y
        const pairs=test.map(j=>[j[4],c+a*j[2]+b*j[3],j[3],z])
        const scores=[3,2,1].map(k=>pairs.reduce((v,q)=>v+Math.abs(q[k]-q[0]),0)/test.length)
        return {scores:scores,pairs:pairs,x:a,y:b,b:c}
    }
    function project(){
        if(jobs.length<40)return []
        const rev=board.revision,rows=[]
        for(let i=1;i<=100;i++){
            const d=board.machine(i),s=D.val(d,9),g=D.val(d,10)
            if(d?.device_state!==2||s===null||g===null)continue
            const need=Math.max(0,fit.x*s/60+fit.b)
            rows.push({id:i,need:need,remaining:g-need})
        }
        return rows.sort((a,b)=>a.remaining-b.remaining)
    }
    Column {
        x:app.margin;y:22;width:parent.width-400-app.margin*2;spacing:16
        Type {text:"单件耗材预测";px:20;medium:true}
        Type {text:"已完成 "+p.jobs.length+" 件    训练样本 "+p.cut+"    测试样本 "+(p.jobs.length-p.cut);color:Theme.ink2}
        Type {text:"平均绝对误差";medium:true}
        Repeater {model:p.fit.scores
            Row {required property int index;required property var modelData;spacing:12
                Type {width:100;text:["历史均值","计划耗材","线性回归"][index]}
                Item {width:Math.max(80,p.width-695);height:19
                    Rectangle {height:9;y:5;width:Math.max(2,parent.width*modelData/Math.max(.01,...p.fit.scores));color:index===2?Theme.accent:Theme.fill}}
                Type {text:modelData.toFixed(2)+" g";medium:true}
            }}
        Rectangle {width:parent.width;height:1;color:Theme.line}
        Type {text:"预测值与实际值  /  g";medium:true}
        Canvas {id:plot;width:parent.width;height:Math.max(165,p.height-330)
            onVisibleChanged:if(visible)requestPaint()
            Connections {target:Theme;function onKChanged(){if(plot.visible)plot.requestPaint()}}
            onPaint:{
                const c=getContext("2d");c.reset()
                const m=p.fit.pairs.reduce((max,v)=>Math.max(max,v[0],v[1]),1)
                c.strokeStyle=Theme.line;c.beginPath()
                for(let i=0;i<=6;i++){c.moveTo(0,i*height/6);c.lineTo(width,i*height/6);c.moveTo(width*i/6,0);c.lineTo(width*i/6,height)}
                c.stroke();c.strokeStyle=Theme.fill;c.beginPath();c.moveTo(0,height);c.lineTo(width,0);c.stroke()
                c.fillStyle=Theme.alpha(Theme.accent,.72)
                for(const v of p.fit.pairs){c.beginPath();c.arc(v[0]/m*width,height-v[1]/m*height,2.4,0,6.29);c.fill()}
            }}
    }
    Rectangle {width:1;x:p.width-398;height:p.height;color:Theme.line}
    Item {width:398;anchors.right:parent.right;height:parent.height
        Type{x:16;y:20;text:"当前任务剩余用量 · 估算";medium:true;px:16}
        ReadTable {y:65;width:parent.width;height:parent.height-y;rows:p.output;columns:[["设备",25],["预计还需",39],["完工后余量",36]]
            cells:r=>[D.id(r.id),Math.round(r.need)+" g",{text:Math.round(r.remaining)+" g",tone:r.remaining<0?"warn":"ink1"}]
            onChosen:r=>p.app.go(0,{deviceId:r.id})}}
    MessagePane{empty:p.jobs.length<40;label:"有效样本不足，至少需要 40 条已完成任务"}
}
