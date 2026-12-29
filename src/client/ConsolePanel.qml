import QtQuick
import QtQuick.Controls
import QtCore
import "FleetUi"
import "Display.js" as D

Item {
    id: shell
    required property bool safeMode
    required property bool activeView
    readonly property var pageNames: ["车间","告警","指令","历史","统计","规则","更多"]
    readonly property var sources: ["Workshop.qml","Alarms.qml","Commands.qml","History.qml","Stats.qml","Rules.qml","More.qml"]
    readonly property var extras: ["车间热力","补料前瞻","班次报表","用料预测","协议日志","工作台","能耗与环保","表盘"]
    readonly property var extraIcons: ["nav-workshop","spool","nav-stats","nav-rules","link","module","sun","nav-history"]
    readonly property var board: dataHub
    property var workshop: null
    readonly property var currentPage:screens.count>page ? (screens.itemAt(page)?.item ?? null) : null
    readonly property alias actionPopup:form
    readonly property Item deviceView: workshop?.planeView ?? null
    property int page: 0
    property int module: 0
    property int pointed: 0
    property var link: ({})
    property int navigation: 0
    property bool narrow: width<=1440
    property bool small: width<1260
    property bool tiny: width<1100
    property int side: width<=1366?320:340
    property int margin: narrow?16:24
    property bool live3d: !safeMode && GraphicsInfo.api === GraphicsInfo.OpenGL
    property bool display3d: live3d
    property var prefs: preferences
    readonly property int pinCount: width>=1760?4:width>=1560?2:width>=1480?1:0
    readonly property var pins: preferences.pins || []
    property bool locked: statusPopup.visible || settings.visible || help.visible || confirm.visible || form.visible || overflow.visible
    Settings {
        id: preferences
        category: bridge.preview ? "sandbox-view" : "console-view"
        property bool night: true
        property bool motion: true
        property bool startPlane: false
        property bool calm: true
        property bool zones: true
        property bool queue: true
        property int left: 0
        property int reading: 0
        property int quality: 0
        property bool showFps: false
        property bool inertia: true
        property real damping: 0.5
        property bool drift: false
        property int notify: 2
        property var pins: []
        property int lastModule: 0
    }
    Board { id: dataHub }
    function go(idx,context) {
        if(idx<0 || idx>=pageNames.length)return
        link=context||{}
        page=idx
        navigation++
        const target=screens.itemAt(page)
        if(target)target.activate()
        pointed=0
        if(idx===0 && context?.deviceId)bridge.selectDevice(+context.deviceId)
        if(!bridge.preview && idx!==0)bridge.setExtensionVisible(idx===6)
        if(!bridge.preview && idx===0)bridge.setExtensionVisible(false)
    }
    function openModule(i) {
        module=Math.max(0,Math.min(7,i))
        prefs.lastModule=module
        go(6)
    }
    function pin(i) {
        const list=pins.slice()
        if(list.includes(i))list.splice(list.indexOf(i),1)
        else list.push(i)
        prefs.pins=list
    }
    function toast(s) {
        if(!s)return
        note.text=s; note.opacity=1; dismiss.restart()
    }
    function toggleView(index) {
        go(0)
        if(index===0 && !live3d)return
        workshop?.switchMode(index===0)
    }
    function action(kind,id,params,source) {
        form.begin(kind,id,params||{},source||"inspector")
    }
    function historyFor(a) {
        if(bridge.preview || bridge.queryAlarmHistory(a.batchId,a.eventId))
            go(3,{deviceId:a.deviceId,alarm:a})
        else toast(bridge.message)
    }
    function back() {
        if(page===0)workshop?.back()
    }
    function switchTheme() { prefs.night=!prefs.night }
    function speedTo(k) {
        if(k===board.factor||!board.canChangeSpeed)return
        if(bridge.preview)board.simulate(5,0,{speed:k})
        else if(!bridge.setSpeed(k))toast(bridge.message)
    }
    function canShortcut() {
        const item=Window.window?.activeFocusItem
        return !locked && !(item instanceof TextInput) && !(item instanceof TextEdit)
    }
    Binding { target:Theme; property:"dark"; value:preferences.night }
    Binding { target:Theme; property:"foreground"; value:shell.activeView }
    Binding { target:Theme; property:"animated"; value:preferences.motion }
    // Popup items live on the window overlay, outside this subtree.
    Binding { target:Theme; property:"backdrop"; value:shell.live3d && shell.workshop?.sceneLoader.item?.ready ? shell : null }
    Component.onCompleted: {
        module=Math.max(0,Math.min(7,preferences.lastModule))
        display3d=live3d&&!preferences.startPlane
        go(0)
    }
    component Divider: Rectangle { width:1; height:18; anchors.verticalCenter:parent.verticalCenter; color:Theme.line2 }
    Rectangle {
        id: top
        height:48; width:parent.width; color:Theme.surface; z:3
        Rectangle { anchors.bottom:parent.bottom; width:parent.width; height:1; color:Theme.line2 }
        Row {
            id: navigationRow
            x:shell.tiny?9:16; height:parent.height
            Item {
                width:shell.tiny?29:shell.narrow?113:126; height:parent.height
                Item {
                    x:-6;width:28;height:28;anchors.verticalCenter:parent.verticalCenter
                    objectName:"brandMark"
                    HoverHandler {id:brandHover}
                    property real spread:brandHover.hovered?2.7:0
                    Behavior on spread {enabled:Theme.animated;NumberAnimation{duration:Theme.duration3;easing.type:Easing.BezierSpline;easing.bezierCurve:Theme.easeMove}}
                    Repeater {
                        model:4
                        Rectangle {
                            required property int index
                            x:6+(index%2)*9+(index%2?1:-1)*parent.spread
                            y:6+Math.floor(index/2)*9+(index>1?1:-1)*parent.spread
                            width:7;height:7;radius:1.4;color:index===0?Theme.accent:Theme.ink2
                        }
                    }
                }
                Type { x:26; visible:!shell.tiny; text:"FDM-Fleet"; px:16; medium:true; font.weight:Font.DemiBold; height:parent.height }
            }
            Item {
                id: nav
                height:parent.height; width:links.width
                readonly property int cell:shell.small?54:shell.narrow?58:64
                property int pointed:-1
                SlidingWash {
                    objectName:"navSelection"
                    width:nav.cell;height:45;y:1
                    destination:nav.cell*(nav.pointed<0 ? shell.page : nav.pointed)
                    intensity:nav.pointed<0 ? Theme.glassOpacity*.55 : .065
                }
                Row {
                    id: links; height:parent.height
                    Repeater {
                        id: navButtons; model:shell.pageNames
                        Tool {
                            required property string modelData
                            required property int index
                            id:navItem
                            objectName:"nav"+index
                            width:nav.cell
                            height:47
                            segmented:true
                            onHoveredChanged:if(hovered)nav.pointed=index;else if(nav.pointed===index)nav.pointed=-1
                            onClicked:shell.go(index)
                            hint:modelData+(index===1&&dataHub.unacked?"，"+dataHub.unacked+" 条未确认":"")
                            readonly property bool flagged:index===1&&dataHub.unacked>0
                            contentItem: Item {
                                Type {
                                    anchors.verticalCenter:parent.verticalCenter
                                    x:navItem.flagged?Math.max(2,(parent.width-54)/2):0
                                    width:navItem.flagged?28:parent.width
                                    horizontalAlignment:Text.AlignHCenter
                                    text:navItem.modelData;medium:true
                                    color:shell.page===navItem.index||navItem.hovered?Theme.ink1:Theme.ink2
                                    Behavior on color {enabled:Theme.motionActive&&!Theme.transitioning;ColorAnimation {duration:Theme.duration1}}
                                }
                                Loader {
                                    active:navItem.index===1
                                    anchors.right:parent.right;anchors.rightMargin:1
                                    height:parent.height;width:Math.min(29,parent.width-32)
                                    sourceComponent:AlarmBadge {
                                        objectName:"alarmBadge";count:dataHub.unacked
                                        expanded:navItem.hovered||navItem.visualFocus
                                    }
                                }
                            }
                        }
                    }
                }
                SlidingWash {
                    y:46;height:2
                    objectName:"navUnderline"
                    destination:nav.cell*shell.page+10
                    width:nav.cell-20;radius:0;intensity:1
                    color:Theme.accent
                }
            }
            Repeater {
                model:shell.pins.slice(0,shell.pinCount)
                Tool { required property int modelData; anchors.verticalCenter:parent.verticalCenter; text:shell.extras[modelData]; onClicked:shell.openModule(modelData) }
            }
            Tool {
                visible:shell.pins.length>shell.pinCount; width:32; height:47; hint:"已固定模块"
                text:"···"; onClicked:overflow.open()
                FleetPopup {
                    id:overflow; y:47; width:170; padding:6
                    contentItem:Column {
                        Repeater { model:shell.pins.slice(shell.pinCount); Tool { required property int modelData; width:158; text:shell.extras[modelData]; onClicked:{overflow.close();shell.openModule(modelData)} } }
                    }
                }
            }
            Item { width: shell.small?3:10; height:1 }
            Strip {
                objectName:"viewSwitch"
                anchors.verticalCenter:parent.verticalCenter
                opacity:shell.page===0?1:0; enabled:shell.page===0
                Behavior on opacity { enabled:Theme.animated; NumberAnimation { duration:160 } }
                options:["3D 车间","平面"];cell:shell.small?56:64; current:shell.display3d?0:1
                disabledIndex:shell.live3d?-1:0
                onPicked:index=>shell.toggleView(index)
            }
        }
        Row {
            anchors.right:parent.right; anchors.rightMargin:8; height:parent.height; spacing:shell.small?3:8
            Tool {
                id: healthButton
                anchors.verticalCenter:parent.verticalCenter
                width:Math.min(shell.small?124:220,Math.max(86,shell.width-navigationRow.x-navigationRow.width-clockTools.width-24))
                objectName:"healthButton"
                readonly property string summary: bridge.preview ? (dataHub.paused?"预览已暂停":dataHub.scenario?dataHub.scenarios[dataHub.scenario]:"模拟预览") :
                    (bridge.health.summary||["已停止","运行中","失联待核实","异常退出"][bridge.health.state]||"连接中")
                hint:summary
                contentItem:Item {
                    Icon {
                        name:bridge.preview||bridge.health.ctrlReady?"link":"link-off"
                        anchors.verticalCenter:parent.verticalCenter; x:5; size:15
                        color:bridge.preview?Theme.info:bridge.health.storageDegraded?Theme.warn:bridge.health.ctrlReady?Theme.ok:Theme.fault
                    }
                    Type { x:26; width:parent.width-30;height:parent.height; text:healthButton.summary }
                }
                onClicked:statusPopup.open()
            }
            Row {
                id:clockTools
                height:parent.height;spacing:parent.spacing
                Divider {}
                Type { height:parent.height;visible:!shell.tiny; text:"工艺";px:13;color:Theme.ink3 }
                Type { objectName:"processClock";height:parent.height;visible:!shell.tiny;width:65;numeric:true;text:dataHub.displayProcessTime?D.proc(dataHub.displayProcessTime):"—";medium:true }
                Strip { objectName:"speed"; cell:34; height:24; px:13; anchors.verticalCenter:parent.verticalCenter
                    options:["1×","10×"];current:dataHub.factor===1000?1:0;enabled:dataHub.canChangeSpeed
                    onPicked:index=>shell.speedTo(index?1000:100) }
                Divider {}
                Type { height:parent.height;visible:!shell.small;text:"本地";px:13;color:Theme.ink3 }
                Type { objectName:"localClock";height:parent.height;width:64;numeric:true;text:D.time(dataHub.localTime);medium:true }
                Tool {
                    id:themeButton
                    objectName:"theme";hint:"切换昼夜  (T)";anchors.verticalCenter:parent.verticalCenter
                    contentItem:Item {DaylightIcon {objectName:"daylightIcon";anchors.centerIn:parent;width:17;height:17;ink:themeButton.ink}}
                    onClicked:shell.switchTheme()
                }
                Tool { objectName:"settings"; glyph:"settings";hint:"设置";anchors.verticalCenter:parent.verticalCenter;onClicked:settings.open() }
            }
        }
    }
    Item {
        id: stage
        // The software layer has a different raster origin at fractional DPI.
        layer.enabled: shell.safeMode && Screen.devicePixelRatio === 1
        anchors {top:top.bottom;bottom:foot.top;left:parent.left;right:parent.right}
        clip:true
        Repeater {
            id:screens;model:shell.sources
            Loader {
                id:panel
                required property int index
                required property string modelData
                property bool shown:index===shell.page
                width:stage.width;height:stage.height
                z:shown?2:1
                enabled:shown
                opacity:shown?1:0
                visible:opacity>0
                y:shown||index===0?0:6
                Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:160}}
                Behavior on y {enabled:Theme.animated;NumberAnimation{duration:240;easing.type:Easing.OutCubic}}
                function activate(){
                    if(!source.toString())setSource(modelData,{app:shell})
                    else if(item && item.visit)item.visit(shell.link)
                }
                onLoaded: { if(index===0)shell.workshop=item; if(item.visit)item.visit(shell.link) }
                Component.onCompleted: if(shown)activate()
            }
        }
    }
    Rectangle {
        id:foot;z:5
        height:28;anchors.bottom:parent.bottom;width:parent.width;color:Theme.surface
        Rectangle {width:parent.width;height:1;color:Theme.line}
        StatusReadout {
            objectName:"statusReadout";x:16;width:Math.max(0,footTools.x-24);height:28
            visible:shell.page===0; device:dataHub.machine(shell.pointed||bridge.selectedDevice);safeMode:shell.safeMode
        }
        Row {
            id:footTools; anchors.right:parent.right; anchors.rightMargin:8; height:28;spacing:6
            Type {visible:preferences.showFps && shell.page===0 && shell.display3d; width:62;horizontalAlignment:Text.AlignRight;height:28;px:13;text:(shell.workshop?.fps||0)+" FPS";color:Theme.ink2}
            Icon { name:"database";size:14;anchors.verticalCenter:parent.verticalCenter;color:bridge.health.storageDegraded?Theme.warn:Theme.ink3 }
            Type {visible:!bridge.preview||board.scenario===3;height:28;px:13;text:bridge.preview?"模拟预览 · 存储降级":bridge.health.storageDegraded?"存储降级，无法写入":!bridge.ready?"存储未就绪":"存储正常";color:bridge.health.storageDegraded||board.scenario===3?Theme.warn:Theme.ink2}
            Tool { glyph:"keyboard"; iconSize:14;text:"快捷键";px:13;height:27;onClicked:help.open() }
            Tool { glyph:"settings";iconSize:14;text:"调试";px:13;height:27;visible:bridge.preview&&Qt.application.arguments.includes("--ui-debug");onClicked:debugMenu.open() }
        }
    }
    FleetPopup {
        id: statusPopup; objectName:"healthMenu"
        width:340;x:Math.max(2,Math.min(shell.width-width-8,healthButton.mapToItem(shell,0,0).x));y:49;padding:16
        contentItem: Column {
            spacing:9
            Type {text:"控制台状态";medium:true;px:16}
            Repeater {
                model:[["控制通道",bridge.preview?(board.previewCtrl?"模拟 · 已握手":"模拟 · 未握手"):bridge.health.ctrlReady?"已握手":"未握手"],
                       ["数据通道",bridge.preview?(board.previewDataOk?"模拟 · 已握手":"模拟 · 未握手"):bridge.health.dataReady?"已握手":"未握手"],
                       ["模拟器",bridge.preview?"未连接":(["已停止","运行中","失联待核实","已异常退出"][bridge.health.state]||"未知")],
                       ["存储",bridge.preview?"本地样本":bridge.health.storageDegraded?"降级":bridge.ready?"正常":"未就绪"],
                       ["批次",board.batch?.replace(/^0+$/,"").slice(0,8)||"—"]]
                Row {required property var modelData; Type {width:110;text:modelData[0];color:Theme.ink3} Type {text:modelData[1]} }
            }
            Text {width:304; wrapMode:Text.Wrap;textFormat:Text.PlainText;font.family:Theme.family;font.pixelSize:13;color:Theme.ink2;text:bridge.message}
            Row {
                spacing:5
                Tool { text:"启动 / 续接";width:105;outline:true;enabled:!bridge.preview&&bridge.health.canStart&&!bridge.busy;onClicked:{statusPopup.close();bridge.startSimulator()} }
                Tool { text:"恢复";width:68;outline:true;enabled:!bridge.preview&&bridge.health.canRecover&&!bridge.busy;onClicked:{statusPopup.close();bridge.recoverSimulator()} }
                Tool { objectName:"stopSimulator";text:"停止模拟器";width:111;danger:true;outline:true;enabled:bridge.health.canStop&&!bridge.busy;onClicked:{statusPopup.close();bridge.requestStop()} }
            }
            Tool { objectName:"exitConsole"; text:"仅退出控制台"; width:298; outline:true; onClicked:bridge.requestExit() }
        }
    }
    FleetDialog {
        id:confirm;objectName:"confirmAction";property string ticket:""
        anchors.centerIn:parent;modal:true;focus:true;width:418
        standardButtons:Dialog.Ok|Dialog.Cancel
        contentItem:Label{id:question;color:Theme.ink1;wrapMode:Text.Wrap;textFormat:Text.PlainText}
        onOpened:{standardButton(Dialog.Ok).text=title;standardButton(Dialog.Cancel).text="返回";standardButton(Dialog.Cancel).forceActiveFocus()}
        onAccepted:bridge.resolveConfirmation(ticket,true)
        onRejected:bridge.resolveConfirmation(ticket,false)
    }
    Connections {
        target:bridge
        function onConfirmationChanged(){
            const c=bridge.confirmation
            if(!c.ticket){confirm.close();return}
            confirm.ticket=c.ticket;confirm.title=c.title;question.text=c.detail;confirm.open()
        }
        function onChanged(){if(!bridge.preview && bridge.message && bridge.message!==note.text && !bridge.closing)shell.toast(bridge.message)}
    }
    ActionSheet { id:form; app:shell }
    Preferences { id:settings; app:shell }
    FleetDialog {
        id:help;anchors.centerIn:parent;title:"快捷键";modal:true;width:400
        contentItem:Column {
            spacing:10
            Repeater {
                model:[["页面切换","1 – 7"],["3D / 平面","V"],["下一台待处理设备","N"],["设备近景","F"],["恢复全景","H"],["设备选择","方向键"],["返回上一级","Esc"],["切换昼夜","T"],["设置",","],["快捷键","?"]]
                Row {required property var modelData; Type {width:248;text:modelData[0]} Type {text:modelData[1];color:Theme.accent;medium:true} }
            }
        }
        standardButtons:Dialog.Close
    }
    FleetMenu {
        id:debugMenu; x:shell.width-width-12; y:shell.height-height-32
        FleetMenuItem { text:board.paused?"继续预览":"暂停预览";onTriggered:board.paused=!board.paused }
        MenuSeparator {}
        Repeater {
            model:dataHub.scenarios
            FleetMenuItem {
                required property int index
                required property string modelData
                text:modelData
                onTriggered: {dataHub.setScenario(index);shell.toast("模拟预览 · "+modelData)}
            }
        }
    }
    Rectangle {
        z:20;anchors.horizontalCenter:parent.horizontalCenter;y:64
        width: Math.min(shell.width-64,note.implicitWidth+32);height:38
        opacity:note.opacity;radius:5;color:Theme.raised;border.color:Theme.line2
        Type {id:note;anchors.centerIn:parent;opacity:0;width:Math.min(shell.width-96,implicitWidth);Behavior on opacity {NumberAnimation{duration:140}}}
        Timer { id:dismiss;interval:3000;onTriggered:note.opacity=0 }
    }
    Repeater {
        model:["1","2","3","4","5","6","7","T","V","H","F","N","Esc","?",",","Left","Right","Up","Down"]
        Item {
            required property int index
            id:keyHost
            required property string modelData
            Shortcut {
                sequence:keyHost.modelData; enabled:shell.canShortcut()
                onActivated:{
                    if(shell.page===0)shell.workshop?.sceneLoader.item?.stopTour()
                    const k=keyHost.index
                    if(k<7)shell.go(k)
                    else if(k===7)shell.switchTheme()
                    else if(k===8)shell.toggleView(shell.display3d?1:0)
                    else if(k===9 && shell.page===0)shell.workshop.home()
                    else if(k===10 && shell.page===0)shell.workshop.focusDevice()
                    else if(k===11){shell.go(0);shell.workshop.nextAlert()}
                    else if(k===12)shell.back()
                    else if(k===13)help.open()
                    else if(k===14)settings.open()
                    else if(k>14&&shell.page===0)shell.workshop.step(k-15)
                }
            }
        }
    }
}
