// The scene, glass, icons and typography use one reversible daylight clock.
// 用法：import FleetUi 之后直接写 Theme.surface、Theme.sizeM。换主题只改 Theme.dark
pragma Singleton
import QtQuick

QtObject {
    id: theme

    property bool dark: true
    property bool animated: true
    property bool foreground: true
    property real pulse: 0
    readonly property bool motionActive: animated && foreground
    property NumberAnimation pulseClock: NumberAnimation {
        target:theme; property:"pulse"; from:0; to:1; duration:1800; loops:Animation.Infinite
        running:theme.motionActive
        easing.type:Easing.BezierSpline; easing.bezierCurve:[.2,.8,.2,1,1,1]
    }
    readonly property real glassOpacity: .05
    readonly property real gloss: .05
    // Share the coating colours instead of recalculating them for every
    // button, including those in previously visited pages.
    readonly property color filmTop: alpha(mix("#f4f4ef","#ffffff",k),glassOpacity)
    readonly property color filmBottom: alpha(mix("#b6b6b0","#927b63",k),glassOpacity*.28)
    readonly property color filmEdge: alpha(mix("#f4f4ef","#ffffff",k),gloss)
    readonly property color lensWell: swatch("#101010","#e7e4df",k)
    readonly property color lensFill: swatch("#333331","#fffefa",k)
    readonly property color lensShade: alpha(mix("#000000","#493b2b",k),.29-.17*k)
    readonly property color lensShine: alpha(mix("#f7f7f3","#fff3d9",k),gloss)
    property Item backdrop: null
    readonly property color controlEdge: mix(line, line2, .58)
    readonly property color menuEdge: mix(line2, ink4, .22)
    readonly property color plate: mix(surface, raised, .24)
    readonly property int corner: 6
    // 0 = 夜，1 = 昼。界面颜色和三维场景的光照都跟这一个量走，换主题时两边同步
    property real phase: 0
    readonly property real k: phase * phase * (3 - 2 * phase)
    readonly property bool transitioning: themeTween.running
    property NumberAnimation themeTween: NumberAnimation {
        target:theme;property:"phase"
        easing.type:Easing.Linear
    }
    function retargetDaylight() {
        themeTween.stop()
        const end=dark?0:1
        if (!motionActive || Math.abs(end-phase)<.001) { phase=end;return }
        // Sample remaining travel once, never bind duration to its own progress.
        // A quick reversal follows the same light curve from the current frame.
        themeTween.duration=Math.max(1, Math.round(duration5*Math.abs(end-phase)))
        themeTween.to=end
        themeTween.start()
    }
    onDarkChanged:retargetDaylight()
    onMotionActiveChanged:if(!motionActive && transitioning)retargetDaylight()

    function mix(a: color, b: color, t: real): color {
        return t <= 0 ? a : t >= 1 ? b : Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t)
    }
    // The Quick surface is RGBA8. Do not invalidate hundreds of text and
    // shape nodes for a sub-byte difference in a shared, opaque swatch.
    function swatch(a: color, b: color, t: real): color {
        if (t<=0) return a
        if (t>=1) return b
        return Qt.rgba(Math.round((a.r+(b.r-a.r)*t)*255)/255,
                       Math.round((a.g+(b.g-a.g)*t)*255)/255,
                       Math.round((a.b+(b.b-a.b)*t)*255)/255,1)
    }
    function alpha(c: color, a: real): color {
        return Qt.rgba(c.r, c.g, c.b, c.a * a)
    }

    // Cross the low-contrast midpoint without snapping text from white to black.
    readonly property real inkPhase: {
        const v=Math.max(0,Math.min(1,(k-.21)/.56))
        return v*v*(3-2*v)
    }
    // 颜色
    readonly property color canvas: swatch("#151514", "#DDDAD3", k) // 窗口底、车间底
    readonly property color surface: swatch("#181817", "#F4F2EE", k) // 栏、检查器、页面
    readonly property color raised: swatch("#222220", "#FFFFFF", k) // 控件、悬停行、对话框
    readonly property color sunk: swatch("#131312", "#EAE7E1", k) // 图表底、输入框
    readonly property color line: swatch("#343431", "#DAD6CE", k) // 发丝线
    readonly property color line2: swatch("#464642", "#BFB9AE", k) // 控件边、需要看清的边界
    readonly property color ink1: swatch("#ECEBE6", "#1D1A16", inkPhase) // 正文、读数
    readonly property color ink2: swatch("#BABAB6", "#544D44", inkPhase) // 次要文字
    readonly property color ink3: swatch("#A6A59D", "#6E665B", inkPhase) // 标签、刻度（对 surface ≥ 4.5:1）
    readonly property color ink4: swatch("#686864", "#A79F93", k) // 只用于非文字的弱图形
    readonly property color accent: swatch("#F0764D", "#B24B1B", k) // 选中、当前、可操作的重点，绝不表示告警
    readonly property color accent2: swatch("#F28B65", "#9C3F14", k) // 强调色悬停
    readonly property color inkOnAccent: swatch("#191916", "#FFFFFF", k) // 强调色按钮上的字
    readonly property color fault: swatch("#FF6A62", "#C4212C", k) // 物理故障、严重告警
    readonly property color faultBg: swatch("#33191A", "#F9DEDC", k) // 故障底
    readonly property color faultFill: swatch("#D23F3E", "#C4212C", k) // 故障方块的实底，上面只放白色图形
    readonly property color warn: swatch("#EDB149", "#8F5D00", k) // 警告、暂停、停止中
    readonly property color warnBg: swatch("#35280F", "#F6E8C8", k) // 警告底
    readonly property color info: swatch("#86B2DB", "#2A6296", k) // 提示级告警
    readonly property color infoBg: swatch("#17273A", "#DCE8F3", k) // 提示底
    readonly property color ok: swatch("#73BE93", "#2C744B", k) // 已确认、已落库、链路正常
    readonly property color deck: swatch("#20201F", "#EFEEE9", k) // 平面图区台
    readonly property color deckLine: swatch("#343431", "#CCC7BD", k) // 区台边线
    readonly property color cell: swatch("#262624", "#FBFAF8", k) // 机位卡片
    readonly property color cell2: swatch("#2A2A28", "#FFFFFF", k) // 机位卡片悬停
    readonly property color stationPlate: swatch("#2B2B29", "#FFFEFA", k)
    readonly property color stationHot: swatch("#3B3B38", "#FFFFFF", k)
    readonly property color quietCell: swatch("#242422", "#EAE9E4", k)
    readonly property color stationSlot: swatch("#484844","#DDDCD4",k)
    readonly property color stationFill: swatch("#D8D7D0","#625E54",k)
    readonly property color stationIssue: swatch("#411F20","#F4DED9",k)
    readonly property color issueInk: swatch("#FFE7DF","#8F211E",inkPhase)
    readonly property color issueEdge: swatch("#89403B","#E2B9AF",k)
    readonly property color stationCritical: swatch("#B83130","#B7272D",k)
    readonly property color stationShade: alpha("#000000",.18-.09*k)
    readonly property color miniCase: swatch("#474745","#D2D0C9",k)
    readonly property color miniWall: swatch("#71716C","#AAA69D",k)
    readonly property color miniRail: swatch("#C4C0B5","#77746B",k)
    readonly property color miniWell: swatch("#171716","#ECEAE3",k)
    readonly property color miniBed: swatch("#565550","#B6B4AD",k)
    readonly property color checkEdge: mix(line2,ink4,.6)
    readonly property color bed: swatch("#141413", "#E6E2DB", k) // 卡片里热床方块的底
    readonly property color fill: swatch("#A6A59D", "#A79C8D", k) // 打印进度填充
    readonly property color fillTop: swatch("#ECEBE6", "#5E564B", k) // 进度填充的上沿
    readonly property color hot: swatch("#E58458", "#B24B1B", k) // 热端曲线
    readonly property color bedline: swatch("#A9B7C4", "#476479", k) // 热床曲线

    // 字体。两个名字都是别名，启动时由 cpp/FleetFonts.h 接到真正的文件：拉丁字母和数字同一个可变字体，汉字分 Regular、Medium
    readonly property string family: "Fleet"
    readonly property string familyMedium: "Fleet Medium"
    // 拉丁字体的上升、下降，单位是字号的倍数；FleetText 用它把行高摆成和网页一样
    readonly property real fontAscent: 0.878
    readonly property real fontDescent: 0.210
    // Keep glyph runs and line metrics stable while changing theme.
    readonly property int weightRegular: 415
    readonly property int weightMedium: 540
    readonly property int weightBold: 640
    readonly property int widthNormal: 96
    readonly property int widthNarrow: 78
    readonly property int sizeS: 13
    readonly property int lineS: 18
    readonly property int sizeM: 14
    readonly property int lineM: 20
    readonly property int sizeL: 16
    readonly property int lineL: 24
    readonly property int sizeXl: 20
    readonly property int lineXl: 28
    readonly property int sizeXxl: 28
    readonly property int lineXxl: 34
    readonly property int sizeHero: 44
    readonly property int lineHero: 48

    // 间距、圆角、控件高、版面
    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 20
    readonly property int space6: 24
    readonly property int space8: 32
    readonly property int space10: 40
    readonly property int radiusS: 2
    readonly property int radiusM: 4
    readonly property int radiusL: 6
    readonly property int controlS: 24
    readonly property int controlM: 30
    readonly property int controlL: 36
    readonly property int layoutTopbar: 48
    readonly property int layoutStatusbar: 28
    readonly property int layoutLeft: 248
    readonly property int layoutLeftMini: 56
    readonly property int layoutRight: 340
    readonly property int layoutRightNarrow: 320
    readonly property int layoutDialog: 440
    readonly property int layoutDrawer: 376
    readonly property int layoutRow: 36

    // 时长（毫秒）与缓动。缓动用法：easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.easeMove
    readonly property int duration1: 90 // 按下、悬停底色
    readonly property int duration2: 160 // 小件出现消失、平面淡出露出三维
    readonly property int duration3: 240 // 面板、抽屉、对话框、三维淡入平面
    readonly property int duration4: 420 // 100 台与 25 台之间的连续放大
    readonly property int duration5: 680 // 昼夜切换：界面底色与三维光照同步
    readonly property list<real> easeMove: [0.32, 0.72, 0.18, 1, 1, 1] // 位移与缩放，默认
    readonly property list<real> easeOut: [0.16, 0.84, 0.3, 1, 1, 1] // 进入
    readonly property list<real> easeInout: [0.6, 0.02, 0.2, 1, 1, 1] // 长距离运镜
    readonly property list<real> easeIn: [0.5, 0, 0.9, 0.4, 1, 1] // 离开
}
