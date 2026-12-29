// Usage: node tests/client/extract_hall.mjs <local Stage-2 prototype directory>
// Run from a MinGW environment on Windows. No browser, Python or re-bake required.
import assert from 'node:assert/strict'
import {execFileSync} from 'node:child_process'
import {createHash} from 'node:crypto'
import fs from 'node:fs'
import {guardFragment} from './stage_shader_guards.mjs'
import {addPerimeter,extendDiffusers,perimeterLighting,perimeterShader} from './workshop_perimeter.mjs'
import os from 'node:os'
import path from 'node:path'
import {fileURLToPath} from 'node:url'
import vm from 'node:vm'
import {crc32, deflateSync} from 'node:zlib'

assert(process.argv[2], 'A local Stage-2 prototype directory is required')
assert.equal(os.endianness(), 'LE', 'The vertex and contour streams are little endian')
const source = path.resolve(process.argv[2], 'js')
const root = fileURLToPath(new URL('../../', import.meta.url))
const out = path.join(root, 'src/client/FleetStage3D/assets/hall')
const work = path.join(root, 'build/check-hall')
fs.mkdirSync(work, {recursive: true})
const pending = new Map()
function asset(name, bytes) {
    assert.match(name, /^[A-Za-z0-9_.-]+$/)
    assert(!pending.has(name), 'Duplicate resource ' + name)
    const buffer = typeof bytes === 'string' ? Buffer.from(bytes, 'utf-8')
        : Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength)
    assert(buffer.length, 'Empty resource ' + name)
    pending.set(name, buffer)
}
function binary(name, data, count) {
    const bytes = Buffer.from(data, 'base64')
    assert.equal(bytes.length, count, name + ' size mismatch')
    asset(name, bytes)
}
const read = name => fs.readFileSync(path.join(source, name), 'utf8').replaceAll('\r\n', '\n')
const context = vm.createContext({window: {FF: {}}})
function evaluate(name, text = read(name)) {
    vm.runInContext(text, context, {filename: name, timeout: 20000})
}

// Reuse the prototype's own mesh, contour and material definitions. Expose its
// static tables without creating a canvas or starting a browser render loop.
const core = read('core.js')
const basic = core.slice(core.indexOf('const TAU ='), core.indexOf('const damp ='))
evaluate('core.js', basic + '\nObject.assign(window.FF, {TAU, clamp, lerp, smooth})')
// Continue the north and west glazing with precisely the original bay size.
// Evaluate only the in-memory copy. The geometry source and light bake stay intact.
for (const file of ['layout', 'geo', 'baked/hall', 'baked/machine', 'shaders']) {
    const name = 'gl/' + file + '.js'
    let js = read(name)
    if (file === 'geo') {
        assert(js.includes('const X4 = forBake ? 0 : 4,'))
        js = js.replace('const X4 = forBake ? 0 : 4,', 'const X4 = forBake ? 0 : 18,')
    }
    evaluate(name, js)
}
const renderer = read('gl/renderer.js')
const capture = renderer.replace(
    'for (const [n, p] of list) compile(n, P[n], p);',
    'R.programList = list;'
).replace(/\}\)\(\);\s*$/, 'submitPrograms(); Object.assign(R, {UNITS, PASS, STOCK, CURVE, sunM, modelTable, MC, MR, MAXM});\n})();')
evaluate('gl/renderer.js', capture)
const {G, L, BAKED, GLSL, GLR: R} = context.window.FF
assert.equal(R.programList.length, 34)
assert.equal(R.modelList.length, 10)
const {probe, floor} = BAKED.hall
const {chamber, foot, ao} = BAKED.machine
const meta = {
    hall: {floor: {w: floor.w, h: floor.h, sd: floor.sd, sn: floor.sn},
           probe: {n: probe.n, sd: probe.sd, sn: probe.sn}},
    machine: {chamber: {n: chamber.n, s: chamber.s}, foot: {n: foot.n, s: foot.s}},
    models: R.modelList, contourSize: [R.MC, R.MR, R.MAXM],
    programs: R.programList, units: R.UNITS, stock: R.STOCK, curve: R.CURVE,
    layout: L, materials: G.MAT, sun: R.SUN, look: R.LOOK,
    sunMatrix: {VP: [...R.sunM.VP], d: R.sunM.d, range: R.sunM.range},
    meshes: {}
}
assert.equal(R.modelTable.length, R.MC * R.MR * R.MAXM * 4)
assert(R.modelTable.every(Number.isFinite))
asset('model.bin', R.modelTable)

