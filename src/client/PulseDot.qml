import QtQuick
import QtQuick.Shapes
import "FleetUi"

Item {
    id: dot
    property color tone: Theme.info
    property real size: 8
    property real spread: 5
    property bool pulsing: true
    property real extension: 0
    property real pulseOpacity: 1
    implicitWidth: size + extension
    implicitHeight: size
    anchors.alignWhenCentered: false
    component Disc: Rectangle {
        id: disc
        property color ink
        readonly property bool raster: GraphicsInfo.api === GraphicsInfo.Software
        radius:height/2
        color:raster ? "transparent" : ink
        antialiasing:true
        // Qt's software backend snaps each Rectangle separately. A path
        // preserves subpixel placement there. GPU scenes keep batched quads.
        Loader {
            anchors.fill:parent
            active:disc.raster && disc.visible
            sourceComponent:Shape {
                ShapePath {
                    strokeWidth:-1
                    fillColor:disc.ink
                    PathRectangle {width:disc.width;height:disc.height;radius:disc.radius}
                }
            }
        }
    }
    // Scaling the halo around the shared centre avoids both anchor rounding
    // and rebuilding the circle geometry as its diameter changes.
    Disc {
        objectName: "pulseHalo"
        visible: dot.pulsing && dot.pulseOpacity>0 && Theme.motionActive && dot.visible && dot.opacity>0
        x:(dot.width-width)/2; y:(dot.height-height)/2
        width:dot.size;height:width
        scale:visible && dot.size>0 ? 1+2*dot.spread*Theme.pulse/dot.size : 1
        ink:dot.tone
        opacity: visible ? .52*(1-Theme.pulse)*dot.pulseOpacity : 0
    }
    Disc {
        objectName: "pulseCore"
        x:(dot.width-width)/2; y:(dot.height-height)/2
        width:dot.size+dot.extension;height:dot.size
        ink:dot.tone
    }
}
