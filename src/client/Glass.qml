pragma ComponentBehavior: Bound
import QtQuick
import "FleetUi"

// The backdrop never includes the panel's own foreground. Only instantiate
// the capture and filter passes while this pane has a live OpenGL backdrop.
Item {
    id: pane
    required property Item scene
    required property real originX
    required property real originY
    property real radius: 13
    // Only the window-facing edge is flush. Floating glass keeps all four radii.
    property int flushEdge: 0
    readonly property real leftCorner: flushEdge === Qt.LeftEdge ? 0 : radius
    readonly property real rightCorner: flushEdge === Qt.RightEdge ? 0 : radius
    property real veil: .48
    property real captureWidth: width
    readonly property bool live: visible && width > 0 && height > 0 && scene
                                 && scene.visible && scene.width > 0 && scene.height > 0
                                 && GraphicsInfo.api === GraphicsInfo.OpenGL
    Rectangle {
        anchors.fill: parent
        topLeftRadius: pane.leftCorner
        bottomLeftRadius: pane.leftCorner
        topRightRadius: pane.rightCorner
        bottomRightRadius: pane.rightCorner
        color: Theme.surface
        border.color: Theme.line
        visible: !pane.live
        GlassFilm {
            anchors.fill:parent
            topLeftRadius:pane.leftCorner;bottomLeftRadius:pane.leftCorner
            topRightRadius:pane.rightCorner;bottomRightRadius:pane.rightCorner
        }
    }
    Loader {
        anchors.fill: parent
        active: pane.live
        sourceComponent: Item {
            id: filter
            // Include the neighbouring scene at the edges of a floating pane.
            // Keep the entire rail's sample grid fixed while it opens/closes.
            readonly property int pitch: height < 65 ? 2 : 4
            readonly property int pad: pitch * 9
            readonly property real sceneWidth: Math.max(1,pane.scene?.width ?? 1)
            readonly property real sceneHeight: Math.max(1,pane.scene?.height ?? 1)
            readonly property real spanX: Math.min(sceneWidth,pane.captureWidth + pad*2)
            readonly property real spanY: Math.min(sceneHeight,height + pad*2)
            readonly property real sampleX: Math.max(0,Math.min(sceneWidth-spanX,pane.originX-pad))
            readonly property real sampleY: Math.max(0,Math.min(sceneHeight-spanY,pane.originY-pad))
            readonly property int columns: Math.max(2,Math.ceil(spanX / pitch))
            readonly property int rows: Math.max(2,Math.ceil(spanY / pitch))

            // The first bilinear lookup averages a 2x2 patch of this capture.
            // All horizontal taps land between texels, with no skipped rows.
            ShaderEffectSource {
                id: backdrop
                visible: false
                smooth: true
                sourceItem: pane.scene
                sourceRect: Qt.rect(filter.sampleX,filter.sampleY,filter.spanX,filter.spanY)
                textureSize: Qt.size(filter.columns*2,filter.rows*2)
            }
            component BlurPass: ShaderEffectSource {
                id: pass
                required property Item inputTexture
                required property vector2d stride
                visible: false
                smooth: true
                format: ShaderEffectSource.RGBA16F
                sourceItem: ShaderEffect {
                    width: pass.textureSize.width
                    height: pass.textureSize.height
                    property variant source: pass.inputTexture
                    property vector2d axis: pass.stride
                    fragmentShader: "qrc:/console/frost.frag.qsb"
                }
            }
            BlurPass {
                id: horizontal
                inputTexture: backdrop
                stride: Qt.vector2d(1/filter.columns,0)
                textureSize: Qt.size(filter.columns,filter.rows)
            }
            BlurPass {
                id: vertical
                inputTexture: horizontal
                stride: Qt.vector2d(0,1/filter.rows)
                textureSize: horizontal.textureSize
            }
            ShaderEffect {
                anchors.fill: parent
                property variant source: vertical
                property real strength: pane.veil
                property real day: Theme.k
                property vector2d corners: Qt.vector2d(pane.leftCorner,pane.rightCorner)
                property vector2d paneSize: Qt.vector2d(Math.max(1,width),Math.max(1,height))
                property vector4d crop: Qt.vector4d((pane.originX-filter.sampleX)/filter.spanX,
                                                    (pane.originY-filter.sampleY)/filter.spanY,
                                                    width/filter.spanX,height/filter.spanY)
                fragmentShader: "qrc:/console/glass.frag.qsb"
            }
        }
    }
}
