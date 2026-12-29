// node tests/client/extract_dial.mjs <local stage2-prototype directory>
// Extract only geometry, optics, contours and shader templates. There is no
// browser or JavaScript dependency in the renderer.
import fs from 'node:fs'
import {guardFragment} from './stage_shader_guards.mjs'
import path from 'node:path'
import vm from 'node:vm'
import {fileURLToPath} from 'node:url'
import {deflateSync} from 'node:zlib'
import assert from 'node:assert/strict'

if (!process.argv[2]) throw Error('Expected the local stage2-prototype folder')
const root = path.resolve(process.argv[2], 'js')
const out = fileURLToPath(new URL('../../src/client/FleetStage3D/assets/dial/', import.meta.url))
const source = name => fs.readFileSync(path.join(root, name), 'utf8').replaceAll('\r\n', '\n')
const section = (src, start, end) => {
    const a = src.indexOf(start), b = src.indexOf(end, a + start.length)
    assert(a >= 0 && b > a, 'Check source package around ' + start)
    return src.slice(a, b)
}

const js = source('ext/scenes.js')
const renderer = source('gl/renderer.js')
const context = vm.createContext({window: {FF: {}}})
const evaluate = code => vm.runInContext(code, context, {timeout: 10000})
evaluate('(() => {\n' + section(source('core.js'), 'const TAU =', 'const pad =') +
    'Object.assign(window.FF, {TAU, clamp, lerp, smooth, damp, hash1, ease})})()')
evaluate(source('gl/layout.js'))
evaluate(section(renderer, '(() => {', 'let gl, canvas, ubo') +
    section(renderer, 'const modelTable =', '/* ── 尺寸与画质') + '})();')
// Keep all 12 floats per vertex including the material, local coordinates,
// emissivity and motion data. None of them are baked into vertex colors.
const data = evaluate(section(js, '(() => {', 'let gl, cv, host') +
    'const prop = g => g;\n' + section(js, 'let gan; const gantry =', 'const init =') +
    'gantry(); return {GL, SH, TIERS, LOOK, PAL, KEYC, KEYD, seats,' +
    'meshes:{hi:machineGeo(1),lo:machineGeo(0),stone:stoneGeo(),...gan}}})()')
const {modelList, contourAt} = context.window.FF.GLR
assert.equal(modelList.length, 10)
assert.equal(Object.keys(data.SH).length, 16)
assert.equal(Object.keys(data.meshes).length, 10)
assert.equal(new Set(data.seats.map(s => s.col)).size, 100)
const tables = new Float32Array(modelList.length * 160 * 64 * 4)
for (const m of modelList) for (let r = 0; r < 64; ++r) for (let c = 0; c < 160; ++c)
    tables.set(contourAt(m, c / 160 * Math.PI * 2 + 1e-6, r / 63), ((m.k * 64 + r) * 160 + c) * 4)

fs.mkdirSync(out, {recursive: true})
function save(name, payload) {
    const dest = path.join(out, name)
    const bytes = typeof payload === 'string' ? Buffer.from(payload, 'utf8') : payload
    if (!fs.existsSync(dest) || !fs.readFileSync(dest).equals(bytes)) fs.writeFileSync(dest, bytes)
}
function compressed(name, buffers) {
    const bytes = Buffer.concat(buffers), size = Buffer.alloc(4)
    size.writeUInt32BE(bytes.length)
    save(name, Buffer.concat([size, deflateSync(bytes, {level: 9})]))
}
for (const [name, g] of Object.entries(data.meshes)) {
    assert(g.v.length && g.v.length % 12 === 0 && g.v.every(Number.isFinite))
    assert(g.x.length && g.x.length % 3 === 0 && g.x.every(i => i >= 0 && i < g.v.length / 12))
    const size = Buffer.alloc(4)
    size.writeUInt32LE(g.v.length * 4)
    compressed(name + '.mesh', [size, Buffer.from(Float32Array.from(g.v).buffer),
        Buffer.from(Uint32Array.from(g.x).buffer)])
}
compressed('contours.bin', [Buffer.from(tables.buffer)])
const {TIERS, LOOK, PAL, KEYC, KEYD, seats} = data
save('scene.json', JSON.stringify({TIERS, LOOK, PAL, KEYC, KEYD, seats, modelList}) + '\n')
const desktop = code => code.replace(/#version 300 es/, '#version 330 core')
    .replace(/precision\s+\w+\s+\w+;/g, '').replace(/\b(highp|mediump|lowp)\s+/g, '')
    .replace(/[ \t]+$/gm, '').trimEnd() + '\n'
save('frame.glsl', desktop(data.GL.frame))
for (const [name, [vs, fs]] of Object.entries(data.SH)) {
    // The native tower pair uses a station-space grid and a matching CPU
    // picker. The prototype's normalized grid shaders no longer apply.
    if (name === 'tower') continue
    save(name + '.vert', desktop(vs))
    save(name + '.frag', guardFragment(name, 'dial', desktop(fs)))
}
console.log('Dial assets ready. 10 meshes, 10 contour tables, 100 seats, 15 exported GLSL pairs and the native tower.')
