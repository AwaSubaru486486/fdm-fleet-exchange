import QtQuick
import QtQuick.Shapes
import "PlanParts.js" as Parts

// Scale one fixed assembly. The rails, spool and part never reflow on zoom.
Item {
    id: printer
    required property int deviceId
    required property bool preview
    required property real progress
    required property bool quiet
    readonly property var part: preview ? Parts.stations[deviceId - 1] : null
    readonly property int modelIndex: part ? part[0] : -1
    readonly property int slice: Math.max(0, Math.min(63, Math.round(progress * 63)))
    readonly property bool hasPart: modelIndex >= 0 && progress > 0
    readonly property color material: part ? part[1] : Theme.ink3
    readonly property color rim: Theme.mix(material, Theme.miniRail, .44)
    readonly property var paths: hasPart ? Parts.profiles[modelIndex][slice] : null
    Item {
        width:96;height:76
        scale:Math.min(printer.width/width,printer.height/height)
        x:(printer.width-width*scale)/2;y:(printer.height-height*scale)/2
        transformOrigin:Item.TopLeft
        Rectangle {x:1;y:4;width:66;height:71;radius:8;color:"#23000000"}
        Rectangle {
            x:0;y:1;width:66;height:71;radius:7;color:Theme.miniCase
            border.width:1.5;border.pixelAligned:false;border.color:Theme.miniWall
            Rectangle {x:7;y:8;width:52;height:55;radius:3;color:Theme.miniWell}
            Rectangle {x:11;y:14;width:44;height:45;radius:2;color:Theme.miniBed}
            Rectangle {x:21;y:4;width:24;height:1.8;radius:1;color:Theme.miniRail}
            Rectangle {x:8;y:12;width:1.5;height:47;color:Theme.miniRail}
            Rectangle {x:56;y:12;width:1.5;height:47;color:Theme.miniRail}
            Rectangle {x:11;y:66;width:32;height:2;radius:1;color:printer.hasPart?printer.rim:Theme.miniWall}
            Rectangle {x:49;y:65;width:9;height:4;radius:1;color:Theme.miniWell}
        }
        // Same model and current layer as the native machine. No borrowed
        // preview geometry when the live protocol supplies no mesh.
        Shape {
            objectName:"printedContour"
            visible:printer.hasPart
            width:660;height:720;scale:.1;transformOrigin:Item.TopLeft
            preferredRendererType:Shape.CurveRenderer
            ShapePath {
                strokeWidth:-1
                fillColor:Qt.darker(printer.material,1.67)
                PathSvg {path:printer.paths ? Parts.outlines[printer.paths[1]] : ""}
            }
            ShapePath {
                strokeColor:printer.rim;strokeWidth:12
                fillRule:ShapePath.OddEvenFill;joinStyle:ShapePath.RoundJoin
                fillColor:printer.material
                PathSvg {path:printer.paths ? Parts.outlines[printer.paths[0]] : ""}
            }
        }
        Rectangle {x:70;y:22;width:25;height:33;radius:4;color:Theme.miniCase}
        Rectangle {
            x:69;y:24;width:27;height:27;radius:13.5;color:Theme.miniWell
            border.width:1.5;border.pixelAligned:false;border.color:Theme.miniWall
            Rectangle {
                x:4;y:4;width:19;height:19;radius:9.5;color:Theme.miniWell
                border.color:printer.quiet ? Theme.miniWall : printer.material
                border.width:4.5;border.pixelAligned:false
            }
            Rectangle {x:11;y:11;width:5;height:5;radius:2.5;color:Theme.miniRail}
        }
        Shape {
            preferredRendererType:Shape.CurveRenderer
            ShapePath {
                strokeWidth:1.4;strokeColor:Theme.miniRail;fillColor:"transparent"
                PathSvg {path:"M82 29 Q77 3 37 16"}
            }
        }
        Rectangle {x:6;y:16;width:54;height:3;radius:1;color:Theme.miniWall}
        Rectangle {
            x:26;y:12;width:15;height:10;radius:2;color:Theme.miniCase
            border.width:1;border.color:Theme.miniWell
            Rectangle {x:4;y:3;width:7;height:2;radius:1;color:Theme.miniRail}
        }
    }
}
