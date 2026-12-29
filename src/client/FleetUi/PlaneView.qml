// PlaneView.qml — 平面图：100 张卡片与三维正俯视逐格对位，点区台外框后原位放大到 25 台
// 对应网页原型 js/plane.js、css/workshop.css。放大不是拉伸：每帧只改每米像素 u、展开程度 lod 和原点，卡片按米数重新排版
//
// 用法：PlaneView { model: deviceListModel; insetLeft: 248; insetRight: 0; onMachineClicked: id => select(id) }
import QtQuick
import QtQuick.Shapes
import ".." as UI
import "FleetLayout.js" as L

Item {
    id: plane

    // QAbstractListModel，100 行，第 i 行是 device_id = i + 1；角色名见 MachineCard 的 required property
    property alias model: cards.model
    readonly property alias count: cards.count
    property bool compactExit: false
    function zoneItem(i: int): Item {return zones.itemAt(i)}
    function projectedSample(device: int): string {
        const card = cards.objectAt(device - 1) as MachineCard
        return card && card.device_id === device ? String(model.get(device - 1).sample_seq) : ""
    }
    property real insetLeft: 0   // 左栏、检查器占掉的宽度，地图按剩下的地方居中
    property real insetRight: 0
    property int selectedId: 0
    property string reading: "progress"
    property bool calm: true
    property bool preview: false
    property bool exceptionsOnly: false
    property var pointedStat: null
    readonly property string filter: visible && !moving && pointedStat ? pointedStat.kind : ""
    property bool dataHandshakeReady: true
    property bool animated: Theme.animated

    readonly property alias expandedZone: view.zone // −1 = 100 台
    readonly property alias moving: view.busy
    readonly property real pixelsPerMetre: view.u
    readonly property real lod: view.lod

    signal machineClicked(int deviceId)
    signal machineHovered(int deviceId) // 0 = 移出
    signal zoneChanged(int zone)

    // 展开某一区；已在 25 台时直接横移到另一区
    function expand(z: int): void {
        if (z === view.zone || z < 0 || z > 3)
            return;
        if (enabled && visible) forceActiveFocus(Qt.OtherFocusReason);
        view.zoom(z, view.zone < 0 ? Theme.duration4 : 300);
        plane.zoneChanged(z);
    }
    function collapse(): void {
        if (view.zone < 0)
            return;
        view.zoom(-1, compactExit ? 290 : Theme.duration4);
        plane.zoneChanged(-1);
    }

    clip: true
    focus: true
    Keys.onEscapePressed: event => { event.accepted = view.zone >= 0; collapse(); }
    onWidthChanged: view.settle()
    onHeightChanged: view.settle()
    onInsetLeftChanged: view.settle()
    onInsetRightChanged: view.settle()
    Component.onCompleted: view.settle()

    Rectangle { anchors.fill: parent; color: Theme.canvas }

    QtObject {
        id: view

        property int zone: -1
        property int anchorZone: 0
        property int details: 0
        property bool busy: false
        property bool ready: false
        property real u: 1
        property real cx: 0
        property real cy: 0
        property var alpha: [1, 1, 1, 1]
        readonly property real u100: plane.width > 0 ? map(-1).ppu : 1
        readonly property real u25: plane.width > 0 ? map(0).ppu : 2
        readonly property real lod: Math.max(0, Math.min(1, (u - u100) / Math.max(1, u25 - u100)))

        // 一次放大缩小的起点
        property real u0
        property real cx0
        property real cy0
        property var alpha0

        function map(z: int): var {
            return L.topMap(Math.max(plane.width,plane.insetLeft+plane.insetRight+48), Math.max(plane.height,60), plane.insetLeft, plane.insetRight, z);
        }
        function settle(): void {
            if (busy || plane.width <= 0 || plane.height <= 54)
                return;
            const m = map(zone);
            u = m.ppu;
            cx = m.cx;
            cy = m.cy;
            ready = true;
        }
        function zoom(z: int, ms: int): void {
            sweep.stop();
            plane.pointedStat = null;
            if (z >= 0) details |= 1 << z;
            u0 = u; cx0 = cx; cy0 = cy; alpha0 = alpha.slice();
            zone = z;
            if (z >= 0)
                anchorZone = z;
            busy = true;
            if (!plane.animated) {
                finish();
                return;
            }
            const travel = z < 0 ? lod : lod < .999 ? 1-lod : 1;
            sweep.duration = Math.round(ms * Math.max(.38, Math.sqrt(travel)));
            sweep.restart();
        }
        // 镜头式缩放：倍数按比例走，所点那一区的中心在屏幕上走直线，看上去就是从原位长大
        function frame(t: real): void {
            const f = L.zone(anchorZone), m = map(zone), lerp = (a, b, q) => a + (b - a) * q;
            const smooth = (a, b, x) => { const q = Math.max(0, Math.min(1, (x - a) / (b - a))); return q * q * (3 - 2 * q); };
            const v = u0 * Math.pow(m.ppu / u0, t);
            const px = lerp(cx0 + f.x * u0, m.cx + f.x * m.ppu, t), py = lerp(cy0 + f.z * u0, m.cy + f.z * m.ppu, t);
            alpha = alpha0.map((a, i) => zone < 0 || i === zone ? (i === zone && a > 0.99 ? 1 : lerp(a, 1, smooth(0.25, 0.9, t))) : lerp(a, 0, smooth(0, 0.55, t)));
            u = v;
            cx = px - f.x * v;
            cy = py - f.z * v;
        }
        function finish(): void {
            frame(1);
            details = zone < 0 ? 0 : (1 << zone);
            busy = false;
            settle();
        }
    }
    NumberAnimation {
        id: sweep
        target: progress
        property: "t"
        from: 0
        to: 1
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.easeMove
        onFinished: view.finish()
    }
    QtObject {
        id: progress
        property real t: 0
        onTChanged: if (sweep.running) view.frame(t)
    }

    // The station plate, selection outline, title and expander all share the
    // same fractional local coordinates, including during sidebar movement.
    Repeater {
        id: zones
        model: 4
        Item {
            id: zone
            required property int index
            readonly property var centre: L.zone(index)
            readonly property real border: L.BORDER * view.u
            readonly property bool detailed: (view.details & (1 << index)) !== 0
            readonly property real gap: detailed ? 2 + 2 * view.lod : 2 * surface.scale
            readonly property bool open: view.zone >= 0
            readonly property alias surface: surface
            objectName: "zone" + index

            x: view.cx + (centre.x - L.FW / 2) * view.u
            y: view.cy + (centre.z - L.FD / 2) * view.u
            width: L.FW * view.u
            height: L.FD * view.u
            opacity: view.alpha[index]
            visible: view.ready && opacity > 0
            enabled: !view.busy && (!open || index === view.zone)
            HoverHandler {
                id: inside
                margin: 3
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            }
            readonly property bool lift: enabled && !open && (inside.hovered || bands.over)
            property real emphasis: lift ? 1 : 0
            scale: 1 + .013 * emphasis
            Behavior on emphasis {
                enabled: plane.animated
                NumberAnimation { duration: Theme.duration2; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.easeOut }
            }

            Rectangle {
                x:-4;y:-1;width:parent.width+8;height:parent.height+8
                radius: 12
                color: Theme.stationShade
                opacity: .52
                antialiasing: true
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                radius: 11
                color: Theme.deck
                border.width: 1
                border.pixelAligned: false
                border.color: Theme.mix(Theme.alpha(Theme.deckLine,.39), Theme.accent, zone.emphasis)
                antialiasing: true
                UI.GlassFilm {anchors.fill:parent;radius:11;border.width:0}
            }
            // Only the zone opening or closing needs 25 independent reflows.
            // The other boards travel as groups on the same metre grid.
            Item {
                id: surface
                anchors.fill:parent
                transformOrigin:Item.TopLeft
                scale: zone.detailed || view.u100<=0 ? 1 : view.u / view.u100
            }

            // Animate the outline in lattice coordinates. It inherits the exact
            // same transform as the cards (no scene-level overlay to drift).
            Rectangle {
                id: selection
                objectName: "zoneSelection" + zone.index
                property real column: 0
                property real row: 0
                property bool slide: false
                property int duration: Theme.duration2
                readonly property real margin: Math.min(1.5, zone.gap * .5)
                readonly property bool here: plane.selectedId > 0 && Math.floor((plane.selectedId - 1) / 25) === zone.index
                readonly property int slot: here ? (plane.selectedId - 1) % 25 : -1
                function follow(): void {
                    if (slot < 0) return
                    const c = slot % 5, r = Math.floor(slot / 5)
                    slide = plane.animated && opacity > .5
                    duration = Math.hypot(c - column, r - row) > 2.2 ? Theme.duration3 : Theme.duration2
                    column = c
                    row = r
                }
                onSlotChanged: follow()
                Component.onCompleted: follow()
                x: (L.BORDER + column * L.PX) * view.u + zone.gap - margin
                y: (L.BORDER + row * L.PZ) * view.u + zone.gap - margin
                width: L.PX * view.u - 2 * (zone.gap - margin)
                height: L.PZ * view.u - 2 * (zone.gap - margin)
                radius: Math.min((height-2*margin)*.17,4.6 + 4.4 * view.lod) + margin
                color: "transparent"
                antialiasing: true
                border.width: 2
                border.pixelAligned: false
                border.color: Theme.accent
                opacity: here ? 1 : 0
                visible: opacity > 0
                Behavior on column { enabled: selection.slide; NumberAnimation {duration: selection.duration; easing.type: Easing.OutCubic} }
                Behavior on row { enabled: selection.slide; NumberAnimation {duration: selection.duration; easing.type: Easing.OutCubic} }
                Behavior on opacity { enabled: plane.animated; NumberAnimation {duration: Theme.duration2} }
            }

            property var tally: ({ faulty: 0, offline: 0, unacked: 0, printing: 0, silent: 0 })
            readonly property real headerSize: Math.min(13 + 3 * view.lod, Math.max(8,border * .78))
            readonly property real summarySize: Math.min(Theme.sizeS, headerSize)
            readonly property real headPad: border + gap
            readonly property real remaining: width - 2 * headPad - (20 + (bar.width - 10) * bar.opacity)
            FleetText {
                id: title
                x: zone.headPad
                designSize: 16
                size: zone.headerSize
                lineBox: zone.border
                color: Theme.mix(Theme.ink2, Theme.ink1, zone.emphasis)
                text: "ABCD"[zone.index] + " 区"
                medium: true
            }
            Row {
                id: statsRow
                z: 1 // hover above the transparent, clickable expansion band
                x: Math.max(zone.headPad + 2.8 * zone.headerSize, zone.width - zone.headPad - width - 17 - (bar.width - 10) * bar.opacity)
                height: zone.border
                spacing: zone.summarySize * .75
                opacity: Math.max(0, Math.min(1, (zone.remaining - 2.8 * zone.headerSize - width) / 8 + .8))
                Behavior on opacity { enabled: plane.animated; NumberAnimation {duration: Theme.duration2} }
                Repeater {
                    model: ["Fault","Offline","Alarm","Printing"]
                    Item {
                        id: fact
                        required property string modelData
                        readonly property string kind: modelData
                        readonly property var counts: zone.tally
                        objectName: "zone" + kind + zone.index
                        width: textLabel.visualWidth
                        height: zone.border
                        visible: textLabel.text.length > 0
                        HoverHandler {
                            id: point
                            enabled: fact.visible && statsRow.opacity>.95 && !view.busy && fact.kind !== "Printing"
                            onHoveredChanged: {
                                if (hovered) plane.pointedStat = fact
                                else if (plane.pointedStat === fact) plane.pointedStat = null
                            }
                        }
                        Rectangle {
                            anchors.fill:parent;anchors.leftMargin:-3;anchors.rightMargin:-3
                            radius:4;color:textLabel.color
                            opacity:point.hovered ? .12 : 0
                            Behavior on opacity {enabled:plane.animated;NumberAnimation {duration:Theme.duration2}}
                        }
                        FleetText {
                            id: textLabel
                            designSize: 13
                            size: zone.summarySize
                            lineBox: zone.border
                            text: {
                                const c=fact.counts
                                if (c.silent === 25) return fact.kind === "Printing" ? "暂无读数" : ""
                                if (fact.kind === "Fault") return c.faulty ? c.faulty + " 故障" : ""
                                if (fact.kind === "Offline") return c.offline ? c.offline + " 离线" : ""
                                if (fact.kind === "Alarm") return c.unacked ? c.unacked + " 条未确认" : ""
                                return c.faulty || c.offline || c.unacked ? "" : c.printing + " 台在打印"
                            }
                            medium: fact.kind === "Fault" || fact.kind === "Offline"
                            color: fact.kind === "Fault" ? Theme.fault : fact.kind === "Offline" ? Theme.warn : Theme.ink3
                        }
                    }
                }
            }

            // Keep the glyph itself still. Only its two wings move on hover.
            Item {
                id: expandIcon
                objectName: "zoneExpand" + zone.index
                width: Math.min(17, zone.border + 1)
                height: width
                anchors.top: parent.top
                anchors.right: parent.right
                // Equal insets keep the moving diagonal centred on the corner.
                anchors.margins: Math.min(2, (zone.border - width) / 2)
                readonly property real reach: Math.min(1.2, width * .075) * zone.emphasis
                opacity: Math.max(0, 1 - 3 * view.lod)
                visible: opacity > 0
                Repeater {
                    model: 2
                    Shape {
                        required property int index
                        readonly property real direction: index ? -1 : 1
                        x: expandIcon.width / 2 + direction * expandIcon.reach
                        y: expandIcon.height / 2 - direction * expandIcon.reach
                        transformOrigin: Item.TopLeft
                        scale: expandIcon.width / 24
                        rotation: index ? 180 : 0
                        preferredRendererType: Shape.CurveRenderer
                        ShapePath {
                            strokeColor: Theme.mix(Theme.ink3, Theme.accent, zone.emphasis)
                            strokeWidth: 2.1
                            capStyle: ShapePath.RoundCap
                            joinStyle: ShapePath.RoundJoin
                            fillColor: "transparent"
                            PathSvg { path: "M1.5 -8H8v6.5M8 -8L1 -1" }
                        }
                    }
                }
            }
            // The pads are outside the grid. None consumes the gaps between cells.
            Item {
                id: bands
                readonly property real hit: zone.border + 3
                readonly property bool over: north.containsMouse || south.containsMouse || west.containsMouse || east.containsMouse
                anchors.fill: parent
                anchors.margins: -3
                enabled: !zone.open
                component Band: MouseArea {
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: plane.expand(zone.index)
                }
                Band { id: north; width: parent.width; height: bands.hit }
                Band { id: south; width: parent.width; height: bands.hit; anchors.bottom: parent.bottom }
                Band { id: west; width: bands.hit; height: parent.height }
                Band { id: east; width: bands.hit; height: parent.height; anchors.right: parent.right }
            }
        }
    }

    // —— 100 张卡片 ——
    Instantiator {
        id: cards
        active: zones.count === 4
        delegate: MachineCard {
            id: item
            objectName: "device" + device_id
            readonly property int zoneIndex: Math.floor(index / 25)
            readonly property Item home: zones.itemAt(zoneIndex)
            parent: home ? home.surface : null
            p: showMachine ? view.u : view.u100
            lod: showMachine ? view.lod : 0
            preview: plane.preview
            showMachine: (view.details & (1 << zoneIndex)) !== 0
            highlighted: plane.filter === "Fault" ? bad : plane.filter === "Offline" ? offline
                       : plane.filter === "Alarm" ? flagged : !plane.exceptionsOnly || bad || flagged || offline || stale || stateIcon !== ""
            animated: plane.animated
            calm: plane.calm
            mass: census.mass
            massStale: census.massStale
            selected: plane.selectedId === device_id
            dataHandshakeReady: plane.dataHandshakeReady
            reading: plane.reading
            onClicked: plane.machineClicked(device_id)
            onHoverChanged: on => plane.machineHovered(on ? device_id : 0)
            onActive_fault_maskChanged: census.ask()
            onOfflineChanged: census.ask()
            onData_staleChanged: census.ask()
            onUnacknowledged_countChanged: census.ask()
            onDevice_stateChanged: census.ask()
        }
        onObjectAdded: census.ask()
        onObjectRemoved: census.ask()
    }
    // 区级计数从卡片上数，一帧最多数一次。设备多、刷新密时可以改成由 C++ 模型直接给
    QtObject {
        id: census
        property bool mass: false
        property bool massStale: false
        function ask(): void { Qt.callLater(count); }
        function count(): void {
            const t = [0, 1, 2, 3].map(() => ({ faulty: 0, offline: 0, unacked: 0, printing: 0, silent: 0 }));
            let off = 0, old = 0;
            for (let i = 0; i < cards.count; i++) {
                const c = cards.objectAt(i) as MachineCard;
                if (!c)
                    continue;
                const q = t[Math.min(3, Math.floor(i / 25))];
                if (c.bad) q.faulty++;
                if (c.offline) { q.offline++; off++; }
                if (c.stale) old++;
                q.unacked += c.unacknowledged_count;
                if (c.device_state === 2) q.printing++;
                if (c.device_state === 0) q.silent++;
            }
            for (let z = 0; z < 4; z++) {
                const item = zones.itemAt(z);
                if (item)
                    item.tally = t[z];
            }
            mass = off > cards.count / 2;
            massStale = old > cards.count / 2;
        }
    }

    onSelectedIdChanged: {
        if (selectedId <= 0 || view.zone < 0) return
        const z = Math.floor((selectedId - 1) / 25)
        if (z !== view.zone) expand(z)
    }

    // Keep controls in the same screen position while switching zones.
    Row {
        id: bar
        readonly property bool compact: L.FW * view.u25 < 530
        x: plane.insetLeft + (plane.width - plane.insetLeft - plane.insetRight + L.FW * view.u25) / 2
           - Math.min(13, L.BORDER * view.u25) - width
        y: 14 + (plane.height - 54 - L.FD * view.u25 + L.BORDER * view.u25 - height) / 2
        height: Math.max(18, Math.min(Theme.controlS, L.BORDER * view.u25))
        spacing: 6
        opacity: Math.max(0, Math.min(1, (view.lod - .74) / .26))
        visible: opacity > 0
        enabled: view.zone >= 0 && opacity > .5

        UI.Strip {
            options: ["A", "B", "C", "D"]
            cell: bar.compact ? 22 : 26
            px: Theme.sizeS
            current: view.anchorZone
            height: bar.height
            onPicked: i => plane.expand(i)
        }
        UI.Tool {
            width: bar.compact ? 28 : 112
            height: bar.height
            glyph: "collapse"
            iconSize: 14
            px: Theme.sizeS
            text: bar.compact ? "" : "回到 100 台"
            hint: "回到 100 台"
            Accessible.description: "Esc"
            onClicked: plane.collapse()
        }
        Rectangle {
            visible: !bar.compact
            width: 36
            height: Math.min(bar.height, 22)
            y: (bar.height - height) / 2
            radius: Theme.radiusM
            color: Theme.raised
            border.width: 1
            border.color: Theme.line2
            FleetText { text: "Esc"; x: (parent.width - width) / 2; size: Theme.sizeS; lineBox: parent.height }
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: plane.collapse() }
        }
    }
}
