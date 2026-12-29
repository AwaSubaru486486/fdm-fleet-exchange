// Icon.qml — 单色线性图标。路径来自 Icons.js，颜色和线宽在用的地方给，换主题跟着变
// 用 Shape 画而不是 Image 加载 svg：Image 会按加载时的尺寸栅格化，换色还要套一层效果；Shape 在任意缩放下都是矢量
import QtQuick
import QtQuick.Shapes
import "Icons.js" as Icons

Item {
    id: icon

    property string name: ""
    property real size: 16
    property color color: Theme.ink2
    property real stroke: 1.7 // 以 24 格画布为准，和 svg 的 stroke-width 同义

    implicitWidth: size
    implicitHeight: size
    visible: name !== ""

    Shape {
        width: 24
        height: 24
        scale: icon.size / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: Icons.filled[icon.name] === true ? "transparent" : icon.color
            strokeWidth: icon.stroke
            fillColor: icon.name in Icons.filled ? icon.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: Icons.path[icon.name] || "" }
        }
    }
}
