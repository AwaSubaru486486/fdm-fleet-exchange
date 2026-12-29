// FleetLayout.js — 车间平面几何。三维正俯视和平面图共用这一份，两边才能逐格对位
// 对应网页原型的 js/gl/layout.js，数值逐个相同；单位是米，X 向东，Y 向上，Z 向南
.pragma library

const PX = 2.3, PZ = 1.5;            // 机位间距
const BORDER = 0.46;                 // 区台边宽
const AISLE_X = 2.2, AISLE_Z = 1.9;  // 东西、南北过道宽
const ZW = 5 * PX, ZD = 5 * PZ;      // 25 个机位占的宽、深
const FW = ZW + BORDER * 2, FD = ZD + BORDER * 2; // 区台外沿
const Y = 0.07;                      // 区台高
const MX = -0.44, RX = 0.64;         // 机器、料车相对机位中心的 X
const HALL = { x: 18.2, z: 13.4, h: 8.6 }; // 厂房半宽、半深、净高
const BED = 0.27, OBJ = 0.9;         // 热床面高、打印件最高
const MW = 0.98, MD = 0.94, MH = 1.16; // 机身
const ID = { x: 0.66, z: 0.44, h: 0.25 }; // 台面喷涂编号：中心相对机位中心、字高。平面卡片的编号落在同一点
const EX = FW + AISLE_X / 2, EZ = FD + AISLE_Z / 2; // 四区整体半宽、半深
const TOTAL_W = FW * 2 + AISLE_X, TOTAL_D = FD * 2 + AISLE_Z;
const FOV = 26;                      // 正俯视的竖直视场角，度

// 区台中心。0..3 = A B C D，A 在西北
function zone(z) {
    return { x: (z % 2 ? 1 : -1) * (FW + AISLE_X) / 2, z: (z > 1 ? 1 : -1) * (FD + AISLE_Z) / 2 };
}
// 机位中心。i = device_id − 1
function bay(i) {
    const c = zone(Math.floor(i / 25)), k = i % 25;
    return { x: c.x + (k % 5 - 2) * PX, z: c.z + (Math.floor(k / 5) - 2) * PZ };
}
function machine(i) {
    const b = bay(i);
    return { x: b.x + MX, z: b.z };
}
// 正俯视映射：作业区像素尺寸和左右遮挡 → 每米像素 ppu、地面原点的像素位置 cx cy
// 平面图直接用它排版；三维正俯视由 topDist、topZ 反推镜头，于是两者重合
function topMap(w, h, insetLeft, insetRight, z) {
    const vw = w - insetLeft - insetRight, mx = 20, my = 14, mb = 40; // 下沿多留一条给工具条和图例
    const one = z >= 0, c = one ? zone(z) : { x: 0, z: 0 }, tw = one ? FW : TOTAL_W, td = one ? FD : TOTAL_D;
    const ppu = Math.min((vw - mx * 2) / tw, (h - my - mb) / td);
    return { ppu: ppu, cx: insetLeft + vw / 2 - c.x * ppu, cy: my + (h - my - mb) / 2 - c.z * ppu, w: w, h: h };
}
// 画面正中对应的台面 z：上下留白不一样，镜头要跟着错开一点
function topZ(h, m) {
    return (h / 2 - m.cy) / m.ppu;
}
// 镜头到台面的距离
function topDist(h, ppu) {
    return h / (2 * ppu * Math.tan(FOV * Math.PI / 360));
}
