// node tests/client/hall_geometry.mjs
// Inspect the packaged render meshes without a GL context or prototype checkout.
import assert from 'node:assert/strict'
import {createHash} from 'node:crypto'
import {readFileSync} from 'node:fs'
import {inflateSync} from 'node:zlib'

const root = new URL('../../src/client/FleetStage3D/', import.meta.url)
const asset = name => readFileSync(new URL('assets/hall/' + name, root))
const {meshes, materials: M, layout: L, sha256, perimeter, hall} = JSON.parse(asset('meta.json'))
for (const [name, hash] of Object.entries(sha256))
    assert.equal(createHash('sha256').update(asset(name)).digest('hex'), hash, name)
const opening = readFileSync(new URL('opening.glsl', root), 'utf8').replaceAll('\r\n', '\n')
assert(asset('final.main.frag').toString().replaceAll('\r\n', '\n').endsWith(opening))
const lid = readFileSync(new URL('hall_lid.glsl', root), 'utf8').replaceAll('\r\n', '\n').trimEnd()
assert(asset('glass.main.frag').toString().replaceAll('\r\n', '\n').includes(lid))

function vertices(part, check) {
    const bytes = asset(part + '.vbo')
    assert.equal(bytes.length, meshes[part].vertices * 40)
    const data = new Float32Array(bytes.buffer, bytes.byteOffset, bytes.length / 4)
    for (let i = 0; i < data.length; i += 10)
        check(...data.subarray(i, i + 10))
}

// Both mesh LODs draw this same glass stream. Guard the normal-based split
// and the lid UV scale used for its physical (not screen-space) bevel.
let lidVertices = 0, doorVertices = 0
vertices('glass', (x,y,z,nx,ny,nz,material,hinged,u,v) => {
    if (ny > .99) {
        assert.equal(hinged,0)
        assert(Math.abs(x-(u-.5)*.886)<1e-5 && Math.abs(z-(.423-v*.535))<1e-5)
        ++lidVertices
    } else {
        assert(hinged>4.5 && ny===0 && nz===1)
        ++doorVertices
    }
})
assert.equal(lidVertices,4)
assert.equal(doorVertices,4)

const {x: west, z: north} = L.HALL
let endX = 0, endZ = 0, ceiling = 0, floorX = 0, floorZ = 0
let westWindows = 0, northWindows = 0
vertices('hall', (x,y,z,nx,ny,nz,m) => {
    assert(![M.ceil, M.skylight, M.truss].includes(m), 'Roof visible in camera mesh')
    if (m === M.wall) {
        assert(nx > -.99 && nz > -.99, 'Closed wall visible in camera mesh')
        ceiling = Math.max(ceiling, y)
        endX = Math.max(endX, x)
        endZ = Math.max(endZ, z)
    }
    if (m === M.sky) {
        if (nx > .99) ++westWindows
        if (nz > .99) ++northWindows
    }
})
vertices('floor', (x,y,z) => {
    floorX = Math.max(floorX, Math.abs(x))
    floorZ = Math.max(floorZ, Math.abs(z))
})
vertices('lights', (x,y,z,nx,ny,nz,m) => assert.equal(m, M.skylight))
assert(westWindows / 4 >= 5 + 18 && northWindows / 4 >= 7 + 18)

