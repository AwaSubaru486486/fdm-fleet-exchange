// Usage: node tests/client/make_preview.mjs <approved stage2-prototype directory>
// Only the explicitly requested offline preview reads this deterministic fixture.
import fs from "node:fs"
import path from "node:path"
import {fileURLToPath} from "node:url"
const root = process.argv[2]
if (!root) throw Error("Provide the approved local reference folder")
const handlers = {}
const FF = { on(name, fn) { (handlers[name] ??= []).push(fn) },
    emit(name, ...args) { (handlers[name] ?? []).forEach(f=>f(...args)) },
    query:new URLSearchParams('still') }
const w = {FF}
for (const f of ['contract.js','backend.js'])
    new Function('window',fs.readFileSync(path.join(root,'js',f),'utf8'))(w)
const {be,K} = FF
const devices = JSON.parse(fs.readFileSync(path.join(root,'qt/preview/frame.json'),'utf8')).devices
const now=be.clock.real_utc_ms, filter={from_utc_ms: now-86400000,to_utc_ms:now}
const batchId=be.health.active_batch_id
const alarms=(await be.repo.alarms(filter)).map(a=>({
    deviceId:a.device_id, batchId:a.run_batch_id, eventId:a.event_id,
    ruleId:a.rule_id, ruleVersion:a.rule_version, severity:K.AlarmSeverity[a.severity].n,
    threshold:String(a.effective_threshold), raisedUtcMs:a.raised_utc_ms, endedUtcMs:a.ended_utc_ms,
    acknowledged:a.acknowledged, phase:K.AlarmPhase[a.phase].n, reminderCount:a.reminder_count
})).sort((a,b)=>+b.raisedUtcMs-a.raisedUtcMs)
const rules=(await be.repo.rules()).map(r=>({
    ruleId:r.rule_id, ruleVersion:r.rule_version, deviceId:r.device_id,
    field:K.TelemetryFieldIndex[r.field]?.n??-1, kind:K.AlarmRuleKind[r.kind].n,
    triggerBelow:r.trigger_below, threshold:String(r.threshold_value), durationMs:r.duration_ms,
    rate:String(r.rate_threshold_per_s), suppressionMs:r.suppression_window_ms,
    clock:K.AlarmClock[r.clock].n,severity:K.AlarmSeverity[r.severity].n
}))
const commands=(await be.repo.commands(filter)).sort((a,b)=>b.issued_utc_ms-a.issued_utc_ms).slice(0,160).map(c=>({
    batchId:c.run_batch_id,cmdId:c.request.cmd_id, deviceId:c.request.device_id, issuedUtcMs:c.issued_utc_ms,
    cmdType:K.CommandType[c.request.cmd_type].n, lifecycle:K.CommandLifecycle[c.lifecycle].n,
    execStatus:K.CommandExecStatus[c.exec_status].n,archiveStatus:K.ArchiveStatus[c.archive_status].n,
    hasEvidence:c.has_evidence,params:{jobId:c.request.params.job_id||'0', fault:K.FaultBit[c.request.params.fault]?.n||0, totalLayers:c.request.params.total_layers,layerDurationS:c.request.params.layer_duration_s,estimatedMg:c.request.params.estimated_filament_mg}
}))
const curves=devices.map(d=>{
    d.awaiting_first_beat=!!be.dev(d.device_id)._awaiting_first_beat
    const samples=be.ring(d.device_id)
    return {hot:samples.map(v=>v.hot),bed:samples.map(v=>v.bed),utc:samples[0]?.utc??now}
})
const hours = be.series.hourly()
const raster = be.series.raster()
const summary=await be.repo.statistics(filter)
const stats={completedJobs:summary.completed_jobs,canceledJobs:summary.canceled_jobs,
    consumedMg:summary.consumed_mg,printingMs:summary.printing_ms,observedMs:summary.observed_ms,
    faultEvents:summary.fault_events, topFaults:summary.top_faults.map(x=>({fault:K.FaultBit[x.fault].n,count:x.event_count}))}
const series=[]
for(let n=1;n<=100;++n){
    const hour=now-3600000
    const rows=(await be.repo.history({...filter,device_id:n,to_utc_ms:hour-1,_max_rows:150})).concat(
        await be.repo.history({...filter,device_id:n,from_utc_ms:hour,_max_rows:[7,18,33,37,72].includes(n)?1050:115}))
    series.push(rows.map(({sample:s,run_batch_id:batch})=>[+s.sample_real_utc_ms,s.sample_seq,
        s.hotend_temperature_centi_c,s.bed_temperature_centi_c,s.heater_power_centi_pct,
        s.fan_speed_centi_pct,s.feed_rate_centi_mm_s,s.material_flow_mg_per_min,s.progress_centi_pct,
        s.filament_remaining_mg,s.field_states.bits,s.fault_mask,K.DeviceState[s.device_state].n,batch]))
}
const jobs=[]
for(const t of await be.repo.tasks(filter)){
    if(t.state!=='Completed')continue
    const j=be.series.jobInfo(t.run_batch_id,t.job_id)
    if(!j)continue
    const x=be._test.gather({device_id:t.device_id,filter_batch:true,run_batch_id:t.run_batch_id,from_utc_ms:+j.inserted_utc_ms,to_utc_ms:+t.ended_utc_ms})
    jobs.push([+t.ended_utc_ms,t.device_id,j.total_layers*j.layer_duration_s/60,j.estimated_filament_mg/1000,x.mg/1000])
}
jobs.sort((a,b)=>a[0]-b[0])
// Keep only synthetic frame bytes for the protocol inspector, never a network capture.
const wireJs=fs.readFileSync(path.join(root,'js/ext/wire.js'),'utf8')
FF.fmt={clock:s=>new Date(s*1000).toISOString()}
FF.rng=seed=>()=>((seed=Math.imul(1664525,seed)+1013904223>>>0)/4294967296)
new Function('window',wireJs.split('/* —— 画面 —— */')[0]+
    'FF.frameExamples={fill,log,build,MSG};})();')(w)
const {fill,log,build,MSG}=FF.frameExamples
await fill(now-12000,now)
const frames=log.map(f=>{
    const frame=build(f)
    return {stamp:f.t,channel:f.role,type:MSG[f.type][1],direction:f.dir,gen:f.gen,seq:f.seq,
            length:frame.bytes.length,bytes:Array.from(frame.bytes.slice(0,108)),crc:Array.from(frame.bytes.slice(-4))}
})
const breakdown=[{},...[0,1,2,3].map(zone=>({zone})),...devices.map(d=>({device_id:d.device_id}))]
const periods=breakdown.map(s=>be.series.hourly(24,s).map(h=>
    [h.completed,h.canceled,h.consumed_mg,h.faults,h.printing_ms,h.observed_ms,h.fault_by]))
const useRates=devices.map(d=>{
    const get=n=>be._test.gather({device_id:d.device_id,from_utc_ms:now-n*3600000,to_utc_ms:now})
    const a=get(1),b=get(3)
    return [a.mg,a.printing,b.printing,b.observed]
})
const view={frames,periods,series,jobs,useRates,devices,alarms,commands,curves,rules,stats,hours,now,batchId,raster:Array.from(raster)}
const dest=fileURLToPath(new URL("./preview.json", import.meta.url))
fs.writeFileSync(dest, JSON.stringify(view)+"\n")
console.log("preview", devices.length,alarms.length,rules.length,commands.length,view.raster.length, Object.keys(raster).slice(0,6))
