// MiniChart.qml — 两条（或几条）曲线各占一格，共用横轴和游标。对应网页原型 js/ui.js 的 U.chart 的核心部分
// 热端 220 度与热床 65 度放一格会把噪声压平，所以分格。缺测断开不补线，隔得太久没有样本也断开，绝不连成一条直线骗人
//
// 几张图要联动，就把 cursorTime 绑到同一个量上：
//   MiniChart { id: a; cursorTime: page.cursor; onCursorMoved: t => page.cursor = t }
import QtQuick

Item {
    id: chart

    property var times: []       // 毫秒，升序
    // [{ label, unit, digits, color, values: [数或 null], limit: 数或 null, below: 限值是不是下限, span: 最小量程 }]
    property var series: []
    property real gapMs: 60000   // 相邻两点隔得比这久就断开
    property real cursorTime: -1 // −1 = 没有游标
    property var formatTime: ms => { const s = Math.floor(ms / 1000), p = n => (n < 10 ? "0" : "") + n; return p(Math.floor(s / 3600)) + ":" + p(Math.floor(s / 60) % 60) + ":" + p(s % 60); }

    signal cursorMoved(real time) // −1 = 移出

    readonly property int cursorIndex: cursorTime < 0 ? -1 : nearest(cursorTime)
    readonly property real gutter: 38 // 右侧留给刻度
    readonly property real footer: 20 // 下沿留给时刻
    readonly property real from: times.length ? times[0] : 0
    readonly property real to: times.length ? times[times.length - 1] : 1
    readonly property real plotWidth: width - gutter
    readonly property real cellGap: 10
    readonly property real cellHeight: (height - footer - cellGap * (series.length - 1)) / Math.max(1, series.length)

    implicitHeight: 178

    function xOf(t: real): real {
        return (t - from) / Math.max(1, to - from) * plotWidth;
    }
    function nearest(t: real): int {
        let lo = 0, hi = times.length - 1;
        if (hi < 0)
            return -1;
        while (hi - lo > 1) {
            const m = (lo + hi) >> 1;
            if (times[m] < t)
                lo = m;
            else
                hi = m;
        }
        return t - times[lo] < times[hi] - t ? lo : hi;
    }
    // 量程：数据占中间八成多，限值离得不太远时一起框进来
    function range(s: var): var {
        const span = s.span || 10, v = s.values;
        let a = Infinity, b = -Infinity;
        for (let i = 0; i < v.length; i++) {
            if (v[i] === null || v[i] === undefined)
                continue;
            a = Math.min(a, v[i]);
            b = Math.max(b, v[i]);
        }
        if (a > b) {
            a = 0;
            b = span;
        }
        if (s.limit !== null && s.limit !== undefined) {
            if (!s.below && b > s.limit - span * 1.2)
                b = Math.max(b, s.limit);
            if (s.below && a < s.limit + span * 1.2)
                a = Math.min(a, s.limit);
        }
        const w = Math.max(b - a, span), m = (a + b) / 2;
        return [m - w * 0.58, m + w * 0.62];
    }
    function niceStep(w: real): real {
        const p = Math.pow(10, Math.floor(Math.log(w) / Math.LN10 + 1e-9)), k = w / p;
        return (k > 5 ? 2 : k > 2.4 ? 1 : k > 1.2 ? 0.5 : 0.25) * p;
    }
    // Resolve colour on demand. A change of light must not replace the
    // sample arrays and recreate tick delegates on every animation frame.
    function stroke(s: var): color {
        return s.colorRole ? Theme[s.colorRole] : s.color
    }
    function repaint(): void {
        if (visible) plot.requestPaint();
    }

    onVisibleChanged: if (visible) repaint()
    onTimesChanged: repaint()
    onSeriesChanged: repaint()
    onWidthChanged: repaint()
    onHeightChanged: repaint()
    Connections { target: Theme; function onKChanged() { chart.repaint(); } }

    // 曲线、网格、限值画在一张画布上，只在数据或尺寸变时重画；游标是另外的图元，移动时不重画曲线
    Canvas {
        id: plot
        width: chart.plotWidth
        height: chart.height
        renderStrategy: Canvas.Cooperative

        onPaint: {
            const g = getContext("2d"), w = width;
            g.reset();
            g.lineJoin = "round";
            chart.series.forEach((s, k) => {
                const y0 = k * (chart.cellHeight + chart.cellGap), top = y0 + 22, h = chart.cellHeight - 22, r = chart.range(s), a = r[0], b = r[1];
                const Y = v => top + (1 - (v - a) / (b - a)) * h, step = chart.niceStep((b - a) * Math.max(1, 92 / h));
                g.lineWidth = 1;
                g.strokeStyle = Theme.line;
                for (let q = Math.ceil(a / step) * step; q < b; q += step) {
                    const y = Math.round(Y(q)) + 0.5;
                    if (y < top + 3)
                        continue;
                    g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke();
                }
                g.strokeStyle = Theme.line2;
                g.beginPath(); g.moveTo(0, Math.floor(y0 + chart.cellHeight) + 0.5); g.lineTo(w, Math.floor(y0 + chart.cellHeight) + 0.5); g.stroke();

                const has = s.limit !== null && s.limit !== undefined, over = has && (s.below ? s.limit > a : s.limit < b), yl = over ? Y(s.limit) : 0;
                if (over) {
                    g.strokeStyle = Theme.fault;
                    for (let x = 0; x < w; x += 6) { g.beginPath(); g.moveTo(x, Math.round(yl) + 0.5); g.lineTo(x + 3, Math.round(yl) + 0.5); g.stroke(); }
                }
                const path = () => {
                    g.beginPath();
                    let pen = false, before = 0;
                    for (let i = 0; i < s.values.length; i++) {
                        const v = s.values[i], t = chart.times[i];
                        if (v === null || v === undefined || pen && t - before > chart.gapMs)
                            pen = false;
                        if (v === null || v === undefined)
                            continue;
                        const x = Math.round(chart.xOf(t) * 2) / 2;
                        if (pen) g.lineTo(x, Y(v)); else g.moveTo(x, Y(v));
                        pen = true;
                        before = t;
                    }
                };
                g.save();
                g.beginPath(); g.rect(0, y0, w, chart.cellHeight); g.clip();
                g.strokeStyle = chart.stroke(s); g.lineWidth = 1.5;
                path(); g.stroke();
                if (over) { // 越过限值的部分换故障色再描一遍
                    g.beginPath();
                    if (s.below) g.rect(0, yl, w, Math.max(0, top + h - yl)); else g.rect(0, top, w, Math.max(0, yl - top));
                    g.clip();
                    g.strokeStyle = Theme.fault; g.lineWidth = 2;
                    path(); g.stroke();
                }
                g.restore();
            });
        }
    }

    Repeater { // 每格的标题、当前读数、刻度、游标上的点
        model: chart.series.length
        Item {
            id: cell
            required property int index
            readonly property var s: chart.series[index]
            readonly property var bounds: chart.range(s)
            readonly property real head: 22
            readonly property real plotHeight: chart.cellHeight - 22
            readonly property int at: chart.cursorIndex >= 0 ? chart.cursorIndex : s.values.length - 1
            readonly property var value: at >= 0 ? s.values[at] : null
            readonly property bool missing: value === null || value === undefined
            readonly property bool limited: s.limit !== null && s.limit !== undefined
            readonly property bool crossed: !missing && limited && (s.below ? value < s.limit : value > s.limit)
            readonly property var ticks: {
                const [a, b] = bounds, step = chart.niceStep((b - a) * Math.max(1, 92 / plotHeight)), out = [];
                for (let q = Math.ceil(a / step) * step; q < b; q += step)
                    if (yOf(q) >= head + 3)
                        out.push(q);
                return out;
            }
            function yOf(v: real): real {
                return head + (1 - (v - bounds[0]) / (bounds[1] - bounds[0])) * plotHeight;
            }
            width: chart.width
            height: chart.cellHeight
            y: index * (chart.cellHeight + chart.cellGap)

            FleetText { id: title; size: Theme.sizeS; lineBox: 18; text: cell.s.label; color: Theme.ink3 }
            FleetText { x: title.width + 8; size: Theme.sizeS; lineBox: 18; medium: true; text: cell.missing ? "缺测" : cell.value.toFixed(cell.s.digits ?? 1) + " " + (cell.s.unit || ""); color: cell.missing ? Theme.ink3 : cell.crossed ? Theme.fault : Theme.ink1 }
            FleetText { x: chart.plotWidth - width; size: 12; lineBox: 18; visible: cell.limited; text: cell.limited ? (cell.s.below ? "下限 " : "上限 ") + cell.s.limit : ""; color: cell.limited && (cell.s.below ? cell.s.limit > cell.bounds[0] : cell.s.limit < cell.bounds[1]) ? Theme.fault : Theme.ink3 }
            Repeater {
                model: cell.ticks
                FleetText { required property real modelData; x: chart.plotWidth + 6; boxY: Math.round(cell.yOf(modelData)) - 7; size: 12; lineBox: 15; text: String(+modelData.toFixed(2)); color: Theme.ink3 }
            }
            Rectangle {
                visible: chart.cursorIndex >= 0 && !cell.missing
                width: 7.5
                height: 7.5
                radius: 3.75
                x: visible ? chart.xOf(chart.times[chart.cursorIndex]) - 3.75 : 0
                y: visible ? cell.yOf(cell.value) - 3.75 : 0
                color: Theme.surface
                border.width: 1.5
                border.color: chart.stroke(cell.s)
            }
        }
    }
    Rectangle { // 游标
        visible: chart.cursorIndex >= 0
        x: visible ? Math.round(chart.xOf(chart.times[chart.cursorIndex])) : 0
        y: 20
        z: -1
        width: 1
        height: chart.height - chart.footer - 20
        color: Theme.ink2
    }
    FleetText { visible: chart.cursorIndex < 0; size: 12; lineBox: 15; boxY: chart.height - 16; text: chart.formatTime(chart.from); color: Theme.ink3 }
    FleetText { visible: chart.cursorIndex < 0; x: chart.plotWidth - width; size: 12; lineBox: 15; boxY: chart.height - 16; text: chart.formatTime(chart.to); color: Theme.ink3 }
    FleetText {
        visible: chart.cursorIndex >= 0
        size: 12
        lineBox: 15
        boxY: chart.height - 16
        color: Theme.ink1
        text: visible ? chart.formatTime(chart.times[chart.cursorIndex]) : ""
        x: visible ? Math.max(0, Math.min(chart.width - width, chart.xOf(chart.times[chart.cursorIndex]) - width / 2)) : 0
    }
    FleetText { visible: chart.times.length === 0; anchors.horizontalCenter: parent.horizontalCenter; boxY: chart.height / 2 - 10; size: Theme.sizeS; text: "这段时间没有采样"; color: Theme.ink3 }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.CrossCursor
        onPositionChanged: mouse => {
            if (chart.times.length)
                chart.cursorMoved(chart.from + Math.max(0, Math.min(1, mouse.x / chart.plotWidth)) * (chart.to - chart.from));
        }
        onExited: chart.cursorMoved(-1)
    }
}
