// FleetText.qml — 全部文字都用它：可变字体的字重和字宽、等宽数字、按行高摆位
// boxY + lineBox 描述一行占的盒子，基线按拉丁字体的上升和下降算，和网页的 line-height 摆法一致，汉字不会把基线顶歪
import QtQuick

Text {
    id: label

    property real size: Theme.sizeM
    property real lineBox: Theme.lineM
    property real boxY: 0
    property bool medium: false
    property bool narrow: false
    // Animated labels retain a single glyph layout for the whole flight.
    // Scale about the very same baseline instead of re-hinting at every step.
    property int designSize: 0
    readonly property bool scalable: designSize > 0
    readonly property real visualWidth: implicitWidth * scale
    readonly property real baseY: boxY + (lineBox + size * (Theme.fontAscent - Theme.fontDescent)) / 2

    y: (scalable ? baseY : Math.round(baseY)) - baselineOffset * scale
    textFormat: Text.PlainText
    renderType: Text.QtRendering
    renderTypeQuality: Text.HighRenderTypeQuality
    color: Theme.ink1
    font.family: medium ? Theme.familyMedium : Theme.family
    font.hintingPreference: Font.PreferNoHinting // 字距按小数走，和网页一致；Windows 低分屏上嫌虚可换 PreferVerticalHinting
    font.pixelSize: scalable ? designSize : Math.max(1, Math.round(size))
    scale: scalable ? size / designSize : 1
    transformOrigin: Item.TopLeft
    font.weight: medium ? Font.Medium : Font.Normal // 两档必须和两个别名配对用，否则 Qt 的字体缓存会把它们认成同一个
    font.variableAxes: ({ "wght": medium ? Theme.weightMedium : Theme.weightRegular, "wdth": narrow ? Theme.widthNarrow : Theme.widthNormal })
    font.features: ({ "tnum": 1 })
}
