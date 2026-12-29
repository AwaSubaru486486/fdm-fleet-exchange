pragma ComponentBehavior: Bound
import QtQuick
import "FleetUi"

Rectangle {
    id:bar
    property var options: []
    property int current:0
    property int cell:68
    property int disabledIndex:-1
    property int px:14
    signal picked(int index)
    implicitWidth:cell*options.length+4
    implicitHeight:30
    radius:Math.min(9,height*.30)
    color:Theme.lensWell
    antialiasing:true
    readonly property real step:Math.max(0,(width-4)/Math.max(1,options.length))
    property real aim:Math.max(0,Math.min(current,options.length-1))
    property bool initialized:false
    property real position:0
    property real velocity:0
    property real light:.42
    property real targetLight:over.hovered?Math.max(.09,Math.min(.91,over.point.position.x/Math.max(1,width))):.42
    property int pointed:-1
    property int pressed:-1
    readonly property bool motion:initialized && visible && Theme.motionActive
    property real shine:over.hovered?1:.45
    Behavior on shine {enabled:bar.motion;NumberAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
    function settle(){
        clock.running=false
        position=aim;velocity=0;light=targetLight
    }
    function retarget(){
        if(!motion){settle();return}
        clock.running=true
    }
    Component.onCompleted:{settle();initialized=true}
    onMotionChanged:if(initialized && !motion)settle()
    onAimChanged:if(initialized)retarget()
    onTargetLightChanged:if(initialized)retarget()
    onEnabledChanged:if(!enabled){pointed=-1;pressed=-1}
    onVisibleChanged:if(!visible){pointed=-1;pressed=-1}
    HoverHandler {id:over}
    FrameAnimation {
        id:clock;running:false
        onTriggered:{
            const dt=Math.min(.035,frameTime||.016)
            // Closed-form critically damped spring, continuous across quick reversals.
            const d=bar.position-bar.aim,c=bar.velocity+28*d,decay=Math.exp(-28*dt)
            bar.position=bar.aim+(d+c*dt)*decay
            bar.velocity=(bar.velocity-28*c*dt)*decay
            bar.light+=(bar.targetLight+Math.max(-.24,Math.min(.24,-bar.velocity*.02))-bar.light)*(1-Math.exp(-18*dt))
            if(Math.abs(bar.position-bar.aim)+.01*Math.abs(bar.velocity)+.05*Math.abs(bar.targetLight-bar.light)<.0008)
                bar.settle()
        }
    }
    SlidingWash {
        objectName:bar.objectName+"Hover"
        pointerOnly:true
        y:2; width:bar.step;height:bar.height-4;radius:bar.radius-1
        destination:bar.pointed<0?-1:2+bar.pointed*bar.step
        intensity:bar.pressed>=0 ? .09 : bar.pointed===bar.current ? .012 : .036
    }
    // A soft contact shadow in the recess shares the exact animated bounds.
    // Keep the labels in their own coordinate space, with no per-frame blur.
    Item {
        anchors.fill:lens
        visible:lens.visible
        Rectangle {
            x:-1.6;y:0;width:parent.width+3.2;height:parent.height+2.6
            radius:lens.radius+1.6;antialiasing:true
            color:Theme.lensShade;opacity:.34
        }
        Rectangle {
            x:-.7;y:.4;width:parent.width+1.4;height:parent.height+1.1
            radius:lens.radius+.7;antialiasing:true
            color:Theme.lensShade;opacity:.68
        }
    }
    Rectangle {
        id:lens
        objectName:bar.objectName+"Lens"
        visible:bar.options.length>0 && bar.current>=0
        readonly property real stretch:bar.motion ? Math.max(0,Math.min(.087,Math.abs(bar.velocity)*.006,
            2*bar.position,2*(bar.options.length-1-bar.position))) : 0
        property real press:bar.pressed===bar.current && bar.pressed>=0 ? .956 : 1
        Behavior on press {enabled:bar.motion;NumberAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
        width:bar.step*(press+stretch)
        height:(bar.height-4)*(press-stretch*.39)
        x:2+bar.position*bar.step+(bar.step-width)/2;y:(bar.height-height)/2
        radius:bar.radius-1
        color:Theme.lensFill
        antialiasing:true
        readonly property real luminous:Math.max(.02,Math.min(.98,bar.light))
        Rectangle {
            anchors.fill:parent
            radius:lens.radius
            opacity:bar.shine
            gradient:Gradient {
                orientation:Gradient.Horizontal
                GradientStop{position:0;color:"transparent"}
                GradientStop{position:lens.luminous;color:Theme.lensShine}
                GradientStop{position:1;color:"transparent"}
            }
        }
        Rectangle {
            width:parent.width;height:Math.max(2,parent.height*.65);radius:lens.radius
            opacity:.52
            gradient:Gradient {
                GradientStop{position:0;color:Theme.lensShine}
                GradientStop{position:1;color:"transparent"}
            }
        }
    }
    Repeater {
        model:bar.options
        Tool {
            required property int index
            required property string modelData
            objectName:bar.objectName+"_"+index
            x:2+bar.step*index;y:2
            text:modelData;width:bar.step;height:bar.height-4
            px:bar.px;segmented:true
            enabled:index!==bar.disabledIndex
            selected:index===bar.current
            ink:!enabled?Theme.ink4:selected||hovered?Theme.ink1:Theme.ink2
            onHoveredChanged:if(hovered)bar.pointed=index;else if(bar.pointed===index)bar.pointed=-1
            onDownChanged:if(down)bar.pressed=index;else if(bar.pressed===index)bar.pressed=-1
            onClicked:bar.picked(index)
        }
    }
}