// Machine meshes keep their exact source order, including unused vertices.
// The separately stored unsigned-byte AO is an attribute of each vertex.
function mesh(name, g, occlusion, pick) {
    assert.equal(g.v.length, 10 * g.n)
    assert(g.v.every(Number.isFinite))
    assert(g.x.every(v => Number.isInteger(v) && v >= 0 && v < g.n))
    assert.equal(g.x.length % 3, 0)
    let vertices = g.v, indices = g.x
    if (pick) {
        // Building parts are disjoint draw lists in the original shared VBO.
        // Compact only these static parts, keeping the order of all triangles.
        const used = new Uint8Array(g.n)
        indices = []
        for (let t = 0; t < g.x.length; t += 3) {
            if (!pick(g.v[g.x[t] * 10 + 6], g.x[t] * 10)) continue
            for (let j = t; j < t + 3; ++j) {
                indices.push(g.x[j])
                used[g.x[j]] = 1
            }
        }
        const remap = new Uint32Array(g.n)
        vertices = []
        for (let i = 0; i < g.n; ++i) if (used[i]) {
            remap[i] = vertices.length / 10
            vertices.push(...g.v.slice(i * 10, i * 10 + 10))
        }
        indices = indices.map(i => remap[i])
    }
    asset(name + '.vbo', Float32Array.from(vertices))
    asset(name + '.ibo', Uint32Array.from(indices))
    if (occlusion) binary(name + '.ao', occlusion, g.n)
    meta.meshes[name] = {vertices: vertices.length / 10, indices: indices.length}
}
mesh('hi', G.machine(1), ao.hi)
mesh('lo', G.machine(0), ao.lo)
mesh('glass', G.glass())
const hall = G.hall(L), M = G.MAT
// The closed sides face -X and -Z. Keep a separate light-only mesh to
// preserve the original solar occlusion and probe enclosure, never the
// camera, depth prepass or planar reflection. No angle-dependent wall cull.
const lightOnly = (m, i) => m >= M.ceil ||
    (m === M.wall && (hall.v[i+3] < -.99 || hall.v[i+5] < -.99))
let closed = 0
for (let i=0; i<hall.v.length; i+=10) {
    const m=hall.v[i+6]
    if (m===M.wall && lightOnly(m,i)) ++closed
    // Carry the visible apron past the farthest supported frame. The
    // original floor shader shades beyond the baked footprint using probes.
    if (m===M.floor) {
        hall.v[i]=Math.sign(hall.v[i])*170
        hall.v[i+2]=Math.sign(hall.v[i+2])*170
    }
    if (m===M.wall && hall.v[i+7]===1 && hall.v[i+1]>L.HALL.h+.5)
        hall.v[i+1]=L.HALL.h+110
}
assert.equal(closed,8,'Expected two unglazed wall quads')
// The new solids follow the original hall vertices in a single indexed draw.
// Only the reflected light panel quads travel with the lights mesh.
const visibleIndices = hall.x.length
const firstVertex = hall.n
meta.perimeter = addPerimeter(hall,G,L)
const extraIndices = hall.x.length-visibleIndices
const base = meta.perimeter[0].first
const light = perimeterLighting(hall,meta.perimeter,L,R.SUN,floor)
const beforePanels=hall.x.length
extendDiffusers(hall,M,L)
const panelIndices=hall.x.length-beforePanels
mesh('hall', hall, null, (m,i) => m !== M.floor && m !== M.deck && !lightOnly(m,i))
// Correct the stored index offsets for the compacted draw list.
const offset=base-(meta.meshes.hall.indices-extraIndices)
for (const s of meta.perimeter)s.first-=offset
mesh('roof', hall, null, (m,i)=>i<firstVertex*10 && lightOnly(m,i))
// Keep only the diffuse light sources in the planar reflection. Structural
// ceiling panels and beams have no visible pass at any camera altitude.
mesh('lights', hall, null, m => m === M.skylight)
mesh('deck', hall, null, m => m === M.deck)
mesh('floor', hall, null, m => m === M.floor)
assert.equal(['hall','roof','deck','floor'].reduce((n, part) => n + meta.meshes[part].indices, 0), hall.x.length-panelIndices)

const probeBytes = probe.n.reduce((a, b) => a * b, 3 * 6)
binary('prbD.bin', probe.day, probeBytes)
binary('prbN.bin', probe.night, probeBytes)
binary('cham.bin', chamber.d, chamber.n ** 3 * 6 * 2)
binary('foot.bin', foot.d, foot.n ** 2)

