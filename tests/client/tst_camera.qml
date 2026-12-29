// Run with qmltestrunner -input tests/client/tst_camera.qml. No GL plugin needed.
import QtQuick
import QtTest
import "../../src/client/FleetUi3D" as Scene
import "../../src/client/FleetUi/FleetLayout.js" as L

TestCase {
    name: "CameraCoverage"
    Scene.CameraRig {id:rig;autoAdvance:false}

    function viewport(w,h,left,right) {
        rig.viewWidth=w
        rig.viewHeight=h
        rig.insetLeft=left
        rig.insetRight=right
    }

    function test_doors() {
        // Independent samples on the moving glass, frame and handle in the
        // renderer's untransformed printer coordinates (progress,x,y,z).
        const samples = [[0,0,.65,.47],[.2,.08,.65,.47],[.35,.08,.65,.47],
                         [.55,.2,.7,.47],[.70,.24,.81,.47],[1,.09,.58,.463],
                         [1,.385,.64,.493],[1,.438,.83,.47]]
        const sizes = [[1366,661,56,320],[1600,793,248,340],[960,453,56,320],[1280,610,248,320]]
        for (const [w,h,left,right] of sizes) {
            viewport(w,h,left,right)
            for (let id=1;id<=100;id++) {
                rig.focusMachine(id,0)
                const m=L.machine(id-1), hidden=rig.blockers(id)
                for (const [amt,x,y,z] of samples) {
                    const s=Math.sin(1.92*amt), c=Math.cos(1.92*amt)
                    const p=rig.project(m.x-.452+(x+.452)*c-(z-.472)*s,L.Y+y,
                                        m.z+.472+(x+.452)*s+(z-.472)*c)
                    const hit=rig.hitTarget(p.x,p.y,hidden,amt)
                    const detail="width "+w+", device "+id+", swing "+amt+", x "+x
                    verify(p.x>left && p.x<w-right && p.y>0 && p.y<h,detail)
                    compare(hit.part,"door",detail)
                    compare(hit.id,id,detail)
                }
            }
        }
    }

    function test_overview() {
        const sizes = [[1600,793,56,0],[1366,661,248,0],[1600,793,248,340],
                       [960,453,248,320],[2000,600,56,0],[1600,793,0,0]]
        for (const [w,h,left,right] of sizes) {
            viewport(w,h,left,right)
            for (const mode of ["pano","top"]) {
                if (mode==="pano") rig.toPano(0)
                else rig.toTop(0)
                const fitted=rig.focusDistance
                rig.zoomAt((w+left-right)/2,h/2,40)
                for (let k=0;k<180;k++) rig.advance(.017)
                verify(rig.focusDistance>=fitted-.001)
                verify(rig.focusDistance<=Math.max(64,fitted)+.001)
            }
        }
    }
}
