import QtQuick
import QtQuick.Controls
import "FleetUi"

Item {
    id:t
    property var columns:[]
    property var rows:[]
    property var keyOf:r=>r
    property var cells:r=>[]
    property var selectedKey:null
    property bool selected:true
    property int margin:16
    property bool freeze:false
    property var rendered:[]
    property var waiting:null
    property int sortIndex:-1
    property bool ascending:false
    property alias scroll:body
    signal chosen(var record)
    signal cellAction(var record,int col)
    readonly property real units:columns.reduce((total,col)=>total+col[1],0)||1
    function updated(){
        let list=rows
        const col=columns[sortIndex]
        if(col&&col[2]){
            const sign=ascending?1:-1
            list=list.slice().sort((a,b)=>col[2](a)>col[2](b)?sign:col[2](a)<col[2](b)?-sign:0)
        }
        if(freeze&&within.hovered&&rendered.length){waiting=list;return}
        applyRows(list)
    }
    function applyRows(list){
        const pos=body.contentY
        rendered=list
        waiting=null
        body.contentY=Math.max(0,Math.min(pos,body.contentHeight-body.height))
    }
    Component.onCompleted:updated()
    onRowsChanged:Qt.callLater(updated)
    Rectangle {
        id:columnHeader;width:parent.width;height:32;color:Theme.surface
        Row {
            x:t.margin
            Repeater {
                model:t.columns
                Item {
                    required property int index
                    required property var modelData
                    width:(columnHeader.width-t.margin*2)*modelData[1]/t.units;height:32
                    Type {text:modelData[0];height:32;px:13;color:hover.containsMouse?Theme.ink1:Theme.ink3;width:parent.width-4}
                    Icon {visible:t.sortIndex===index;name:t.ascending?"chevron-up":"chevron-down";size:13;x:Math.min(parent.width-15,modelData[0].length*13+6);y:10}
                    MouseArea {id:hover;anchors.fill:parent;enabled:!!modelData[2];cursorShape:Qt.PointingHandCursor;hoverEnabled:true;onClicked:{t.ascending=t.sortIndex===index?!t.ascending:false;t.sortIndex=index;t.updated()}}
                }
            }
        }
        Rectangle {width:parent.width;height:1;y:31;color:Theme.line2}
    }
    HoverHandler {id:within;onHoveredChanged:if(!hovered&&t.waiting)t.applyRows(t.waiting)}
    ListView {
        id:body
        width:parent.width;y:32;height:Math.max(0,parent.height-y)
        clip:true;model:t.rendered;boundsBehavior:Flickable.StopAtBounds;reuseItems:true
        ScrollBar.vertical:ScrollBar{}
        delegate:Rectangle {
            id:row
            required property var modelData
            required property int index
            readonly property var fields:t.cells(modelData)
            readonly property bool current:t.selected && t.selectedKey!==null && t.keyOf(modelData)===t.selectedKey
            height:36;width:body.width
            visible: y+height>body.contentY && y<body.contentY+body.height
            color:current?Theme.mix(Theme.surface,Theme.accent,.074):h.hovered?Theme.raised:Theme.surface
            Behavior on color {enabled:Theme.motionActive && !Theme.transitioning;ColorAnimation{duration:Theme.duration1;easing.type:Easing.OutCubic}}
            Rectangle {height:1;y:35;width:parent.width;color:Theme.line}
            Rectangle {width:2;height:36;color:Theme.accent;visible:row.current}
            HoverHandler{id:h;cursorShape:Qt.PointingHandCursor}
            Row {
                x:t.margin
                Repeater {
                    model:t.columns
                    Item {
                        required property var modelData
                        required property int index
                        id: field
                        readonly property var cell:row.fields[index]
                        readonly property bool rich:cell!==null && typeof cell==="object"
                        // Resolve semantic roles here. Animated theme colours must
                        // not reformat dates or rebuild all nine fields of a row.
                        readonly property color ink: !visible ? "transparent" : rich && cell.tone ? Theme[cell.tone] : Theme.ink1
                        width:Math.max(0,(body.width-t.margin*2)*modelData[1]/t.units);height:36
                        Loader {
                            anchors.verticalCenter:parent.verticalCenter
                            active:field.rich && !!field.cell.checkable
                            sourceComponent:Rectangle {
                                width:15;height:15;radius:4
                                color:field.cell?.checked?Theme.accent:Theme.sunk
                                border.color:field.cell?.checked?Theme.accent:Theme.checkEdge
                                Behavior on color {enabled:Theme.animated&&!Theme.transitioning;ColorAnimation{duration:Theme.duration1}}
                                Icon {anchors.centerIn:parent;size:12;name:field.cell?.checked?"check":"";color:Theme.inkOnAccent}
                            }
                        }
                        Loader {
                            x:3;anchors.verticalCenter:parent.verticalCenter
                            active:field.rich && !!field.cell.dot
                            sourceComponent:PulseDot {size:7;spread:3;tone:field.ink}
                        }
                        Loader {
                            anchors.verticalCenter:parent.verticalCenter
                            active:field.rich && !!field.cell.icon
                            sourceComponent:Icon {
                                size:15;name:field.cell?.icon||""
                                color:field.cell?.tone?field.ink:Theme.ink2
                            }
                        }
                        Type {x:field.rich && (field.cell.icon||field.cell.dot)?21:0;height:parent.height;width:Math.max(0,parent.width-x-5);text:field.rich?field.cell.text??"":field.cell??"?";px:13
                            color:field.ink;medium:field.rich&&!!field.cell.strong}
                        MouseArea {
                            anchors.fill:parent;cursorShape:Qt.PointingHandCursor
                            onClicked:{t.chosen(row.modelData);t.cellAction(row.modelData,index)}
                        }
                    }
                }
            }
        }
    }
}