// WebP is not shipped with the selected Qt kit. Decode through Windows Imaging
// Component into RGB bytes. Preserve file scanline order and avoid all display
// colour transforms. The packaged PNGs need no additional runtime codec.
const wic = String.raw`
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <vector>
#include <iostream>
#include <iterator>
using Microsoft::WRL::ComPtr;
#define CHECK(expr) do { HRESULT hr=(expr); if (FAILED(hr)) { \
    std::fprintf(stderr, "%s failed (HRESULT %08lx)\n", #expr, (unsigned long)hr); return 1; } } while(0)
static int decode()
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::vector<BYTE> webp{std::istreambuf_iterator<char>{std::cin}, {}};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    CHECK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())));
    CHECK(factory->CreateStream(&stream));
    CHECK(stream->InitializeFromMemory(webp.data(), DWORD(webp.size())));
    CHECK(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder));
    CHECK(decoder->GetFrame(0, &frame));
    CHECK(factory->CreateFormatConverter(&converter));
    CHECK(converter->Initialize(frame.Get(), GUID_WICPixelFormat24bppRGB,
        WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    UINT w, h;
    CHECK(converter->GetSize(&w, &h));
    if (!w || !h || UINT64(w)*h > 64*1024*1024) return 2;
    std::vector<BYTE> rgb(w*h*3);
    CHECK(converter->CopyPixels(nullptr, w*3, UINT(rgb.size()), rgb.data()));
    std::fwrite(&w, sizeof(w), 1, stdout);
    std::fwrite(&h, sizeof(h), 1, stdout);
    return std::fwrite(rgb.data(), 1, rgb.size(), stdout) == rgb.size() ? 0 : 3;
}
int main() {
    CHECK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    const int result = decode();
    CoUninitialize();
    return result;
}
`
const decoder = path.join(work, 'decode-webp.exe')
execFileSync('g++.exe', ['-std=c++20', '-O2', '-x', 'c++', '-', '-o', decoder, '-lwindowscodecs', '-lole32'],
             {input: wic, windowsHide: true, cwd: work})
function chunk(id, data) {
    const body = Buffer.concat([Buffer.from(id), data])
    const b = Buffer.alloc(body.length + 8)
    b.writeUInt32BE(data.length)
    body.copy(b, 4)
    b.writeUInt32BE(crc32(body), 4 + body.length)
    return b
}
function png(url,day) {
    assert(url.startsWith('data:image/webp;base64,'))
    const image = execFileSync(decoder, [], {input: Buffer.from(url.split(',')[1], 'base64'),
        maxBuffer: floor.w * floor.h * 3 + 1024, windowsHide: true, cwd: work})
    const w = image.readUInt32LE(), h = image.readUInt32LE(4)
    assert.equal(w, floor.w)
    assert.equal(h, floor.h)
    assert.equal(image.length, 8 + w * h * 3)
    const header = Buffer.alloc(13)
    header.writeUInt32BE(light.w)
    header.writeUInt32BE(light.h, 4)
    header[8] = 8
    header[9] = day ? 6 : 2
    const irradiance = light.extend(image.subarray(8),day)
    const stride = light.w * (day?4:3), scanlines = Buffer.alloc((stride + 1) * light.h)
    for (let y = 0; y < light.h; y++)
        irradiance.copy(scanlines, y * (stride + 1) + 1, y * stride, (y + 1) * stride)
    return Buffer.concat([Buffer.from('89504e470d0a1a0a','hex'), chunk('IHDR', header),
        chunk('IDAT', deflateSync(scanlines, {level: 9})), chunk('IEND', Buffer.alloc(0))])
}
asset('flD.png', png(floor.day,true))
asset('flN.png', png(floor.night,false))
meta.hall.floor.w=light.w
meta.hall.floor.h=light.h

