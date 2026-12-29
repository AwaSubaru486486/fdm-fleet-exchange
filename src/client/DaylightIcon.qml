import QtQuick
import QtQuick.Shapes
import "FleetUi"

Item {
    id: icon
    required property color ink
    readonly property real phase: Theme.k
    // Both states share the same outer arc. As the rays retract, the
    // top-right quadrant bends inwards and becomes the crescent.
    Item {
        width:24;height:24
        anchors.centerIn:parent
        scale:Math.min(icon.width,icon.height)/24
        rotation:-14*icon.phase
        Repeater {
            model:8
            Item {
                required property int index
                anchors.fill:parent;rotation:index*45
                Rectangle {
                    x:11.15;y:2.2+2*icon.phase
                    width:1.7;height:3.7-2*icon.phase;radius:.85
                    color:icon.ink;opacity:Math.max(0,1-2*icon.phase)
                }
            }
        }
        Shape {
            anchors.fill:parent
            preferredRendererType:Shape.CurveRenderer
            readonly property real r:3.8+4.2*icon.phase
            readonly property real tangent:r*(.5523-.90*icon.phase)
            readonly property real edge:r*(1-1.12*icon.phase)
            id: disc
            ShapePath {
                strokeColor:icon.ink;strokeWidth:1.7;joinStyle:ShapePath.RoundJoin
                fillColor:"transparent"
                startX:12;startY:12-disc.r
                PathArc {x:12+disc.r;y:12;radiusX:disc.r;radiusY:disc.r;useLargeArc:true;direction:PathArc.Counterclockwise}
                PathCubic {
                    x:12;y:12-disc.r
                    control1X:12+disc.edge;control1Y:12-disc.tangent
                    control2X:12+disc.tangent;control2Y:12-disc.edge
                }
            }
        }
    }
}
