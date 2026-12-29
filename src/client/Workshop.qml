import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D

Item {
    id: w
    required property var app
    readonly property var dataHub:app.board
    readonly property bool selected:bridge.selectedDevice>0
    readonly property bool narrow: app.prefs.left===2 || (app.prefs.left===0 && ((width<=1440 && selected) || width<1140))
    readonly property bool running: app.activeView && app.page===0
    property real leftInset:narrow?56:248
    property real rightInset:selected ? app.side : 0
    property alias planeView:plane
    property alias sceneLoader:scene
    property string stage:"plane"
    property bool fast:false
    property bool starting:false
    readonly property real railProgress: Math.max(0, Math.min(1,(leftInset-56)/192))
    readonly property real detailsOpacity: Math.max(0,Math.min(1,(railProgress-.56)/.44))
    Rectangle {anchors.fill:parent;color:Theme.canvas}
    function selectFromPanel(id) {
        bridge.selectDevice(id)
        if(stage==="stage" && scene.item?.ready)scene.item.approachStation(id)
    }
    property int focusAfter:0
    readonly property int fps:scene.item?.fps||0
    Behavior on leftInset {enabled:Theme.animated;NumberAnimation{id:railTween;duration:300;easing.type:Easing.BezierSpline;easing.bezierCurve:Theme.easeMove}}
    Behavior on rightInset {enabled:Theme.animated;NumberAnimation{id:panelTween;duration:300;easing.type:Easing.BezierSpline;easing.bezierCurve:Theme.easeMove}}

    function ensureScene() {
        if (!app.live3d || app.safeMode) {app.display3d=false;return false}
        if(scene.status===Loader.Null)scene.setSource("FleetUi3D/Hall.qml",{app:app,host:w,opening:starting})
        return scene.status!==Loader.Error
    }
    function showStage() {
        if(!ensureScene())return
        if(!scene.item||!scene.item.ready){stage="loading";return}
        if(starting) {
            starting=false;stage="stage"
            if(focusAfter){scene.item.focusStation(focusAfter);focusAfter=0}
            return
        }
        stage="enter"
        scene.item.prepareTop()
        reveal.restart()
    }
    function switchMode(three) {
        const s=scene.item
        if(s?.openingActive)s.skipOpening()
        if(!three) {
            starting=false;focusAfter=0
            if(!app.display3d){zoneAfter=-1;plane.collapse();return}
            app.display3d=false
            reveal.stop()
            if(!s||!s.ready||stage==="loading"||stage==="collapse"){finishPlane();return}
            if(stage==="enter"||stage==="fadeOut"){fadeTo(1);return}
            stage="align"
            s.alignForPlane()
        } else {
            if(!app.live3d)return
            if(app.display3d) {
                if(stage==="stage")s?.toggleTop()
                return
            }
            app.display3d=true
            if(stage==="align"&&s) {stage="stage";zoneAfter=-1;s.pano();return}
            if(stage==="fadeIn"){zoneAfter=-1;fadeTo(0);return}
            fast=plane.expandedZone>=0
            if(fast||plane.moving) {
                stage="collapse"
                plane.collapse()
                if(!plane.moving&&stage==="collapse")showStage()
            }else showStage()
        }
    }
    function fadeTo(k) {
        dissolve.stop()
        stage=k?"fadeIn":"fadeOut"
        dissolve.from=plane.opacity;dissolve.to=k
        dissolve.duration=Theme.animated?(k?240:fast?120:160)*Math.abs(k-plane.opacity):0
        dissolve.restart()
    }
    function settlePlane(){if(stage==="align")fadeTo(1)}
    function home(){zoneAfter=-1;if(app.display3d){scene.item?.stopTour();scene.item?.pano()}else plane.collapse()}
    function focusDevice(){
        scene.item?.stopTour()
        const id=bridge.selectedDevice||app.pointed||dataHub.queue[0]?.id
        if(!id)return
        bridge.selectDevice(id)
        if(!app.live3d){plane.expand(D.zone(id));return}
        if(app.display3d && scene.item?.ready)scene.item.focusStation(id)
        else if(app.display3d)focusAfter=id
        else {focusAfter=id;switchMode(true)}
    }
    function step(n){
        const id=bridge.selectedDevice||1,z=D.zone(id),k=(id-1)%25
        const x=Math.max(0,Math.min(9,(z%2)*5+k%5+[-1,1,0,0][n]))
        const y=Math.max(0,Math.min(9,Math.floor(z/2)*5+Math.floor(k/5)+[0,0,-1,1][n]))
        bridge.selectDevice(((x>=5?1:0)+(y>=5?2:0))*25+y%5*5+x%5+1)
    }
    function nextAlert(){
        const q=dataHub.queue
        if(q.length)bridge.selectDevice(q[(q.findIndex(r=>r.id===bridge.selectedDevice)+1)%q.length].id)
        else app.toast("暂无待处理设备")
    }
    function back() {
        zoneAfter=-1
        if(!app.display3d && plane.expandedZone>=0){plane.collapse();return}
        if(app.display3d && scene.item?.back())return
        bridge.selectDevice(0)
    }
    function openZone(z){
        if(app.display3d){zoneAfter=z;switchMode(false)}
        else if(stage==="align"||stage==="fadeIn")zoneAfter=z
        else if(plane.expandedZone===z)plane.collapse()
        else plane.expand(z)
    }
    property int zoneAfter:-1
    function finishPlane(){
        stage="plane"
        plane.opacity=1
        const target=zoneAfter
        zoneAfter=-1
        if(target>=0)plane.expand(target)
    }
    function failed() {
        starting=false;dissolve.stop();reveal.stop();focusAfter=0;zoneAfter=-1
        app.live3d=false;app.display3d=false;stage="plane";plane.opacity=1
        app.toast("三维视图不可用，已切换至平面")
    }
    Component.onCompleted: {
        if(app.display3d && app.live3d && !app.prefs.startPlane && !app.safeMode) {
            starting=true
            plane.opacity=0
            showStage()
        }
    }
    // An asynchronously constructed item can finish before Loader.item is
    // published. Hand off only when the current loader and first frame agree.
    Timer {
        interval: 24; repeat: true; running: w.running && w.stage==="loading"
        onTriggered: if (scene.status===Loader.Ready && scene.item?.ready && w.app.display3d) w.showStage()
    }
    Timer { id:reveal; interval:34; onTriggered:if(w.stage==="enter")w.fadeTo(0) }
    Loader {
        id:scene;anchors.fill:parent
        asynchronous:true
        visible:w.app.activeView&&w.stage!=="plane"&&w.stage!=="collapse"
        enabled:w.stage==="stage"||w.stage==="align"
        onStatusChanged: if(status===Loader.Error)w.failed()
    }
    function manualView(){if(stage==="align"){zoneAfter=-1;stage="stage";app.display3d=true}}
    PlaneView {
        id:plane; objectName:"deviceList"
        anchors.fill:parent
        model:dataHub.fleet
        preview:dataHub.preview
        visible:opacity>0
        enabled:w.stage==="plane"||w.stage==="collapse"
        compactExit:w.stage==="collapse"
        // Don't lay out the 100 hidden cards for every step of a 3D flight.
        // Prime both insets before the overhead view begins to fade in.
        readonly property bool layoutNeeded: visible || w.stage==="align" ||
                                             (!railTween.running && !panelTween.running)
        Binding on insetLeft { when:plane.layoutNeeded; value:w.leftInset;restoreMode:Binding.RestoreNone }
        Binding on insetRight { when:plane.layoutNeeded; value:w.rightInset;restoreMode:Binding.RestoreNone }
        calm:app.prefs.calm;selectedId:bridge.selectedDevice
        reading:["progress","hotend","bed","filament","remain"][app.prefs.reading]
        dataHandshakeReady:bridge.preview||bridge.health.dataReady
        onMachineClicked:id=>bridge.selectDevice(id)
        onMachineHovered:id=>app.pointed=id
        onZoneChanged:zone=>bridge.setExpandedZone(zone)
        onMovingChanged:if(!moving && w.stage==="collapse")w.showStage()
    }
    NumberAnimation {
        id:dissolve;target:plane;property:"opacity";easing.type:Easing.InOutQuad
        onFinished:{
            if(to===1) {
                w.finishPlane()
            } else {
                w.stage="stage"
                if(w.focusAfter){scene.item?.focusStation(w.focusAfter);w.focusAfter=0}
                else scene.item?.pano(w.fast?800:1100)
            }
        }
    }
    readonly property real lane:width-leftInset-rightInset
    component Legend:Grid {
        id:legend
        property bool folded:false
        readonly property bool compact:folded||w.lane<770
        columns:folded?2:10
        columnSpacing:folded?20:compact?6:w.width<1250?9:16
        rowSpacing:9
        Repeater {
            model:[legend.compact?"进度":"横条长度为进度","故障","空闲","暂停","停止中","离线","数据过期","提示","警告","严重"]
            Row {
                required property string modelData;required property int index
                spacing:legend.compact?3:5
                Item {
                    width:14;height:16;anchors.verticalCenter:parent.verticalCenter
                    readonly property int i:parent.index
                    Rectangle {
                        visible:parent.i<3;anchors.centerIn:parent
                        width:14;height:parent.i===0?5:13;radius:3
                        color:parent.i===0?Theme.fill:parent.i===1?Theme.faultBg:"transparent"
                        border.color:parent.i===1?Theme.fault:parent.i===2?Theme.ink4:"transparent"
                    }
                    Icon {anchors.centerIn:parent;size:14;name:["","","","state-Paused","state-Stopping","link-off","clock"][parent.i]||""}
                    PulseDot {visible:parent.i>=7;anchors.centerIn:parent;size:7;spread:3;pulsing:false
                        tone:[Theme.info,Theme.warn,Theme.fault][parent.i-7]||Theme.ink2}
                }
                Type {text:modelData;px:legend.compact?12:13;color:Theme.ink2}
            }
        }
    }
    Legend {
        id:legendRow
        x:w.leftInset+(w.lane-width-filterButton.width-16)/2;y:parent.height-29
        opacity:plane.opacity;visible:opacity>0 && width+filterButton.width+28<w.lane
    }
    Tool {
        id:foldedKey
        x:w.leftInset+(w.lane-width-filterButton.width-16)/2;y:w.height-height-5;height:24;px:12
        visible:plane.opacity>0 && !legendRow.visible;opacity:plane.opacity
        objectName:"foldedLegend";text:"图例";glyph:"info";onClicked:keyPopup.open()
        onVisibleChanged:if(!visible && keyPopup.visible)keyPopup.close()
        FleetPopup {
            id:keyPopup; x:(parent.width-width)/2;y:-height-5
            contentItem:Legend {folded:true}
        }
    }
    Tool {
        id:filterButton;objectName:"focusExceptions"
        x:legendRow.visible ? legendRow.x+legendRow.width+16 : foldedKey.x+foldedKey.width+16
        y:w.height-height-5;height:24;px:12
        opacity:plane.opacity;visible:opacity>0;enabled:plane.enabled
        text:"聚焦异常";glyph:"filter";selected:plane.exceptionsOnly
        Accessible.checkable:true;Accessible.checked:selected
        onClicked:plane.exceptionsOnly=!plane.exceptionsOnly
    }
    // A wheel event rejected by a list at its boundary ends here, never at the lens.
    component WheelShield: MouseArea {
        height:w.height;acceptedButtons:Qt.NoButton;scrollGestureEnabled:true
        onWheel:event=>event.accepted=true
    }
    WheelShield {width:w.leftInset}
    WheelShield {width:w.rightInset;anchors.right:parent.right}
    Overview { id:overview;app:w.app;host:w; width:w.leftInset;height:parent.height }
    Inspector { app:w.app;host:w;x:w.width-w.rightInset;width:app.side;height:parent.height;visible:w.rightInset>0;opacity:Math.min(1,w.rightInset/(w.app.side*.76)) }
}
