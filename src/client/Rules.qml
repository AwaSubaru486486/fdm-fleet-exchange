import QtQuick
import QtQuick.Controls
import "FleetUi"
import "Display.js" as D
Rectangle {
    id:p
    required property var app
    property var board:app.board
    readonly property var rules:board.rules
    property int picked:0
    property string pickedRuleId:""
    property int pickedDeviceId:0
    // The source row can be a fleet default while the draft belongs to
    // a specific device. Never infer either identity from a reused index.
    property int editGeneration:0
    property var pendingEdit:null
    property bool syncingPicked:false
    property bool needsSelection:false
    readonly property bool locked:!bridge.preview&&bridge.ruleEditLocked
    readonly property var r:{
        const row=rules[picked]
        return row&&!needsSelection&&(!pickedRuleId||(row.ruleId===pickedRuleId&&row.deviceId===pickedDeviceId))?row:null
    }
    readonly property bool readOnly:!r||r.clock===1
    readonly property int field:r?.field??0
    readonly property var f:D.fields[field]
    property int severity:1
    property int draftDevice:0
    readonly property int device:draftDevice
    property int bound:0
    property int hold:30
    property int duration:3
    readonly property int factor:f?.div||1
    readonly property string unit:(f?.unit||"")+(r?.kind===2?"/s":"")
    readonly property int val:r?+(r.kind===2?r.rate:r.threshold):0
    readonly property bool changed:!!r&&(bound!==val||severity!==r.severity||device!==r.deviceId||hold!==r.suppressionMs/1000||duration!==r.durationMs/1000)
    readonly property var hits:board.alarms.filter(a=>a.ruleId===r?.ruleId&&(!device||device===a.deviceId))
    property real min:0
    property real max:1
    property int railWidth:app.narrow?268:316
    color:Theme.surface
    function reset(){
        if(!r)return
        severity=r.severity;bound=val;hold=r.suppressionMs/1000;duration=r.durationMs/1000
        const hi=field===0?310:field===1?145:field===10?2000:Math.max(115,Math.abs(val/factor)*1.2)
        min=field===0&&r.kind!==2?190:0
        max=r.kind===2?Math.max(30,Math.abs(val/factor)*2):hi
        limit.text=String(bound/factor)
        histogram.rebuild()
    }
    function loadDraft(idx,target){
        const row=rules[idx]
        ++editGeneration
        pendingEdit=null
        syncingPicked=true
        needsSelection=!row
        pickedRuleId=row?.ruleId??""
        pickedDeviceId=row?.deviceId??0
        picked=row?idx:-1
        draftDevice=row?target:0
        syncingPicked=false
        if(row)reset()
        else {severity=1;hold=30;duration=3;bound=0;limit.text=""}
    }
    function pickRow(idx){
        if(locked||!rules[idx])return false
        loadDraft(idx,rules[idx].deviceId)
        return true
    }
    function selectByKey(ruleId,deviceId){
        return pickRow(rules.findIndex(x=>x.ruleId===ruleId&&x.deviceId===deviceId))
    }
    function chooseTarget(ruleId,target){
        if(locked)return false
        if(selectByKey(ruleId,target))return true
        const base=rules.findIndex(x=>x.ruleId===ruleId&&x.deviceId===0)
        loadDraft(base,target)
        return base>=0
    }
    function reconcileRules(generation){
        if(generation!==editGeneration||locked||needsSelection)return
        if(pendingEdit){
            if(pendingEdit.generation!==generation)return
            const idx=rules.findIndex(x=>x.ruleId===pendingEdit.ruleId&&x.deviceId===pendingEdit.deviceId)
            loadDraft(idx,pendingEdit.deviceId)
        }else if(pickedRuleId){
            const idx=rules.findIndex(x=>x.ruleId===pickedRuleId&&x.deviceId===pickedDeviceId)
            if(idx<0)loadDraft(-1,0)
            else chooseTarget(pickedRuleId,device)
        }else if(rules.length)pickRow(0)
    }
    function visit(ctx){
        if(locked)return
        if(ctx.ruleId)chooseTarget(ctx.ruleId,Number(ctx.deviceId??0))
        else if(!pickedRuleId&&!needsSelection&&rules.length)pickRow(0)
        if(!bridge.preview&&!rules.length)bridge.query("rules",{})
    }
    function save(){
        if(locked||!changed||readOnly||!Number.isFinite(+limit.text)||!limit.text.trim())return
        const changes={severity:severity,suppressionMs:hold*1000,durationMs:duration*1000}
        changes[r.kind===2?"rate":"threshold"]=String(bound)
        if(bridge.preview){
            const updated=Object.assign({},r,changes,{deviceId:device,ruleVersion:r.ruleVersion+1})
            const list=rules.slice()
            const ix=list.findIndex(v=>v.ruleId===r.ruleId&&v.deviceId===device)
            if(ix<0)list.push(updated);else list[ix]=updated
            board.rules=list
            selectByKey(updated.ruleId,updated.deviceId)
            app.toast("模拟规则已更新")
        }else{
            pendingEdit={ruleId:r.ruleId,deviceId:device,generation:editGeneration}
            if(!bridge.updateRule(r.ruleId,device,changes)){
                pendingEdit=null
                app.toast(bridge.message)
            }
        }
    }
    onPickedChanged:if(!syncingPicked)pickRow(picked)
    onRulesChanged:Qt.callLater(reconcileRules,editGeneration)
    onLockedChanged:if(!locked&&pendingEdit)Qt.callLater(reconcileRules,editGeneration)
    onBoundChanged:if(!limit.activeFocus)limit.text=String(bound/factor)
    PageBar {
        id:header;title:"规则";summary:p.rules.length+" 条规则"
        actions:Row {
            spacing:8
            Tool {visible:bridge.canRetryRulesReload;outline:true;text:"重试读取";onClicked:bridge.retryRulesReload()}
            Tool {glyph:"plus";text:"新建规则";outline:true;enabled:bridge.preview;Accessible.description:bridge.preview?"新增本地模拟规则":"当前接口仅支持修改现有规则";onClicked:addRule.open()}
        }
    }
    FleetDialog {
        id:addRule;title:"新建模拟规则";width:395;anchors.centerIn:parent;modal:true
        contentItem:Column {
            spacing:12
            FieldBox {label:"监测字段";Picker {id:newField;model:D.fields.slice(0,12).map(v=>v.label);width:340}}
            FieldBox {label:"判定方式";Strip {id:newKind;options:["越限","持续越限","变化率"];cell:108;onPicked:i=>current=i}}
            FieldBox {label:"方向";Strip {id:direction;options:["高于","低于"];onPicked:i=>current=i}}
        }
        standardButtons:Dialog.Ok|Dialog.Cancel
        onAccepted:{
            const f=D.fields[newField.currentIndex]
            const next={ruleId:String(p.rules.length+1),deviceId:0,field:f.n,kind:newKind.current,rate:String(5*f.div),
                clock:0,triggerBelow:direction.current===1,threshold:String((f.n?90:265)*f.div),suppressionMs:30000,durationMs:3000,severity:1,ruleVersion:1}
            p.board.rules=p.rules.concat([next]);p.picked=p.rules.length-1
        }
    }
    ListView {
        id:list;width:p.railWidth;y:header.height;height:p.height-y;clip:true;model:p.rules
        delegate: Rectangle {
            id:row
            required property int index
            required property var modelData
            width:list.width;height:59;color:p.picked===index?Theme.mix(Theme.surface,Theme.accent,.075):touch.containsMouse?Theme.raised:Theme.surface
            Rectangle {width:parent.width;height:1;anchors.bottom:parent.bottom;color:Theme.line}
            Rectangle {width:2;height:parent.height;color:Theme.accent;visible:p.picked===index}
            PulseDot {x:24;y:17;size:8;spread:4;tone:[Theme.info,Theme.warn,Theme.fault][row.modelData.severity]||Theme.info}
            Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
            Type {x:48;y:10;height:22;width:parent.width-112;text:row.modelData.deviceId?"仅 "+D.id(row.modelData.deviceId):D.ruleName(row.modelData);medium:true}
            Type {x:48;y:31;width:parent.width-64;text:D.limit(row.modelData)+(row.modelData.kind===1?"，持续 "+row.modelData.durationMs/1000+" 秒":"");color:Theme.ink3;px:13}
            Type {anchors.right:parent.right;anchors.rightMargin:15;y:10;height:22;color:Theme.ink3;px:13;text:p.board.alarms.filter(a=>a.ruleId===row.modelData.ruleId&&(!row.modelData.deviceId||row.modelData.deviceId===a.deviceId)).length+" 次"}
            MouseArea {id:touch;anchors.fill:parent;enabled:!p.locked;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:p.pickRow(row.index)}
        }
    }
    Rectangle {x:p.railWidth;y:64;width:1;height:list.height;color:Theme.line2}
    Item {
        id:mid;enabled:!p.locked;x:p.railWidth+p.app.margin;y:header.height+12;width:p.width-p.railWidth-p.app.side-p.app.margin*2;height:p.height-y-14
        Column {spacing:5;Type{text:D.ruleName(p.r);px:16;medium:true}
            Type {text:p.r?(p.r.deviceId?D.id(p.r.deviceId):"全场")+"   第 "+p.r.ruleVersion+" 版    ·    已触发 "+p.hits.length+" 次":"";color:Theme.ink3;px:13}}
        Tool {text:"单机覆盖";outline:true;visible:!p.readOnly&&!p.r?.deviceId;anchors.right:parent.right;onClicked:single.open()}
        FleetDialog {id:single;title:"单机规则覆盖";width:282;modal:true;anchors.centerIn:parent;standardButtons:Dialog.Ok|Dialog.Cancel
            contentItem:Picker{id:target;model:Array.from({length:100},(_,i)=>D.id(i+1))}
            onAccepted:if(p.r)p.chooseTarget(p.r.ruleId,target.currentIndex+1)}
        BarHeading {chart:distribution;y:53;width:chart.width;px:14;color:Theme.ink1;medium:true;text:p.needsSelection?"请重新选择规则":p.readOnly?"心跳离线判定":"设备读数分布"}
        Type {y:81;visible:p.readOnly&&!p.needsSelection; text:"连续 5 秒未收到心跳时判定为离线。按真实时间计时。";color:Theme.ink2;width:parent.width}
        Item {
            id:chart;opacity:p.readOnly?0:1;visible:opacity>0;enabled:!p.readOnly;x:0;y:80;width:parent.width-26;height:parent.height-y-39
            Behavior on opacity {enabled:Theme.animated;NumberAnimation{duration:150}}
            readonly property real plotLeft:distribution.firstPx/distribution.dpr
            readonly property real span:distribution.usedPx/distribution.dpr
            readonly property real cursor:plotLeft+Math.max(0,Math.min(span,(p.bound/p.factor-p.min)/(p.max-p.min)*span))
            Rectangle {x:p.r?.triggerBelow?chart.plotLeft:chart.cursor
                width:p.r?.triggerBelow?chart.cursor-chart.plotLeft:chart.plotLeft+chart.span-chart.cursor
                height:parent.height;color:Theme.alpha(Theme.accent,.065)}
            Canvas {
                id:histogram;anchors.fill:parent
                property var bins:[]
                function rebuild(){
                    const next=Array(72).fill(0)
                    for(let i=1;i<=100;i++){
                        if(p.device&&i!==p.device)continue
                        const v=D.val(p.board.machine(i),p.field)
                        if(v===null)continue
                        next[Math.max(0,Math.min(71,Math.floor((v-p.min)/(p.max-p.min)*72)))]++
                    }
                    bins=next
                    requestPaint()
                }
                Component.onCompleted:rebuild()
                Connections {target:p.board;function onRevisionChanged(){if(p.app.page===5)histogram.rebuild()}}
                Connections {target:p;function onDeviceChanged(){histogram.rebuild()}}
                onVisibleChanged:if(visible)requestPaint()
                Connections {target:Theme;function onKChanged(){if(histogram.visible)histogram.requestPaint()}}
                onPaint:{
                    const ctx=getContext("2d");ctx.reset()
                    const top=distribution.height+16,w=chart.span/bins.length
                    const graphHeight=Math.max(0,height-top-6)
                    ctx.strokeStyle=Theme.line2;ctx.lineWidth=1;ctx.beginPath()
                    for(let j=1;j<=5;++j){const y=top+graphHeight*j/5;ctx.moveTo(chart.plotLeft,y);ctx.lineTo(chart.plotLeft+chart.span,y)}
                    ctx.stroke()
                    let accum=p.r?.triggerBelow?0:bins.reduce((a,b)=>a+b,0)
                    ctx.strokeStyle=Theme.ink2;ctx.lineWidth=1.6;ctx.beginPath()
                    bins.forEach((n,i)=>{
                        accum+=p.r?.triggerBelow?n:-n
                        const y=height-6-Math.log(1+accum)/Math.log(101)*graphHeight
                        if(!i)ctx.moveTo(chart.plotLeft,y);else ctx.lineTo(chart.plotLeft+w*i,y)
                    })
                    ctx.stroke()
                }
            }
            Timeline {
                id:distribution;objectName:"ruleDistribution"
                width:parent.width;height:Math.floor(parent.height*.44)+1;bottomGutter:1;drawTop:28
                dragThrough:true
                // The distribution uses a logarithmic axis. Report the actual device count.
                values:histogram.bins.map(v=>Math.log(1+v))
                maximum:Math.log(1+Math.max(1,...histogram.bins))
                caption:i=>histogram.bins[i]+" 台"
            }
            Rectangle {x:chart.cursor;width:1.5;height:chart.height;color:Theme.accent}
            Rectangle {x:Math.max(0,Math.min(chart.width-width,chart.cursor-width/2));width:t.implicitWidth+14;height:24;radius:4;color:Theme.accent
                Type{id:t;anchors.centerIn:parent;text:p.bound/p.factor+" "+p.unit;color:Theme.inkOnAccent;medium:true}}
            Repeater {model:6;Type {required property int index;text:Math.round(p.min+(p.max-p.min)*index/5);x:chart.plotLeft+chart.span*index/5;y:chart.height+6;px:12;color:Theme.ink3}}
            MouseArea {
                anchors.fill:parent;cursorShape:Qt.SplitHCursor
                function adjust(x){p.bound=Math.round((p.min+Math.max(0,Math.min(1,(x-chart.plotLeft)/Math.max(1,chart.span)))*(p.max-p.min))*p.factor);limit.text=String(p.bound/p.factor)}
                onPressed:m=>adjust(m.x)
                onPositionChanged:m=>{if(pressed)adjust(m.x)}
            }
        }
    }
    Rectangle {enabled:!p.locked;anchors.right:parent.right;y:64;height:list.height;width:p.app.side;color:Theme.surface
        Rectangle{height:parent.height;width:1;color:Theme.line2}
        Column {x:16;y:18;spacing:15;width:parent.width-32
            Type {text:p.needsSelection?"请重新选择规则":p.device?"设备 "+D.id(p.device):"全场规则";medium:true}
            Row {Type {width:104;height:32;text:"当前限值";color:Theme.ink3} Type {height:32;text:!p.r?"—":p.readOnly?"5 秒":p.val/p.factor+" "+p.unit}}
            // One reversible timeline. First open a gap, then reveal the new
            // control. Closing the row runs those stages in reverse order.
            Item {
                id:optionalField
                objectName:"durationSlot"
                readonly property bool needed:p.r?.kind===1
                property real progress:needed?1:0
                readonly property real shift:curve(progress/.63)
                readonly property real alpha:curve((progress-.63)/.37)
                function curve(x) {const f=Math.max(0,Math.min(1,x));return f*f*(3-2*f)}
                width:parent.width;height:32+47*shift
                Behavior on progress {
                    enabled:Theme.animated && p.visible
                    NumberAnimation {duration:320;easing.type:Easing.Linear}
                }
                Row {
                    Type {width:104;height:32;text:"新限值 "+p.unit;color:Theme.ink3}
                    FleetField {id:limit;enabled:!p.readOnly;width:158;height:32;validator:DoubleValidator{decimals:3;locale:"C"} onTextEdited:if(acceptableInput)p.bound=Math.round(Number(text)*p.factor)}
                }
                Row {
                    y:47;opacity:optionalField.alpha;visible:opacity>0
                    enabled:optionalField.needed && optionalField.alpha>.9
                    Type {width:104;height:32;text:"持续时间 / 秒";color:Theme.ink3}
                    FleetSpin {
                        from:1;to:3600;width:158;editable:true
                        Binding on value {when:optionalField.needed;value:p.duration;restoreMode:Binding.RestoreNone}
                        onValueModified:p.duration=value
                    }
                }
            }
            Row {Type {width:104;height:32;text:"抑制窗口 / 秒";color:Theme.ink3}FleetSpin {enabled:!p.readOnly;from:0;to:86400;width:158;value:p.hold;editable:true;onValueModified:p.hold=value}}
            Row {Type {width:104;height:32;text:"告警级别";color:Theme.ink3}Strip {options:["提示","警告","严重"];cell:57;current:p.severity;enabled:!p.readOnly;onPicked:i=>p.severity=i}}
            Rectangle {width:parent.width;height:1;color:Theme.line}
            Type {objectName:"triggeredHeader";text:"已触发告警";medium:true}
            Type {text:p.hits.length+" 次";px:28;medium:true}
            Tool {text:"查看告警";outline:true;enabled:!!p.r;onClicked:p.app.go(1,{deviceId:p.device,ruleId:p.r.ruleId})}
        }
        Row {x:16;y:parent.height-48;spacing:8
            Tool {text:"还原";enabled:p.changed;outline:true;onClicked:p.reset()}
            Tool {text:p.needsSelection?"请重新选择":bridge.ruleEditLocked?"等待规则回读":p.readOnly?"只读规则":"保存并生效";width:p.app.side-110;primary:enabled;outline:!enabled
                enabled:!p.readOnly&&p.changed&&limit.acceptableInput&&(bridge.preview||bridge.ready&&!bridge.busy&&!bridge.ruleEditLocked&&!bridge.health.storageDegraded);onClicked:p.save()}}
    }
    MessagePane {anchors.topMargin:64;empty:!p.rules.length;status:!p.rules.length?bridge.results.rules?.state||"":"";label:"暂无规则";error:bridge.results.rules?.error||"";onRetry:p.visit({})}
}
