// CameraInput.qml — 盖在原生场景 上的一层，把鼠标动作翻译给 CameraRig
//   左键拖 = 转    右键、中键、Shift + 左键拖 = 平移（抓住的地面点跟着指针）    滚轮 = 以指针为中心推拉
//   位移不到 4 像素算点击，320 毫秒内两次算双击；松手后按最后几帧的速度滑行一小段
import QtQuick

MouseArea {
    id: input

    required property CameraRig rig
    property int hoveredId: 0
    property real doorAmount: 0
    property int pressedDoor: 0
    property var tower: null
    function resolve(x,y) {
        if(!rig.dialWorld)return rig.hitTarget(x,y,hidden,doorAmount).id
        const result=rig.dialPick(x,y)
        tower=result.col>=0?result:null
        return result.id
    }
    signal towerClicked(bool twice)
    signal partClicked(int deviceId, string part)
    signal manipulating()
    property var hidden: [] // 已经让开的机器，点不到

    signal machineClicked(int deviceId) // 0 = 点在空处
    signal machineDoubleClicked(int deviceId)

    property real travelled: 0
    property point last
    property bool turning: false
    property var track: []
    property real lastTap: 0
    property int lastId: -1
    property point lastTapPosition
    function overPanel(x) { return x<rig.insetLeft || x>=width-rig.insetRight }

    hoverEnabled: true
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    cursorShape: pressed && travelled >= 4 ? Qt.ClosedHandCursor : hoveredId > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor

    onPressed: mouse => {
        if(overPanel(mouse.x)){mouse.accepted=false;return}
        travelled = 0;
        track = [];
        last = Qt.point(mouse.x, mouse.y);
        turning = mouse.button === Qt.LeftButton && !(mouse.modifiers & Qt.ShiftModifier);
        pressedDoor = 0;
        // The door can be moving under the cursor between press and release.
        if (turning && !rig.dialWorld && rig.mode === "focus" &&
            rig.hitTarget(mouse.x,mouse.y,hidden,doorAmount).part === "door")
            pressedDoor = rig.focusedId;
        if (!turning)
            rig.beginPan(mouse.x, mouse.y);
    }
    onPositionChanged: mouse => {
        if (!pressed) {
            if(overPanel(mouse.x)){hoveredId=0;tower=null;return}
            hoveredId = resolve(mouse.x,mouse.y);
            return;
        }
        const dx = mouse.x - last.x, dy = mouse.y - last.y, step = Math.hypot(dx, dy);
        travelled += step;
        last = Qt.point(mouse.x, mouse.y);
        if (travelled < 4)
            return;
        if (travelled - step < 4) { // 刚越过阈值：从这一刻接管镜头
            pressedDoor = 0;
            lastTap = 0;
            manipulating();
            rig.grab();
            hoveredId = 0;
        }
        track.push([Date.now(), dx, dy]);
        if (track.length > 6)
            track.shift();
        if (turning)
            rig.turnBy(dx, dy);
        else
            rig.panTo(mouse.x, mouse.y);
    }
    onReleased: mouse => {
        const now = Date.now();
        if (travelled < 4) {
            if (mouse.button !== Qt.LeftButton || !turning || overPanel(mouse.x))
                return;
            const hit = rig.dialWorld ? null : rig.hitTarget(mouse.x,mouse.y,hidden,doorAmount)
            const door = pressedDoor > 0 && pressedDoor === rig.focusedId
            pressedDoor = 0
            if (hit && (door || hit.part)) {
                lastTap = 0
                lastId = -1
                partClicked(rig.focusedId,door ? "door" : hit.part)
                return
            }
            // The first click already starts moving the camera and inspector.
            // Resolve a double click against the original target, not a neighbour
            // that may have crossed under the pointer during the second click.
            const twice=now-lastTap<320 && Math.hypot(mouse.x-lastTapPosition.x,mouse.y-lastTapPosition.y)<6
            const id=twice && lastId>0?lastId:hit?hit.id:resolve(mouse.x,mouse.y)
            lastId=id;lastTapPosition=Qt.point(mouse.x,mouse.y)
            lastTap = twice ? 0 : now;
            if (rig.dialWorld && tower) towerClicked(twice);
            else if (twice && id > 0)
                machineDoubleClicked(id);
            else
                machineClicked(id);
            return;
        }
        if (!rig.inertia || track.length < 3 || now - track[track.length - 1][0] >= 60)
            return;
        // 把最后几帧的速度折成一小段继续走的位移，越沉滑得越远
        const span = Math.max(8, track[track.length - 1][0] - track[0][0]), k = 60 + 130 * Math.max(0, Math.min(1, rig.damping));
        const vx = track.reduce((s, q) => s + q[1], 0) / span, vy = track.reduce((s, q) => s + q[2], 0) / span;
        if (turning)
            rig.turnBy(vx * k, vy * k);
        else
            rig.panTo(mouse.x + vx * k, mouse.y + vy * k);
    }
    onCanceled: {pressedDoor=0;lastTap=0;track=[]}
    onExited: {hoveredId=0;tower=null}
    // angleDelta 一格是 120，浏览器里一格是 100 像素
    onWheel: wheel => {
        wheel.accepted=true
        if(overPanel(wheel.x))return
        const step=wheel.pixelDelta.y!==0 ? wheel.pixelDelta.y : wheel.angleDelta.y/1.2
        if(!step)return
        manipulating()
        rig.zoomAt(wheel.x,wheel.y,Math.exp(Math.max(-240, Math.min(240,-step))*.0013))
    }
}
