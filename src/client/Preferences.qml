import QtQuick
import QtQuick.Controls
import "FleetUi"

Drawer {
    id: drawer
    required property var app
    readonly property var cfg:app.prefs
    width:376;height:app.height;edge:Qt.RightEdge
    y:Math.max(0,(Overlay.overlay?.height??height)-height)
    modal:true
    background:FleetSurface {radius:12;veil:.71}
    component Heading:Type {px:16;medium:true;height:28}
    component Option:Row {
        property string title:""
        property string keyName:""
        width:parent.width
        Type {id:caption;text:parent.title;width:parent.width-52;height:34}
        FleetSwitch {Accessible.name:caption.text;height:34;checked:!!drawer.cfg[parent.keyName];onToggled:drawer.cfg[parent.keyName]=checked}
    }
    Column {
        x:22;width:parent.width-44;spacing:10
        Item {height:10;width:1}
        Row {width:parent.width
            Type {text:"设置";px:20;medium:true;width:parent.width-34;height:34}
            Tool {glyph:"close";hint:"关闭";onClicked:drawer.close()}
        }
        Flickable {
            width:parent.width;height:Math.max(100,drawer.height-130);contentHeight:items.height;clip:true
            ScrollBar.vertical:ScrollBar{}
            Column {
                id:items;width:parent.width-10;spacing:10
                Heading {text:"外观"}
                Strip {options:["夜间","日间"];current:Theme.dark?0:1;cell:123;onPicked:i=>drawer.cfg.night=i===0}
                Option {title:"动态过渡";keyName:"motion"}
                Type {text:"启动视图";color:Theme.ink2}
                Strip {options:["3D 车间","平面"];current:drawer.cfg.startPlane?1:0;cell:123;onPicked:i=>drawer.cfg.startPlane=i===1}
                Heading {text:"画质与镜头"}
                Strip {options:["自动","省电","均衡","精细","极致"];cell:62;current:drawer.cfg.quality;onPicked:i=>drawer.cfg.quality=i}
                Option {title:"显示帧率";keyName:"showFps"}
                Row {Type {text:"镜头阻尼";width:115;height:30} FleetSlider {width:196;value:drawer.cfg.damping;onMoved:drawer.cfg.damping=value}}
                Option {title:"惯性滑动";keyName:"inertia"}
                Option {title:"空闲自动环绕";keyName:"drift"}
                Heading {text:"设备主读数"}
                Strip {options:["进度","热端","热床","余料","剩余"];cell:62;current:drawer.cfg.reading;onPicked:i=>drawer.cfg.reading=i}
                Option {title:"弱化正常设备";keyName:"calm"}
                Heading {text:"左栏"}
                Strip {options:["自动","展开","收窄"];cell:95;current:drawer.cfg.left;onPicked:i=>drawer.cfg.left=i}
                Option {title:"四区概况";keyName:"zones"}
                Option {title:"待处理设备";keyName:"queue"}
                Heading {text:"告警提示"}
                Strip {options:["全部","警告及以上","严重","关闭"];cell:78;current:drawer.cfg.notify;onPicked:i=>drawer.cfg.notify=i}
            }
        }
        Tool {text:"恢复默认设置";outline:true;glyph:"undo";onClicked:{
            const c=drawer.cfg;c.night=true;c.motion=true;c.zones=true;c.queue=true;c.startPlane=false;c.calm=true
            c.left=0;c.reading=0;c.quality=0;c.showFps=false;c.damping=.5;c.inertia=true;c.drift=false;c.notify=2
        }}
    }
}
