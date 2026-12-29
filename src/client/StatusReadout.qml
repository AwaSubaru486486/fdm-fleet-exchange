import QtQuick
import QtQuick.Controls
import "FleetUi"

import "Display.js" as D

Item {
    id:bar
    required property var device
    required property bool safeMode
    readonly property bool tight:width<820
    readonly property bool mini:width<674
    property var lastDevice:null
    readonly property var d:device||lastDevice
    property real extent:device?1:0
    onDeviceChanged:if(device)lastDevice=device
    onExtentChanged:if(!extent&&!device)lastDevice=null
    Behavior on extent {enabled:Theme.animated;NumberAnimation{duration:Theme.duration2;easing.type:Easing.InOutQuad}}
    readonly property int state:d?.device_state??0
    readonly property color statusColor:d?.active_fault_mask?Theme.fault:
        d?.offline||d?.data_stale||d?.awaiting_first_beat?Theme.ink3:
        [Theme.ink3,Theme.info,Theme.ok,Theme.warn,Theme.fault,Theme.warn][state]||Theme.ink3
    readonly property string status:!d?"":d.offline?"离线":d.awaiting_first_beat?"待首拍":d.data_stale?"已过期":D.state(d)
    readonly property string fault:d?.active_fault_mask?D.faults(d).map(r=>r.label).join("、"):""
    clip:true
    component Cell:Type {
        height:bar.height;px:bar.mini?12:13;color:Theme.ink2;numeric:true
    }
    Cell {
        text:bar.safeMode?"安全平面模式":"选择设备查看实时读数"
        opacity:Math.max(0,1-bar.extent*2)
    }
    Row {
        id:line
        height:parent.height
        opacity:Math.max(0,bar.extent*2-1)
        Cell {objectName:"footMachine";width:bar.mini?34:45;medium:true;color:Theme.ink1;text:bar.d?D.id(bar.d.device_id):""}
        Cell {width:bar.mini?36:bar.tight?91:106;text:!bar.d?"":bar.mini?"ABCD"[D.zone(bar.d.device_id)]+" 区":D.place(bar.d.device_id)}
        Item {
            width:bar.mini?72:85;height:bar.height
            PulseDot {x:5;size:8;spread:7;anchors.verticalCenter:parent.verticalCenter;tone:bar.statusColor
                pulsing:!!bar.d&&(bar.state===2||!!bar.d.active_fault_mask)}
            Cell {x:21;text:bar.status;color:Theme.ink1}
        }
        Cell {objectName:"footAlarms";width:bar.mini?72:bar.tight?86:104
            text:!bar.d?"":(bar.d.unacknowledged_count||0)+" 条未确认"
            color:!bar.d?.unacknowledged_count?Theme.ink3:[Theme.info,Theme.warn,Theme.fault][bar.d.highest_unacknowledged]}
        Repeater {
            model:[["热端",0,"°C",1],["热床",1,"°C",1],["进度",8,"%",0],["余料",10,"g",0]]
            Item {
                required property int index
                required property var modelData
                objectName:"footMetric"+index
                readonly property var val:bar.d?D.val(bar.d,modelData[1]):null
                height:bar.height;width:(bar.mini?86:bar.tight?100:114)-(index===2?15:0)
                Cell {text:modelData[0];color:Theme.ink3}
                Cell {x:bar.mini?25:31;width:parent.width-x-(bar.mini?23:31);horizontalAlignment:Text.AlignRight
                    color:Theme.ink1;text:parent.val===null?"—":Number(parent.val).toFixed(modelData[3])}
                Cell {x:parent.width-(bar.mini?20:28);text:parent.val===null?"":modelData[2]}
            }
        }
        Cell {text:bar.fault;color:Theme.fault;width:Math.max(0,bar.width-x);visible:!bar.mini}
    }
}
