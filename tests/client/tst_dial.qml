// Offline camera regression. Run qmltestrunner -input tests/client/tst_dial.qml.
import QtQuick
import QtTest
import "../../src/client/FleetUi3D" as Stage
import "../../src/client/FleetUi3D/DialMath.js" as Dial

TestCase {
    name: "DialSurface"
    Stage.CameraRig {
        id: rig
        autoAdvance: false
        dialWorld: true
        viewWidth: 1600
        viewHeight: 793
        insetLeft: 248
        insetRight: 0
    }

    function test_historyCentres() {
        // All 14,400 samples, including the wrap and both sides of each
        // quadrant seam. A camera tilted towards the wall makes a depth
        // error detectable as a pick in a neighboring ten-minute interval.
        const zones=[0,1,3,2]
        for(let column=0;column<100;column++) {
            compare(Dial.device(column),zones[Math.floor(column/25)]*25+column%25+1)
            const angle=(column+.5)*Math.PI/50-Math.PI
            const c=Math.cos(angle), s=Math.sin(angle)
            const d=[-.8*c,-.6,-.8*s]
            for(let row=0;row<144;row++) {
                const v=(row+.5)/144
                const radius=1.44+.405*Math.cos(4.7*v-.9)+.0024+.0009
                const eye=[(radius+1.6)*c,2.53+v*5.2+1.2,(radius+1.6)*s]
                const hit=Dial.towerHit(eye,d,99)
                verify(hit && hit.col===column && hit.row===row,"col "+column+" row "+row)
            }
        }
    }

    function test_projectAndPick() {
        // Interior of each shoulder and very near the lower/upper seam.
        // Use actual camera rays with the side panel open and check at
        // close-up, the standard tower preset and panorama distance.
        for(const dist of [3.5,19,48]) {
            for(let col=0;col<100;col+=3) {
                const a=(col+.5)*Math.PI/50-Math.PI
                rig.fly({x:0,y:5.13,z:0,dist:dist,az:Math.PI/2-a+.18,el:.21,fov:.419},0)
                for(const row of [64,72,79]) {
                    for(const delta of [-.385,.385]) {
                        const angle=a+delta*Math.PI/50
                        const v=(row+(delta<0?.06:.94))/144
                        const t=.115/.13
                        const r=1.44+.405*Math.cos(4.7*v-.9)
                            +.0012*(1-Math.cos(.115*Math.PI*2))-.005*(1-t*t*(3-2*t))+.0009*.12
                        const point=rig.project(r*Math.cos(angle),2.53+5.2*v,r*Math.sin(angle))
                        const hit=rig.dialPick(point.x,point.y)
                        const note="dist "+dist+", col "+col+", row "+row+", edge "+delta
                        compare(hit.col,col,note)
                        compare(hit.row,row,note)
                    }
                }
            }
        }
    }

    function test_clipping() {
        compare(Dial.towerHit([0,5,4],[0,0,-1],1),null)
        compare(Dial.towerHit([0,9,0],[0,-1,0],99),null)
        compare(Dial.towerHit([0,1,4],[0,0,-1],99),null)
        compare(Dial.towerHit([0,5,4],[0,0,1],99),null)
        const radius=(1.44+.405*Math.cos(3.8))*.98
        compare(Dial.towerHit([0,9,radius],[0,-1,0],99).row,143)
    }

    function test_printerOcclusion() {
        // A low ray through any innermost printer must stop before the wall.
        for(let quadrant=0;quadrant<4;++quadrant) {
            const id=quadrant*25+1, station=Dial.station(id-1)
            rig.fly({x:0,y:2.75,z:0,dist:7,az:Math.PI/2-station.a,el:.08,fov:.419},0)
            const point=rig.project(0,2.75,0)
            compare(rig.dialPick(point.x,point.y).id,id)
        }
    }
}