// The service bays must fit behind the circulation lanes and share the hall
// draw. The packed UV illumination is valid only on these appended ranges.
assert.deepEqual(perimeter.map(s => s.name), ['inbound','dispatch','staging','maintenance','filament'])
const indexBytes=asset('hall.ibo'), vertexBytes=asset('hall.vbo')
const indices=new Uint32Array(indexBytes.buffer,indexBytes.byteOffset,indexBytes.length/4)
const floats=new Float32Array(vertexBytes.buffer,vertexBytes.byteOffset,vertexBytes.length/4)
assert.equal(indices.length,meshes.hall.indices)
let next=perimeter[0].first
for (const {first,count,min,max,name} of perimeter) {
    assert.equal(first,next)
    assert(count>0 && count%3===0)
    assert(min[0]>=L.EX+1.5 || min[2]>=L.EZ+1.5,name+' inside printer lanes')
    assert.equal(min[1],0,name+' detached from ground')
    assert(max[1]<=2.4,name+' obstructs the orbit')
    for(const id of indices.subarray(first,first+count)) {
        assert(id<meshes.hall.vertices)
        const p=id*10
        for(let k=0;k<3;++k)assert(floats[p+k]>=min[k]-1e-5 && floats[p+k]<=max[k]+1e-5,name)
        assert(floats[p+7]>=8 && floats[p+7]<16)
        assert(floats[p+8]>=0 && floats[p+8]<1 && floats[p+9]>0)
    }
    next+=count
}
assert.equal(next,indices.length)
assert((next-perimeter[0].first)/3<22000,'Unexpected perimeter geometry increase')
for (const [file,channels] of [['flD.png',4],['flN.png',3]]) {
    const png=asset(file)
    const {w,h}=hall.floor
    assert.equal(png.readUInt32BE(16),w)
    assert.equal(png.readUInt32BE(20),h)
    assert.equal(png[25],channels===4?6:2)
    // The generator writes one IDAT without a predictor. A blank sun mask
    // would leave the truck and intake pallets floating in the west light.
    assert.equal(png.toString('ascii',37,41),'IDAT')
    const rgb=inflateSync(png.subarray(41,41+png.readUInt32BE(33)))
    const stride=w*channels+1
    assert.equal(rgb.length,h*stride)
    if(channels===4) {
        let blocked=0
        for(let z=752;z<h;z++)for(let x=0;x<512;++x)
            if(rgb[z*stride+x*4+4]<100)++blocked
        assert(blocked>1000 && blocked<18000,'Missing or excessive daylight occlusion')
    }
}

// Conservative envelope. Include extreme pan points, both screen edges,
// and 74 m even at low elevations where the orbit actually stops at 37 m.
// Depth below is view-space forward distance, as in StageSurface.setCamera.
const rad = Math.PI / 180
let rays = 0
for (const aspect of [1, 16/9, 21/9, 32/9])
for (const fov of [25,26,28])
for (let az = 0; az <= 90; az += 5)
for (const el of [7,9,12,16,22,28,32,37,45,55,65,80,87,90])
for (const d of [13.4,37,74]) {
    const ca = Math.cos(az*rad), sa = Math.sin(az*rad)
    const ce = Math.cos(el*rad), se = Math.sin(el*rad)
    const half = Math.tan(fov*rad/2)
    for (const x of [-L.EX, L.EX])
    for (const z of [-L.EZ, L.EZ])
    for (const y of [L.Y, 1.2])
    for (const u of [-half*aspect, 0, half*aspect])
    for (const v of [-half, 0, half]) {
        const ox=x+d*sa*ce, oy=y+d*se, oz=z+d*ca*ce
        const dx=u*ca-sa*(ce+v*se), dy=v*ce-se, dz=-u*sa-ca*(ce+v*se)
        const tw=(-west-0.3-ox)/dx, tn=(-north-0.3-oz)/dz, tf=-oy/dy
        const inside = t => t > Math.max(.05,.02*d) && t < d+60
        const wall = (t, p, a, b) => inside(t) && oy+t*dy >= 0 && oy+t*dy <= ceiling && p >= a && p <= b
        const hit = wall(tw, oz+tw*dz, -north-.3, endZ) || wall(tn, ox+tn*dx, -west-.3, endX)
                 || (inside(tf) && Math.abs(ox+tf*dx) <= floorX && Math.abs(oz+tf*dz) <= floorZ)
        if (!hit) assert.fail('Background visible at ' + JSON.stringify({aspect,fov,az,el,d,x,z,y,u,v}))
        ++rays
    }
}
console.log(`Verified ${rays} view rays, ${(westWindows+northWindows)/4} window bays, ${perimeter.length} service bays and ${Object.keys(sha256).length} packaged assets.`)
