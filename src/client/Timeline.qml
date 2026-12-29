import QtQuick
import "FleetUi"
import "Display.js" as D

// The interaction policy only changes pointer feedback. Data refreshes and
// range transitions always use the same numeric scale and time axis.
Item {
    id: bar
    property var values: []
    property color tone: Theme.fill
    property real limit: 0
    property real maximum: Math.max(1, ...values)
    property double start: 0
    property double end: 0
    property string suffix: ""
    property var caption: null
    property int decimals: [" 条", " 件", " 盘", " 次"].includes(suffix) ? 0 : 1
    property int focusFrom: 0
    property int focusTo: count-1
    property real bottomGutter: 22
    property real drawTop: 0
    property string interaction: "default" // default: lift, click: pinned value, quiet: colour only
    property bool paper: false
    property bool dragThrough: false
    signal chosen(int index)

    readonly property int count: values.length
    readonly property real dpr: Screen.devicePixelRatio || 1
    // The column grid is integral, but its parent can still begin halfway
    // through a physical pixel. Snap its origin as well as its pitch, so
    // the final texture sample cannot jump a column on fractional displays.
    readonly property real snapX: {
        let left=0
        for(let item=bar;item;item=item.parent)left+=item.x
        return Math.round(left*dpr)/dpr-left
    }
    readonly property real plotBase: Math.max(drawTop, height-bottomGutter)
    readonly property real liftPx: interaction==="default" && Theme.animated ?
        Math.min(10,Math.floor((plotBase-drawTop)/3)) : 0
    // Reserve the lift in the same physical grid that paints each column.
    // Rounding the data and the headroom separately can clip a full bar at 125%.
    readonly property int axisPx: Math.round(plotBase*dpr)
    readonly property int scalePx: Math.max(0,axisPx-Math.ceil(drawTop*dpr)-Math.round(liftPx*dpr))
    readonly property real maxValue: Math.max(.000001,maximum)
    readonly property bool motion: Theme.animated && visible && initialized
    property bool initialized: false

    // Every complete column uses the same number of physical pixels. Keep the
    // integer remainder in the two outer margins, never between bars.
    readonly property int pixelWidth: Math.max(0,Math.floor(width*dpr+.0001))
    readonly property int gapPx: Math.max(1,Math.min(Math.round((count>=64?2.5:4)*dpr),
                                                  Math.floor(pixelWidth/Math.max(1,count)*.36)))
    readonly property int pitchPx: Math.max(gapPx+1,Math.floor((pixelWidth+gapPx)/Math.max(1,count)))
    readonly property int barWidthPx: pitchPx-gapPx
    readonly property int usedPx: count?pitchPx*count-gapPx:0
    readonly property int firstPx: Math.max(0,Math.floor((pixelWidth-usedPx)/2))
    readonly property int rightPx: firstPx+usedPx
    property int layoutCount: 0
    property real displayedPitch: 0
    property real displayedRight: 0
    property real animatedLimit: limit>0 ? Math.min(1,limit/maxValue) : 0
    property double shownStart: start
    property double shownEnd: end
    component Morph:NumberAnimation { duration:330; easing.type:Easing.InOutCubic }
    Behavior on animatedLimit {enabled:bar.motion;Morph{}}
    Behavior on shownStart {enabled:bar.motion;Morph{}}
    Behavior on shownEnd {enabled:bar.motion;Morph{}}

    // Commit both coordinates after the width, gaps and data have settled.
    // A Behaviour gated by a separate count animation can see the new pitch
    // before that animation starts. Interruptions must start at the last frame.
    ParallelAnimation {
        id:layoutMotion
        Morph {id:pitchMotion;target:bar;property:"displayedPitch"}
        Morph {id:rightMotion;target:bar;property:"displayedRight"}
        onFinished:bar.syncHover()
    }
    function settleLayout(){
        const animate=motion && layoutCount>0 && count>0 && layoutCount!==count
        layoutCount=count
        layoutMotion.stop()
        if(animate){
            pitchMotion.to=pitchPx
            rightMotion.to=rightPx
            layoutMotion.start()
        }else{
            displayedPitch=pitchPx
            displayedRight=rightPx
            syncHover()
        }
    }
    function syncHover(){
        if(input.containsMouse)hovered=slotAt(input.mouseX,true)
    }
    onPixelWidthChanged:if(initialized)Qt.callLater(settleLayout)

    property int hovered:-1
    property int pinned:-1
    readonly property int readoutIndex: interaction==="quiet" ? -1 : interaction==="click" ? pinned : hovered
    readonly property bool readoutVisible: visible && enabled && readoutIndex>=0 && readoutIndex<count
    readonly property string readoutText: !readoutVisible ? "" : caption ? caption(readoutIndex) :
        Number(values[readoutIndex]).toFixed(decimals)+suffix
    readonly property string readoutTime: readoutVisible && start>0 && end>start ?
        D.time(start+(end-start)*readoutIndex/count).slice(0,5) : ""
    readonly property int emphasis: hovered>=0?hovered:pinned

    // The preview's six solid colours progress in small perceptual steps.
    // Use the report's paper palette even in the night theme.
    readonly property var nightTones:["#E67F5E","#D8866C","#CA8E7A","#BD9687","#B19E93","#A6A59D"]
    readonly property var signalTones:["#D5845E","#C68462","#B78366","#A8826A","#99816D","#8C8070"]
    readonly property var dayTones:["#B25C35","#B16A49","#B0785C","#AE856D","#AA927F","#A79C8D"]
    readonly property var weights:[1,.76,.50,.25,.09,0]
    readonly property var tones:!visible ? [] : nightTones.map((c,i)=>{
        const signal=!paper && !Qt.colorEqual(tone,Theme.fill)
        const colour=Theme.mix(signal?signalTones[i]:c,dayTones[i],paper?1:Theme.k)
        if(!signal)return colour
        // Keep the alarm and playback charts' original semantic colours.
        return Theme.mix(tone,colour,[1,.78,.57,.36,.16,0][i])
    })

    // An interrupted sweep starts at its last rendered frame. Nothing depends
    // on the sub-column pointer coordinates once a slot has been selected.
    property real elapsed:260
    property var steps:[]
    function sample(i,ms){
        const s=steps[i]
        if(!s)return [0,5]
        const t=Math.max(0,Math.min(1,(ms-s.delay)/s.duration))
        const p=1-(1-t)*(1-t)*(1-t)
        return [s.lift+(weights[s.grade]-s.lift)*p,s.from+(s.grade-s.from)*p]
    }
    function retarget(immediate=false){
        if(!initialized)return
        const k=emphasis,prev=elapsed
        const next=Array.from({length:count},(_,j)=>{
            const grade=k<0?5:Math.min(5,Math.abs(k-j))
            const v=sample(j,prev)
            const rising=weights[grade]>v[0]+.00001
            return {lift:v[0],from:v[1],grade:grade,delay:rising?25*grade:0,duration:rising?160:180}
        })
        sweep.stop()
        steps=next
        if(immediate || !motion)elapsed=260
        else {elapsed=0;sweep.duration=k<0?180:260;sweep.start()}
        refresh()
    }
    NumberAnimation {id:sweep;target:bar;property:"elapsed";from:0;to:duration;duration:260}
    onEmphasisChanged:retarget()
    onMotionChanged:if(!motion && initialized){sweep.stop();elapsed=260;settleLayout();refresh()}
    onElapsedChanged:refresh()
    function clearInteraction(){hovered=-1;pinned=-1}
    onVisibleChanged:{if(!visible)clearInteraction();else refresh()}
    onEnabledChanged:if(!enabled)clearInteraction()
    onInteractionChanged:clearInteraction()
    onCountChanged:if(initialized){clearInteraction();allocate();retarget(true);Qt.callLater(settleLayout)}
    function allocate(){while(bins.count<count)bins.append({offset:bins.count})}
    Component.onCompleted:{allocate();settleLayout();initialized=true;retarget(true)}

    // Keep offset zero at the right edge during a change of range. Old slots
    // slide out, and new ones grow from zero without disturbing the hover map.
    ListModel {id:bins}
    Repeater {
        id:columns;model:bins
        Item {
            required property int offset
            readonly property int slot:bar.count-1-offset
            property real ratio:slot<0?0:Math.min(1,Math.max(0,(+bar.values[slot]||0)/bar.maxValue))
            Behavior on ratio {enabled:bar.motion;Morph{}}
            property real baseOpacity:slot<0||slot>=bar.focusFrom&&slot<=bar.focusTo?1:.32
            Behavior on baseOpacity {enabled:bar.motion;NumberAnimation{duration:155}}
            onBaseOpacityChanged:bar.refresh()
            onRatioChanged:bar.refresh()
        }
    }
    function refresh(){if(initialized && visible)raster.requestPaint()}
    function leftEdge(offset){return Math.round(displayedRight+gapPx-(offset+1)*displayedPitch)}
    function topOf(bin,amount){
        const actual=Math.round(scalePx*bin.ratio)
        const extra=actual>0?Math.round(liftPx*dpr*amount):0
        return axisPx-actual-extra
    }
    function columnRect(i){
        if(i<0||i>=count)return Qt.rect(0,0,0,0)
        const off=count-1-i,bin=columns.itemAt(off)
        if(!bin)return Qt.rect(0,0,0,0)
        const x=leftEdge(off),y=topOf(bin,sample(i,elapsed)[0])
        return Qt.rect(snapX+x/dpr,y/dpr,Math.max(0,leftEdge(off-1)-gapPx-x)/dpr,
                       Math.max(0,axisPx-y)/dpr)
    }
    // Canvas dimensions aligned to whole texture pixels at quarter-step DPI
    // scales avoid a second rounding in the middle of a row of 100 bars.
    Item {
        x:bar.snapX
        width:bar.width;height:bar.height;clip:true
        Canvas {
            id:raster
            width:Math.ceil(bar.width/4)*4
            height:Math.ceil(bar.height/4)*4
            smooth:false;antialiasing:false
            canvasSize:Qt.size(width,height)
            canvasWindow:Qt.rect(0,0,width,height)
            onCanvasSizeChanged:bar.refresh()
            onAvailableChanged:if(available)bar.refresh()
            onVisibleChanged:if(visible)Qt.callLater(bar.refresh)
            onPaint:{
                const ctx=getContext("2d"),s=bar.dpr
                ctx.setTransform(1/s,0,0,1/s,0,0)
                ctx.clearRect(0,0,Math.round(width*s),Math.round(height*s))
                if(!bar.visible||!bar.count||bar.scalePx<=0)return
                const base=bar.axisPx,colours=bar.tones
                for(let j=0;j<columns.count;j++){
                    const bin=columns.itemAt(j)
                    const x=bar.leftEdge(j),right=bar.leftEdge(j-1)-bar.gapPx
                    if(right<=0)break
                    if(!bin||right<=x||!bin.ratio)continue
                    const i=bin.slot
                    const blend=bar.sample(i,bar.elapsed),index=Math.min(5,Math.max(0,blend[1]))
                    const grade=Math.floor(index),y=bar.topOf(bin,blend[0])
                    ctx.fillStyle=grade===5?colours[5]:Theme.mix(colours[grade],colours[grade+1],index-grade)
                    ctx.globalAlpha=bin.baseOpacity+(1-bin.baseOpacity)*blend[0]
                    ctx.fillRect(x,y,right-x,base-y)
                }
                ctx.globalAlpha=1
                const x=bar.firstPx,w=bar.usedPx
                ctx.fillStyle=bar.paper?"#514b43":Theme.line2
                ctx.fillRect(x,base,w,Math.max(1,Math.round(s)))
                if(bar.limit>0){
                    ctx.fillStyle=Theme.alpha(Theme.warn,.7)
                    ctx.fillRect(x,base-Math.round(bar.animatedLimit*bar.scalePx),w,Math.max(1,Math.round(s)))
                }
            }
        }
    }
    onDprChanged:refresh()
    onWidthChanged:refresh()
    onHeightChanged:refresh()
    onTonesChanged:refresh()
    onDisplayedRightChanged:refresh()
    onDisplayedPitchChanged:refresh()
    onAnimatedLimitChanged:refresh()
    onLimitChanged:refresh()
    onPlotBaseChanged:refresh()
    onScalePxChanged:refresh()
    onFocusFromChanged:refresh()
    onFocusToChanged:refresh()

    // An axis label can never extend outside this plot or touch a neighbour.
    Item {
        y:bar.plotBase+3; height:Math.max(0,bar.bottomGutter-3);width:parent.width
        visible:bar.start>0 && bar.count>0 && height>=16
        clip:true
        Repeater {
            model:5
            Type {
                required property int index
                readonly property int slots:Math.max(1,Math.min(5,Math.floor(bar.usedPx/bar.dpr/50)))
                readonly property int slot:index*Math.ceil(bar.count/slots)
                property real location:Math.min(1,slot/Math.max(1,bar.count))
                Behavior on location {enabled:bar.motion;Morph{}}
                x:Math.round((bar.firstPx+bar.count*bar.pitchPx*location)/bar.dpr)
                opacity:index<slots&&slot<bar.count&&x+implicitWidth<=bar.width?1:0
                Behavior on opacity {enabled:bar.motion;NumberAnimation{duration:145}}
                text:D.time(bar.shownStart+(bar.shownEnd-bar.shownStart)*location).slice(0,5)
                px:12;color:Theme.ink3
            }
        }
    }
    function slotAt(x,keepGap){
        if(layoutMotion.running)return -1
        const u=(x-snapX)*dpr
        if(!count||u<firstPx||u>=rightPx)return -1
        const i=Math.floor((u-firstPx)/pitchPx)
        if(u<firstPx+i*pitchPx+barWidthPx)return i
        if(!keepGap)return -1
        if(hovered===i||hovered===i+1)return hovered
        return u<firstPx+(i+1)*pitchPx-gapPx/2?i:Math.min(i+1,count-1)
    }
    MouseArea {
        id:input
        x:0;y:bar.drawTop;width:bar.width;height:bar.plotBase-y
        hoverEnabled:true
        acceptedButtons:bar.dragThrough||bar.interaction==="quiet"?Qt.NoButton:Qt.LeftButton
        cursorShape:bar.dragThrough?Qt.SplitHCursor:bar.interaction==="click"?Qt.PointingHandCursor:Qt.ArrowCursor
        onEntered:bar.hovered=bar.slotAt(mouseX,true)
        onPositionChanged:m=>bar.hovered=bar.slotAt(m.x,true)
        onExited:bar.hovered=-1
        onCanceled:bar.hovered=-1
        onClicked:m=>{
            const pin=bar.interaction==="click"
            const i=bar.slotAt(m.x,!pin)
            if(pin){
                const r=bar.columnRect(i)
                const hit=i>=0 && r.height>0 && m.y+y>=r.y && m.y+y<=r.y+r.height
                bar.pinned=hit&&bar.pinned!==i?i:-1
                if(bar.pinned>=0)bar.forceActiveFocus()
            }
            if(i>=0&&(!pin||bar.pinned>=0))bar.chosen(i)
        }
    }
    Keys.onEscapePressed:event=>{event.accepted=pinned>=0;pinned=-1}
    onActiveFocusChanged:if(!activeFocus)pinned=-1
}
