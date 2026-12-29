import QtQuick
import "FleetUi"
Rectangle {
    id: surface
    property real veil: .76
    property bool textured: !!Theme.backdrop && visible && width > 0 && height > 0
    radius: 8
    color:textured ? "transparent" : Theme.plate
    border.color:textured ? "transparent" : Theme.menuEdge
    antialiasing:true
    Loader {
        anchors.fill:parent
        active:surface.textured
        sourceComponent:Glass {
            id:material
            scene:Theme.backdrop
            radius:surface.radius;veil:surface.veil
            function locate() {
                if (!scene) return
                const pt=mapToItem(scene,0,0)
                originX=pt.x;originY=pt.y
            }
            originX:0;originY:0
            Component.onCompleted:locate()
            Connections {
                target:surface.parent
                function onXChanged(){material.locate()}
                function onYChanged(){material.locate()}
            }
        }
    }
    Rectangle {anchors.fill:parent;anchors.margins:1;radius:Math.max(0,surface.radius-1)
        color:"transparent";border.color:Theme.alpha(Theme.mix("#f7f7f3","#fff6dc",Theme.k),Theme.gloss*(1-.45*Theme.k))}
}
