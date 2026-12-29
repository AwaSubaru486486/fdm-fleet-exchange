// Extract the reference's deterministic, presentation-only machine assignments.
// No protocol data is supplied to or modified by this tool.
import fs from "node:fs"
import path from "node:path"
import {fileURLToPath} from "node:url"
const root = process.argv[2]
if (!root) throw Error("Pass the Stage-2 prototype directory")
const handlers = {}
const FF = { on(name, fn) { (handlers[name] ??= []).push(fn) },
    emit(name, ...args) { (handlers[name] ?? []).forEach(f=>f(...args)) },
    query:new URLSearchParams('still') }
const w = {FF}
for (const f of ['contract.js','backend.js'])
    new Function('window',fs.readFileSync(path.join(root,'js',f),'utf8'))(w)
const names = [...fs.readFileSync(path.join(root,'js/gl/renderer.js'),'utf8').matchAll(/\bmodel\('([^']+)'/g)].map(m=>m[1])
const machines = Array.from({length:100},(_,i)=>{
    const {model,fil}=FF.be.dev(i+1)._vis
    return [names.indexOf(model),...fil]
})
if(names.length!==10||machines.some(m=>m[0]<0||m.length!==4)) throw Error("Model mapping lost")
const a=JSON.parse(fs.readFileSync(new URL('preview.json',import.meta.url)))
const t0=(Math.floor(a.now/600000)-143)*600000
const finishes=new Array(14400).fill(0)
for(const [utc,id] of a.jobs) {
    const row=Math.floor((utc-t0)/600000)
    if(row>=0&&row<144) finishes[(id-1)*144+row]=255
}
const file=fileURLToPath(new URL('../../src/client/FleetStage3D/assets/preview.json',import.meta.url))
fs.mkdirSync(path.dirname(file),{recursive:true})
fs.writeFileSync(file, JSON.stringify({machines,raster:a.raster,finishes,hours:a.hours.map(v=>[v.t0,v.completed])})+'\n')
console.log(machines.length, new Set(machines.map(m=>m[0])).size, a.raster.length)