// In both six-direction volumes, each face occupies a slice of the Y axis.
// Deriving the bounds from the texture keeps the same half-texel centres at
// the delivered resolution, and also permits future higher-resolution bakes.
function desktop(source) {
    const result = source.replace('#version 300 es', '#version 330 core')
        .replace(/precision\s+(?:lowp|mediump|highp)\s+\w+;\s*/g, '')
        .replace(/vec3 prb\(sampler3D t,vec3 u,int f\)\{[^\n]+/, `vec3 prb(sampler3D t,vec3 u,int f){
    float sy=float(textureSize(t,0).y), rows=sy/6.;
    float v=clamp(u.y*(rows-1.),0.,rows-1.)+.5+float(f)*rows;
    return textureLod(t,vec3(u.x,v/sy,u.z),0.).rgb;}`)
        .replace(/vec2 chm\(vec3 u,int f\)\{[^\n]+/, `vec2 chm(vec3 u,int f){
    vec3 dim=vec3(textureSize(uCham,0)), size=dim/vec3(1.,6.,1.);
    u.y=clamp(u.y,0.,1.);
    vec3 coord=u*(size-1.)+.5;
    coord.y+=float(f)*size.y;
    vec2 a=textureLod(uCham,coord/dim,0.).rg;
    return a*a;}`)
        .replace(/[ \t]+$/gm, '').trimEnd() + '\n'
    assert(result.startsWith('#version 330 core\n'))
    assert(!/\b(?:highp|mediump|lowp|precision)\b/.test(result))
    return result
}
for (const [name, pass] of R.programList) {
    const prefix = GLSL.frame + R.PASS[pass]
    const [v, f] = GLSL.programs[name]
    // A tube must disappear with its occluding printer in both depth and colour.
    // The web version applies HIDE to the enclosure but leaves the PTFE line floating.
    const fragment = name === 'tube' ? f.replaceAll('void main(){','void main(){HIDE ') : f
    let frag = guardFragment(name, pass, desktop(prefix + fragment))
    frag=perimeterShader(name,pass,frag,floor)
    if (name === 'glass' && pass === 'main') {
        const lid = fs.readFileSync(path.join(root,'src/client/FleetStage3D/hall_lid.glsl'),'utf8')
            .replaceAll('\r\n','\n').trimEnd()
        assert(frag.includes('void shadeStage(){HIDE ') && frag.includes('bool invalidSample('))
        frag = frag.replace('void shadeStage(){HIDE ', 'void shadeDoor(){HIDE ')
            .replace('bool invalidSample(', lid + '\n\nbool invalidSample(')
    }
    if (name === 'hall' && pass === 'main') {
        frag=frag.replace('uHall.z+5.4,vW.y','uHall.z+8.0,vW.y')
            .replace('up*up*.96','up*up*.83')
    }
    if (name === 'hall' && pass === 'refl') {
        // Reproduce the light pattern on the floor without drawing any of
        // the old roof geometry. Project through the original diffuser grid
        // (2 by 4 panes), allowing for parallax at shallow viewing angles.
        const light='if(M==35){EMIT(vec3(1.45,1.50,1.56)*uK.x+vec3(.030,.052,.105)*(1.-uK.x)*uK.z*.9);return;}'
        assert(frag.includes(light))
        frag=frag.replace(light,`if(M==35){
    vec2 size=vec2(2.,uHall.y*.4-.9);
    vec2 slope=V.xz/max(-V.y,.02), uv=vU*size;
    vec2 cell=size/vec2(2.,4.), st=uv+slope*.23;
    vec2 gap=(.5-abs(fract(st/cell)-.5))*cell-.035-abs(slope)*.06;
    vec2 aperture=size*.5-abs(uv+slope*.35-size*.5);
    vec2 aa=max(vec2(.005),fwidth(st)*.6);
    vec2 mask=smoothstep(-aa,aa,min(gap,aperture));
    vec3 light=vec3(1.45,1.50,1.56)*uK.x+vec3(.030,.052,.105)*(1.-uK.x)*uK.z*.9;
    EMIT(light*mix(.08,1.,mask.x*mask.y));return;}`)
    }
    if(name === 'final') {
        // Keep this optional stage outside the imported shader templates.
        const linework=fs.readFileSync(path.join(root,'src/client/FleetStage3D/opening.glsl'),'utf8')
        assert(frag.includes('void main(){'))
        frag=frag.replace('void main(){','void gradeScene(){')+'\n'+linework
    }
    asset(name + '.' + pass + '.vert', desktop(prefix + v))
    asset(name + '.' + pass + '.frag', frag)
    if (name === 'fog') {
        assert(frag.includes('const int N=14;'))
        asset('fog.ultra.frag', frag.replace('const int N=14;', 'const int N=24;'))
    }
    if (name === 'dof') {
        assert(frag.includes('i<44;') && frag.includes('/44.'))
        asset('dof.ultra.frag', frag.replace('i<44;', 'i<64;').replace('/44.', '/64.'))
    }
}
meta.sha256 = Object.fromEntries(Array.from(pending, ([name, data]) =>
    [name, createHash('sha256').update(data).digest('hex')]))
asset('meta.json', JSON.stringify(meta, null, 2) + '\n')
fs.mkdirSync(out, {recursive: true})
for (const [name, data] of pending) {
    const dest = path.join(out, name)
    if (!fs.existsSync(dest) || !fs.readFileSync(dest).equals(data))
        fs.writeFileSync(dest, data)
}
console.log('Hall resources:', pending.size, 'programs:', R.programList.length, 'print models:', R.modelList.length,
    'floor:', light.w + 'x' + light.h, 'probes:', probe.n.join('x'), 'AO vertices:', G.machine(1).n, G.machine(0).n)
