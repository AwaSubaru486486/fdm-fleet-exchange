// Native camera. Picking and rendering share pose and projection.
pragma ComponentBehavior: Bound
import QtQuick
import "DialMath.js" as Dial
import "../FleetUi/FleetLayout.js" as L

Item {
    id: rig

    // —— 版面 ——
    property real viewWidth: 1600
    property real viewHeight: 824
    property real insetLeft: 0
    property real insetRight: 0
    // —— 手感 ——
    property real damping: 0.5       // 0 跟手，1 沉
    property bool inertia: true
    property bool reducedMotion: false // 系统关了动态效果：所有运镜一步到位
    property bool autoAdvance: true  // 关掉以后由外面逐帧调 advance(秒)，测试用

    // —— 状态 ——
    property bool dialWorld: false
    property bool inAisle: false
    function dialPose(kind, ms, id=0, lift=0) {
        core.focusId=id
        core.setMode(kind)
        core.plan(kind,Dial.fit(rig,core,kind,id),ms,{arc:lift,arg:id,dial:true})
    }
    function stopMotion() {core.write(core.cam)}
    // Keep picking, interruptions and the next flight on the displayed pose.
    function driftPanorama(seconds) {
        core.cam[4]=core.goal[4]=core.pano.az+Math.sin(seconds*.05)*.05
        core.cam[5]=core.goal[5]=core.pano.el+Math.sin(seconds*.037)*.012
        core.publish()
    }
    function rotate(radians) {
        if(core.settled) {
            core.cam[4]+=radians
            core.goal[4]=core.cam[4]
            core.publish()
        }
    }
    function dialPick(x,y){return Dial.pick(core,x,y)}
    readonly property alias mode: core.mode          // pano | top | approach | focus | free
    readonly property alias focusedId: core.focusId
    readonly property alias settled: core.settled
    readonly property bool atTop: core.mode === "top" && core.topZone < 0 && core.settled // 为真时才能把画面交给平面图
    readonly property alias depthOfField: core.dof   // 0..1，乘到 depthOfFieldBlurAmount 上
    readonly property alias focusDistance: core.distance
    readonly property alias elevation: core.elevation

    signal moveStarted(string kind)
    signal moveSettled(string kind)
    signal clearing(int deviceId) // 近景走到七成：挡在前面的机器（blockers）该让开了；0 = 都回来

    // —— 运镜 ——
    function toTop(ms = 900, zone = -1): void {
        if(core.focusId)rig.clearing(0);
        core.topZone = zone;
        core.setMode("top");
        core.focusId = 0;
        core.plan("top", core.topPose(zone), ms, { arc: 0 });
    }
    function toPano(ms = 1100): void {
        if(core.focusId)rig.clearing(0);
        core.setMode("pano");
        core.focusId = 0;
        core.plan("pano", core.panoPose(), ms, {});
    }
    function approachMachine(deviceId: int, ms = 1060): void {
        if(deviceId<1 || deviceId>100)return
        core.setMode("approach")
        core.focusId=deviceId
        rig.clearing(0)
        core.plan("approach",core.approachPose(deviceId),ms,{arg:deviceId})
    }
    function focusMachine(deviceId: int, ms = 1250): void {
        if (deviceId < 1 || deviceId > 100)
            return;
        core.focusId = deviceId;
        core.setMode("focus");
        rig.clearing(0);
        core.plan("focus", core.focusPose(deviceId), ms, { arg: deviceId });
        if (!core.move)
            rig.clearing(deviceId);
    }
    // 任意机位：{x, y, z, dist, az, el, fov, dof}，给几项改几项，角度用弧度
    function fly(to: var, ms = 2000): void {
        core.fly(to, ms);
    }
    function advance(dt: real): void {
        core.advance(dt);
    }

    // —— 手动操作（像素坐标以作业区左上角为原点）——
    function grab(): void { core.grab(); core.free(); }
    function turnBy(dx: real, dy: real): void { core.turn(dx, dy); }
    function beginPan(x: real, y: real): void { core.grab(); core.panAnchor = core.ground(core.optics(core.goal), x, y); }
    function panTo(x: real, y: real): void { core.pan(x, y); }
    function zoomAt(x: real, y: real, factor: real): void { core.zoom(x, y, factor); }

    // —— 换算 ——
    // 台面（y = 0.07）上的点 ↔ 像素；pick 返回指针下的 device_id，没有就是 0
    function project(x: real, y: real, z: real): vector3d {
        const q = core.proj(core.optics(core.cam), [x, y, z]);
        return Qt.vector3d(q[0], q[1], q[2]);
    }
    function groundAt(x: real, y: real): var {
        return core.ground(core.optics(core.cam), x, y);
    }
    function pick(x: real, y: real, hidden = []): int {
        return core.pick(x, y, hidden, 0).id;
    }
    function hitTarget(x: real, y: real, hidden: var, doorAmount: real): var {
        return core.pick(x, y, hidden, doorAmount);
    }
    function blockers(deviceId: int): var {
        return core.blockers(deviceId);
    }
    function pose(): var {
        return Array.from(core.cam);
    }


    FrameAnimation {
        running: rig.autoAdvance && !core.settled
        onTriggered: core.advance(Math.min(0.6, frameTime))
    }

    onViewWidthChanged: core.reframe()
    onViewHeightChanged: core.reframe()
    onInsetLeftChanged: core.reframe()
    onInsetRightChanged: core.reframe()
    Component.onCompleted: { core.write(core.panoPose()); core.started = true; }

    QtObject {
        id: core

        readonly property real rad: Math.PI / 180
        readonly property int tx: 0
        readonly property int ty: 1
        readonly property int tz: 2
        readonly property int ld: 3
        readonly property int az: 4
        readonly property int el: 5
        readonly property int fv: 6
        readonly property int df: 7
        // 机位常数
        readonly property var pano: ({ az: 31 * rad, el: 38 * rad, fov: 25 * rad, top: 0.10, bottom: 0.035 })
        readonly property var close: ({ az: 25 * rad, el: 11.5 * rad, fov: 28 * rad, dist: 4.3, y: 0.63, dx: 0.22 })
        readonly property var limit: ({ el0: 7 * rad, el1: 87 * rad, near: 2.1, far: 64 })
        // Same hinge and full rotation as the machine and glass vertex shaders.
        readonly property real hingeX: -.452
        readonly property real hingeZ: .472
        readonly property real doorAngle: 1.92
        readonly property real outerX: hingeX+(.441-hingeX)*Math.cos(doorAngle)
        readonly property real outerZ: hingeZ+(.441-hingeX)*Math.sin(doorAngle)
        // 各量占总时长的比例：方向先到，距离和焦点后到
        readonly property var lead: [0.94, 0.94, 0.94, 1, 0.90, 0.96, 1, 1]

        property var cam: new Float64Array(8)
        property var vel: new Float64Array(8)
        property var goal: new Float64Array(8)
        property var move: null
        property bool sprung: false
        property bool settled: true
        property bool started: false
        property string mode: "pano"
        property int focusId: 0
        property int topZone: -1
        property var panAnchor: null
        property real dof: 0
        property real distance: 10
        property real elevation: 0

        // —— 小算式 ——
        function clamp(x, a = 0, b = 1) { return x < a ? a : x > b ? b : x; }
        function lerp(a, b, t) { return a + (b - a) * t; }
        function smooth(a, b, x) { const q = clamp((x - a) / (b - a)); return q * q * (3 - 2 * q); }
        function nearAngle(a, b) { const t = Math.PI * 2; return b + Math.round((a - b) / t) * t; }
        // 五次多项式：起点 p0、起点速度 v0，T 秒后停在 p1，终点速度和加速度为零
        function quint(p0, v0, p1, T, t) {
            if (t >= T)
                return p1;
            const s = t / T, a = p1 - p0 - v0 * T, b = v0 * T, s3 = s * s * s;
            return p0 + b * s + s3 * ((10 * a + 4 * b) + s * ((-15 * a - 7 * b) + s * (6 * a + 3 * b)));
        }

        // —— 光学 ——
        // 右、上、后三个轴直接由方位和仰角的正余弦写出。仰角 90 度时依然正交，所以正俯视不翻转，也没有万向锁
        function basis(a, e) {
            const ca = Math.cos(a), sa = Math.sin(a), ce = Math.cos(e), se = Math.sin(e);
            return { x: [ca, 0, -sa], y: [-se * sa, ce, -se * ca], z: [sa * ce, se, ca * ce] };
        }
        function optics(c) {
            const B = basis(c[az], c[el]), d = Math.exp(c[ld]), w = rig.viewWidth, h = rig.viewHeight;
            return { B: B, d: d, eye: [c[tx] + B.z[0] * d, c[ty] + B.z[1] * d, c[tz] + B.z[2] * d],
                     ox: (rig.insetLeft - rig.insetRight) / w, t: Math.tan(c[fv] / 2), asp: w / h, w: w, h: h };
        }
        function dot(a, b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        function proj(o, p) { // 世界坐标 → 像素 x y 和深度
            const q = [p[0] - o.eye[0], p[1] - o.eye[1], p[2] - o.eye[2]], z = -dot(q, o.B.z);
            return [(dot(q, o.B.x) / (z * o.t * o.asp) + o.ox) * 0.5 * o.w + o.w / 2, o.h / 2 - dot(q, o.B.y) / (z * o.t) * 0.5 * o.h, z];
        }
        function ray(o, x, y) {
            const u = (x / o.w * 2 - 1 - o.ox) * o.t * o.asp, v = (1 - y / o.h * 2) * o.t;
            const r = [0, 1, 2].map(i => o.B.x[i] * u + o.B.y[i] * v - o.B.z[i]), l = Math.hypot(r[0], r[1], r[2]);
            return [r[0] / l, r[1] / l, r[2] / l];
        }
        function ground(o, x, y) { // 指针下的台面点，快要看到地平线时返回 null
            const d = ray(o, x, y);
            if (d[1] > -0.02)
                return null;
            const k = ((rig.dialWorld ? 1 : L.Y) - o.eye[1]) / d[1];
            return k > 120 ? null : [o.eye[0] + d[0] * k, L.Y, o.eye[2] + d[2] * k];
        }

        // —— 三个标准机位 ——
        function topPose(zone) {
            const m = L.topMap(Math.max(rig.viewWidth,rig.insetLeft+rig.insetRight+48), Math.max(60,rig.viewHeight), rig.insetLeft, rig.insetRight, zone), c = zone < 0 ? { x: 0, z: 0 } : L.zone(zone);
            return [c.x, L.Y, L.topZ(rig.viewHeight, m), Math.log(L.topDist(rig.viewHeight, m.ppu)), 0, Math.PI / 2, L.FOV * rad, 0];
        }
        // 全景：求能装下四个区台的最近距离。先按包围框居中，再缩放，反复几次
        function panoPose() {
            const c = [0, 0.3, 0, Math.log(52), pano.az, pano.el, pano.fov, 0], pts = [], w = rig.viewWidth, h = rig.viewHeight;
            for (const x of [-L.EX - 0.1, L.EX + 0.1])
                for (const z of [-L.EZ - 0.1, L.EZ + 0.1])
                    for (const y of [0, 1.1])
                        pts.push([x, y, z]);
            const vw = Math.max(60,w-rig.insetLeft-rig.insetRight), mx = Math.max(14, vw * 0.022), mt = h * pano.top, mb = h * pano.bottom;
            for (let k = 0; k < 14; k++) {
                const o = optics(c);
                let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
                for (const p of pts) {
                    const q = proj(o, p);
                    x0 = Math.min(x0, q[0]); x1 = Math.max(x1, q[0]);
                    y0 = Math.min(y0, q[1]); y1 = Math.max(y1, q[1]);
                }
                const m = 2 * o.d * o.t / h, ex = (x0 + x1) / 2 - (rig.insetLeft + vw / 2), ey = (y0 + y1) / 2 - (mt + (h - mb - mt) / 2), gy = -ey * m / Math.sin(c[el]);
                c[tx] += o.B.x[0] * ex * m - Math.sin(c[az]) * gy;
                c[tz] += o.B.x[2] * ex * m - Math.cos(c[az]) * gy;
                c[ld] += Math.log(Math.max((x1 - x0) / (vw - mx * 2), (y1 - y0) / (h - mt - mb))) * 0.9;
            }
            return c;
        }
        // A single click keeps the reference panorama bearing and pitch.
        // Leave enough context to identify the neighbouring bays.
        function approachPose(id) {
            const m=L.machine(id-1), aspect=usableAspect()
            const distance=13.4*clamp(1.08/aspect,1,1.65)
            return [m.x+.22,L.Y+.58,m.z,Math.log(distance),pano.az,pano.el,pano.fov,0]
        }
        function usableAspect() {
            return Math.max(.25,(rig.viewWidth-rig.insetLeft-rig.insetRight)/Math.max(1,rig.viewHeight))
        }
        function focusPose(id) {
            // Leave space for the opened leaf and its grip on the left.
            // Do it before the approach, so touching the door never pans the view.
            const m=L.machine(id-1), aspect=usableAspect()
            const dx=close.dx*smooth(1.56,1.84,aspect)
            const b=basis(close.az,close.el)
            const edge=[outerX-dx,1.096-close.y,outerZ]
            const span=Math.max(.15,aspect-24/rig.viewHeight)
            const fit=dot(edge,b.z)+Math.abs(dot(edge,b.x))/(Math.tan(close.fov/2)*span)
            const d=clamp(fit,close.dist,8.6)
            return [m.x+dx,L.Y+close.y,m.z,Math.log(d),close.az,close.el,close.fov,1]
        }

        // —— 编排好的运镜 ——
        // 起点速度取当前速度，所以中途改主意不会顿一下。注视点按“偏移 ÷ 距离”插值，推近时目标匀顺地滑向中心
        function plan(kind, pose, ms, o) {
            if (rig.reducedMotion && !o.force)
                ms = 0;
            const to = Float64Array.from(pose);
            to[az] = nearAngle(cam[az], to[az]);
            if (ms <= 0) {
                write(to);
                rig.moveSettled(kind);
                return;
            }
            const T = ms / 1000, d0 = Math.exp(cam[ld]), d1 = Math.exp(to[ld]), anchor = d1 < d0 ? [to[0], to[1], to[2]] : [cam[0], cam[1], cam[2]], off = [], ov = [], oe = [];
            for (let i = 0; i < 3; i++) {
                off[i] = (cam[i] - anchor[i]) / d0;
                ov[i] = vel[i] / d0 - (cam[i] - anchor[i]) / d0 * vel[ld];
                oe[i] = (to[i] - anchor[i]) / d1;
            }
            // 路径中段略微拉远、抬高；近景之间跨区时先抬起来越过机器，再落下
            const gap = Math.hypot(cam[0] - to[0], cam[2] - to[2]), low = Math.max(d0, d1) < 9;
            const lift = o.arc ?? (low ? 0.95 * smooth(1, 17, gap) : clamp(gap / Math.max(d0, d1) * 0.32 + Math.abs(Math.log(d1 / d0)) * 0.035, 0, 0.30));
            const rise = o.dial ? lift*.5 : o.arc != null ? 0 : low ? 0.52 * smooth(1.5, 14, gap) : lift * 0.16;
            move = { kind: kind, to: to, T: T, t: 0, from: Float64Array.from(cam), v: Float64Array.from(vel), anchor: anchor, off: off, ov: ov, oe: oe, lift: lift, rise: rise, arg: o.arg, cleared: false };
            sprung = false;
            settled = false;
            rig.moveStarted(kind);
        }
        function runMove(dt) {
            const m = move, prev = Float64Array.from(cam);
            m.t += dt;
            const t = m.t, p = clamp(t / m.T);
            for (let i = 3; i < 8; i++)
                cam[i] = quint(m.from[i], m.v[i], m.to[i], m.T * lead[i], t);
            const w = 64 * Math.pow(p * (1 - p), 3), d = Math.exp(cam[ld]);
            cam[ld] += m.lift * w;
            if (m.to[el] < 1.5)
                cam[el] += m.rise * w;
            cam[df] *= 1 - w * Math.min(0.8, m.rise * 1.6);
            for (let i = 0; i < 3; i++)
                cam[i] = m.anchor[i] + d * quint(m.off[i], m.ov[i], m.oe[i], m.T * lead[i], t);
            if (cam[el] > Math.PI / 2)
                cam[el] = Math.PI / 2;
            if (dt > 0)
                for (let i = 0; i < 8; i++)
                    vel[i] = lerp(vel[i], (cam[i] - prev[i]) / dt, 0.8);
            if (m.kind === "focus" && !m.cleared && p > (rig.dialWorld ? .55 : .70)) {
                m.cleared = true;
                rig.clearing(m.arg);
            }
            if (t >= m.T) {
                if(m.kind==="top")m.to[az]=0
                write(m.to);
                rig.moveSettled(m.kind);
            } else {
                publish();
            }
        }

        // —— 手动操作：目标点加临界阻尼弹簧，角频率从 26（跟手）到 6.5（沉）——
        function runSpring(dt) {
            const w = lerp(26, 6.5, clamp(rig.damping)), e = Math.exp(-w * dt);
            let far = 0;
            for (let i = 0; i < 8; i++) {
                const x = cam[i] - goal[i], j = (vel[i] + w * x) * dt;
                vel[i] = (vel[i] - w * j) * e;
                cam[i] = goal[i] + (x + j) * e;
                far = Math.max(far, Math.abs(cam[i] - goal[i]) + Math.abs(vel[i]) * 0.05);
            }
            if (far < 2e-4)
                write(Float64Array.from(goal));
            else
                publish();
        }
        // 指针一碰就接管：从此刻的位置和速度继续，不跳
        function grab() {
            if (move) {
                move = null;
                for (let i = 0; i < 8; i++)
                    goal[i] = cam[i] + vel[i] * 0.10;
            } else if (!sprung) {
                goal = Float64Array.from(cam);
            }
            fence()
            sprung = true;
            settled = false;
        }
        function free() {
            if (rig.dialWorld || mode==="approach")focusId=0;
            if (mode !== "free" && (rig.dialWorld||mode !== "focus"))
                setMode("free");
        }
        function fence() {
            if (rig.dialWorld) {
                goal[el]=clamp(goal[el],4*rad,88*rad)
                goal[ld]=clamp(goal[ld],Math.log(2.6),Math.log(80))
                const r=Math.hypot(goal[tx],goal[tz])
                if(r>13){goal[tx]*=13/r;goal[tz]*=13/r}
                goal[ty]=clamp(goal[ty],0,8)
                return
            }
            // North and west are glazed. Keep the view on their interior side.
            goal[az] = clamp(goal[az],0,Math.PI/2);
            goal[tx] = clamp(goal[tx], -L.EX, L.EX);
            goal[tz] = clamp(goal[tz], -L.EZ, L.EZ);
            goal[el] = clamp(goal[el], limit.el0, limit.el1);
            // At shallow angles a long lens pullback shows the end of the window
            // bays. Tighten the maximum distance smoothly as the camera descends.
            const upper = maxPullback(goal[el],goal[fv])
            goal[ld] = clamp(goal[ld], Math.log(limit.near), Math.log(upper));
            goal[ty] = clamp(goal[ty], L.Y, 1.2);
            // At floor level keep the near plane above neighbouring housings.
            const d = Math.exp(goal[ld]);
            goal[el] = Math.max(goal[el],Math.asin(clamp((1.68-goal[ty])/d,0,0.97)));
        }
        property var framing: null
        function maxPullback(pitch,fov) {
            const overview=lerp(34,limit.far,smooth(9*rad,37*rad,pitch))
            const tangent=Math.tan(fov*.5), aspect=usableAspect()
            const overhead=smooth(52*rad,86*rad,pitch)
            const footprint=lerp(49,34,overhead)
            const maximum=Math.min(overview,Math.max(24,footprint/(2*tangent*Math.max(1,aspect))))
            // On a very narrow or ultrawide viewport a wheel notch must not
            // pull the camera *in* from a fitted full-hall view. Preserve the
            // available framing without relaxing the shallow-angle boundary.
            const w=rig.viewWidth-rig.insetLeft-rig.insetRight,h=rig.viewHeight
            if(!framing || framing.w!==w || framing.h!==h) {
                const p=panoPose(), t=topPose(-1)
                framing={w:w,h:h,pano:Math.exp(p[ld])*Math.tan(p[fv]/2),
                                  top:Math.exp(t[ld])*Math.tan(t[fv]/2)}
            }
            const fit=lerp(framing.pano,framing.top,overhead)/tangent
            return lerp(maximum,Math.max(maximum,fit),smooth(15*rad,37*rad,pitch))
        }
        function turn(dx, dy) {
            goal[az] -= dx * 0.0052;
            goal[el] += dy * 0.0040;
            fence();
        }
        function pan(x, y) { // 按下时抓住的地面点始终跟着指针
            const g = ground(optics(goal), x, y);
            if (!g || !panAnchor)
                return;
            goal[tx] += panAnchor[0] - g[0];
            goal[tz] += panAnchor[2] - g[2];
            const bx = goal[tx], bz = goal[tz];
            fence();
            if (bx !== goal[tx] || bz !== goal[tz])
                panAnchor = ground(optics(goal), x, y);
        }
        function zoom(x, y, f) { // 以指针下的地面点为中心
            grab();
            free();
            const g = ground(optics(goal), x, y), a = goal[ld];
            goal[ld] += Math.log(f);
            fence();
            const q = Math.exp(goal[ld] - a);
            if (g) {
                goal[tx] = g[0] + (goal[tx] - g[0]) * q;
                goal[tz] = g[2] + (goal[tz] - g[2]) * q;
            }
            goal[df] = goal[ld] < Math.log(7) && focusId ? 1 : 0;
            if (mode === "focus" && goal[ld] > Math.log(9)) {
                setMode("free");
                focusId = 0;
                rig.clearing(0);
            }
            fence();
        }
        function fly(o, ms) {
            const p = Float64Array.from(move ? move.to : cam), put = (i, v) => { if (v !== undefined && v !== null) p[i] = v; };
            put(tx, o.x); put(ty, o.y); put(tz, o.z); put(ld, o.dist ? Math.log(o.dist) : null);
            put(az, o.az); put(el, o.el); put(fv, o.fov);
            p[df] = o.dof ?? 0;
            p[az] = nearAngle(cam[az], p[az]);
            focusId = 0;
            rig.clearing(0);
            setMode("free");
            plan("fly", p, ms, { arc: 0, force: true });
        }

        // —— 每帧 ——
        function advance(dt) {
            if (move)
                runMove(dt);
            else if (sprung)
                runSpring(dt);
        }
        function setMode(m) {
            if (mode !== m)
                mode = m;
        }
        function write(p) { // 直接落到一个机位，速度清零
            cam = Float64Array.from(p);
            goal = Float64Array.from(p);
            vel = new Float64Array(8);
            move = null;
            sprung = false;
            settled = true;
            publish();
        }
        // 窗口或左右栏变了：正在运镜就改到新终点，停着就直接到位，自由视角不动
        function reframe() {
            if (!started)
                return;
            const p = rig.dialWorld && ["pano","focus","approach","tower","dialTop"].includes(mode)
                    ? Dial.fit(rig,core,mode,focusId)
                    : mode === "top" ? topPose(topZone) : mode === "pano" ? panoPose()
                    : mode === "approach" && focusId ? approachPose(focusId)
                    : mode === "focus" && focusId ? focusPose(focusId) : null;
            if (p && move) {
                const m=move
                if(p.every((v,i)=>Math.abs(v-m.to[i])<1e-7))return
                // Continuously changing insets shouldn't restart the flight.
                // The target is reached at the original deadline.
                const next=Float64Array.from(p)
                next[az]=nearAngle(cam[az],next[az])
                m.to=next
                const d1=Math.exp(next[ld])
                for(let i=0;i<3;++i)m.oe[i]=(next[i]-m.anchor[i])/d1
            } else if (p && mode !== "focus") {
                write(p);
            }
            publish();
        }
        function publish() {
            if (!rig.dialWorld && !rig.inAisle && (mode === "free" || mode === "focus")) {
                cam[az] = clamp(cam[az],0,Math.PI/2);
                cam[el] = clamp(cam[el],limit.el0,Math.PI/2);
                cam[ld] = Math.max(cam[ld],Math.log(limit.near));
            }
            if(!rig.dialWorld && !rig.inAisle && move) {
                // Keep the eye clear of the highest device in a cross-aisle
                // selection, including momentum inherited from another flight.
                const d=Math.exp(cam[ld])
                cam[el]=Math.max(cam[el],Math.asin(clamp((1.52-cam[ty])/d,0,.97)))
            }
            if(!rig.dialWorld && mode==="free" && !rig.inAisle){
                cam[tx]=clamp(cam[tx],-L.EX,L.EX); cam[tz]=clamp(cam[tz],-L.EZ,L.EZ)
                cam[el]=Math.max(cam[el],Math.asin(clamp((1.68-cam[ty])/Math.exp(cam[ld]),0,.97)))
            }
            dof = cam[df];
            distance = Math.exp(cam[ld]);
            elevation = cam[el];
        }

        // —— 点选：射线碰机器的包围盒，碰不到再看落在哪个机位的台面上 ——
        function hitBox(o, d, a, b) {
            let t0 = 0, t1 = 1e9;
            for (let i = 0; i < 3; i++) {
                const q = 1 / (d[i] || 1e-9);
                let u = (a[i] - o[i]) * q, v = (b[i] - o[i]) * q;
                if (u > v) {
                    const temp = u; u = v; v = temp;
                }
                t0 = Math.max(t0, u);
                t1 = Math.min(t1, v);
                if (t0 > t1)
                    return -1;
            }
            return t0;
        }
        function box(i) { // 机器连同右侧料车
            const p = L.machine(i);
            return [[p.x - 0.49, L.Y, p.z - 0.47], [p.x + 1.34, L.Y + 1.34, p.z + 0.47]];
        }
        // These bounds never move. A pointer sweep should not allocate two
        // arrays and two layout objects per printer on every mouse event.
        readonly property var bounds: Array.from({length:100}, (_,i)=>box(i))
        function focusedPart(o,d,amount) {
            const p=L.machine(focusId-1)
            const e=[o.eye[0]-p.x,o.eye[1]-L.Y,o.eye[2]-p.z]
            // Inverse of the moving mesh in mach.main.vert / glass.main.vert.
            // The handle projects beyond the glass, so test it separately.
            const angle=doorAngle*amount,c=Math.cos(angle),s=Math.sin(angle)
            const x=e[0]-hingeX,z=e[2]-hingeZ
            const origin=[x*c+z*s+hingeX,e[1],z*c-x*s+hingeZ]
            const dir=[d[0]*c+d[2]*s,d[1],d[2]*c-d[0]*s]
            const pad=Math.min(.025,3*2*o.t*o.d/o.h)
            let part="",depth=Infinity
            const front=hitBox(origin,dir,[-.441-pad,.194-pad,.460-pad],[.441+pad,1.096+pad,.472+pad])
            const grip=hitBox(origin,dir,[.377-pad,.54-pad,.468],[.393+pad,.74+pad,.496+pad])
            if(front>=0 || grip>=0) {
                const t=front<0?grip:grip<0?front:Math.min(front,grip)
                // Reject the far side of the door when looking through the housing.
                const body=hitBox(e,d,[-.49,0,-.47],[.49,1.16,.457])
                if(body<0 || body>=t) {part="door";depth=t}
            }
            const spool=hitBox(e,d,[.85,.29,-.39],[1.31,.42,.07])
            if(spool>=0 && spool<depth){part="spool";depth=spool}
            if(amount>.05){
                const bed=hitBox(e,d,[-.37,.24,-.36],[.37,.275,.36])
                if(bed>=0 && bed<depth){part="bed";depth=bed}
            }
            return part?{id:focusId,part:part,depth:depth}:null
        }
        function pick(x, y, hidden, amount) {
            const o = optics(cam), d = ray(o, x, y);
            const detail=mode==="focus" && focusId && o.d<=9 && !rig.dialWorld
                ? focusedPart(o,d,amount):null
            let best = detail ? detail.depth : Infinity, id = detail ? focusId : 0;
            for (let i = 0; i < 100; i++) {
                if (detail && i+1===focusId) continue;
                if (hidden.length && hidden.indexOf(i + 1) >= 0)
                    continue;
                const b = bounds[i], t = hitBox(o.eye, d, b[0], b[1]);
                if (t >= 0 && t < best) {
                    best = t;
                    id = i + 1;
                }
            }
            if (detail && id===focusId) return detail;
            const g = ground(o, x, y);
            if (g && Math.hypot(g[0] - o.eye[0], g[1] - o.eye[1], g[2] - o.eye[2]) < best)
                for (let z = 0; z < 4; z++) {
                    const c = L.zone(z), u = (g[0] - c.x) / L.PX + 2.5, v = (g[2] - c.z) / L.PZ + 2.5;
                    if (u >= 0 && u < 5 && v >= 0 && v < 5)
                        id = z * 25 + Math.floor(v) * 5 + Math.floor(u) + 1;
                }
            return {id:id,part:""};
        }
        // 近景里挡在镜头和目标之间的机器
        function blockers(id) {
            const out = [];
            if (id < 1)
                return out;
            const o = optics(focusPose(id)), m = L.machine(id - 1);
            const probe = [[-0.5, 0.1, 0.5], [0.5, 0.1, 0.5], [0.5, 1.2, 0.5], [-0.5, 1.2, 0.5], [0, 0.6, 0.5], [1.35, 0.1, 0.1], [1.35, 0.5, 0.1], [0, 1.2, 0]];
            probe.push([outerX,.194,outerZ],[outerX,1.096,outerZ])
            for (let i = 0; i < 100; i++) {
                if (i === id - 1)
                    continue;
                const b = bounds[i];
                for (const q of probe) {
                    const d = [m.x + q[0] - o.eye[0], L.Y + q[1] - o.eye[1], m.z + q[2] - o.eye[2]], l = Math.hypot(d[0], d[1], d[2]);
                    const t = hitBox(o.eye, d.map(v => v / l), b[0], b[1]);
                    if (t >= 0 && t < l - 0.05) {
                        out.push(i + 1);
                        break;
                    }
                }
            }
            return out;
        }
    }
}
