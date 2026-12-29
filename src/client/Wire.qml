import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Item {
    id:p
    required property var app
    property int channel:0
    property int mode:0
    property int selected:0
    property int modified:-1
    readonly property var rows:bridge.preview?app.board.sample.frames.filter(f=>!channel||f.channel===channel):[]
    readonly property var frame:rows[selected]
    property int consumed:0
    readonly property int split:Math.min(480,width*.38)
    Row {
        x:app.margin;y:16;spacing:12
        Strip {options:["全部","控制","数据"];current:p.channel;onPicked:i=>{p.selected=0;p.channel=i;p.modified=-1}}
        Type {text:p.rows.length+" 帧";color:Theme.ink3;height:30}
    }
    ReadTable {
        x:0;y:62;width:p.split;height:parent.height-y;rows:p.rows;keyOf:r=>r.stamp;selectedKey:p.frame?.stamp??0
        columns:[["时刻",21],["通道",16],["消息",19],["方向",13],["序号",15],["字节",16]]
        cells:r=>[D.time(r.stamp),r.channel===1?"控制":"数据",r.type,r.direction==="in"?"接收":"发送",r.seq,r.length]
        onChosen:r=>{p.selected=p.rows.findIndex(x=>x.stamp===r.stamp);p.modified=-1;p.consumed=0}
    }
    Rectangle{x:p.split;y:0;width:1;height:parent.height;color:Theme.line2}
    Flickable {
        x:p.split+20;y:15;width:parent.width-x-20;height:parent.height-y;clip:true;contentHeight:body.height+16
        Column {
            id:body;width:parent.width;spacing:16
            Row {spacing:10
                Strip {options:["逐字节","分帧"];current:p.mode;onPicked:i=>p.mode=i}
                Tool {glyph:"chevron-left";text:"上一帧";enabled:p.selected>0;onClicked:{p.selected--;p.modified=-1}}
                Tool {glyph:"chevron-right";text:"下一帧";enabled:p.selected<p.rows.length-1;onClicked:{p.selected++;p.modified=-1}}
                Tool {glyph:"refresh";text:"复原";onClicked:{p.modified=-1;p.consumed=0}}}
            Type {text:(p.frame?.type||"")+"    "+(p.frame?.length||0)+" 字节";medium:true;px:19}
            Row {spacing:18
                Type {text:"帧头   44 B";color:Theme.info}
                Type {text:"载荷   "+Math.max(0,(p.frame?.length||48)-48)+" B";color:Theme.ink2}
                Type {text:"帧尾   4 B";color:Theme.warn}}
            Column {visible:!p.mode;width:parent.width;spacing:12
                Grid {
                    id:bytes;columns:16;spacing:3
                    Repeater {model:p.frame?.bytes||[]
                        Rectangle {
                            id:b;required property int index;required property int modelData
                            height:27;width:Math.floor((body.width-48)/16);radius:2
                            color:p.modified===index?Theme.faultBg:hover.containsMouse?Theme.raised:index<44?Theme.infoBg:Theme.sunk
                            Behavior on color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
                            Type {anchors.centerIn:parent;px:13;numeric:true;text:(b.modelData^(p.modified===b.index?1:0)).toString(16).toUpperCase().padStart(2,"0")
                                color:p.modified===b.index?Theme.fault:b.index<44?Theme.info:Theme.ink1}
                            MouseArea{id:hover;anchors.fill:parent;cursorShape:Qt.PointingHandCursor;hoverEnabled:true;onClicked:p.modified=p.modified===b.index?-1:b.index}
                        }}
                }
                Type {text:"前 "+(p.frame?.bytes.length||0)+" 字节    ·    CRC32   "+(p.frame?.crc||[]).map(x=>x.toString(16).padStart(2,"0")).join(" ");color:Theme.ink2}
                Type {text:p.modified<0?"原始模拟帧":p.modified<4?"帧头标识无效":"模拟单比特错误 · 校验失败";color:p.modified<0?Theme.ok:Theme.fault;medium:true}
                Rectangle {width:parent.width;height:1;color:Theme.line}
                Repeater {model:[["帧头标识","FDM1"],["协议版本","1.0"],["通道",p.frame?.channel===1?"CTRL":"DATA"],["连接代次",String(p.frame?.gen??"—")],["帧序号",String(p.frame?.seq??"—")]]
                    Row {required property var modelData;Type {width:154;text:modelData[0];color:Theme.ink3}Type {text:modelData[1];medium:true}}}
            }
            Column {visible:!!p.mode;spacing:16;width:parent.width
                Type {text:"接收缓冲区    "+p.consumed+" / "+p.rows.reduce((n,r)=>n+r.length,0)+" B"}
                FleetSlider {width:parent.width;from:0;to:p.rows.reduce((n,r)=>n+r.length,0);stepSize:1;value:p.consumed;onMoved:p.consumed=value}
                Type {text:{let n=p.consumed,i=0;for(const r of p.rows){if(n<r.length)break;n-=r.length;i++}
                    return "完整帧  "+i+"    剩余字节  "+n+"    "+(n>0?"等待后续数据":"缓冲区已清空")}}
                Tool {text:"接收 1 460 字节";glyph:"plus";outline:true;onClicked:p.consumed=Math.min(p.consumed+1460,p.rows.reduce((n,r)=>n+r.length,0))}
            }
        }
    }
    MessagePane{empty:!bridge.preview;label:"当前未接入协议帧日志"}
}
