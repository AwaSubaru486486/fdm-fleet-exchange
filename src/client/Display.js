.pragma library
.import "FleetUi/Contract.js" as C

function pad(n, len) { return String(n).padStart(len || 2,"0") }
function id(n) { return pad(n,3) }
function hasBatch(b) { return !!b && !/^0+$/.test(String(b)) }
function numOrNull(v) {
    if (v === null || v === undefined || v === "" || typeof v === "boolean") return null
    const n = Number(v)
    return Number.isFinite(n) ? n : null
}
function byDeviceId(list) {
    const out = {}
    if (!list) return out
    for (let i = 0; i < list.length; ++i) {
        const row = list[i]
        const dev = numOrNull(row?.device_id)
        if (dev !== null) out[dev] = row
    }
    return out
}
function zone(n) { return Math.floor((n-1)/25) }
function place(n) { return "ABCD"[zone(n)]+" 区 "+(Math.floor((n-1)%25/5)+1)+" 排 "+((n-1)%5+1)+" 列" }
function time(t) {
    if (!+t) return "—"
    const d = new Date(+t)
    return pad(d.getHours())+":"+pad(d.getMinutes())+":"+pad(d.getSeconds())
}
function duration(sec) {
    if (sec < 0 || !Number.isFinite(sec)) return "—"
    return sec<60 ? Math.floor(sec)+" 秒" : sec<3600 ? Math.floor(sec/60)+" 分" : Math.floor(sec/3600)+" 小时 "+Math.floor(sec/60%60)+" 分"
}
function proc(t) { const s=Math.floor(+t/1000); return pad(Math.floor(s/3600))+":"+pad(Math.floor(s/60%60))+":"+pad(s%60) }
function state(d) { return d ? C.deviceStateInfo[d.device_state]?.label || "无读数" : "无读数" }
function faults(d) { return d ? C.faults(d.active_fault_mask) : [] }
function faultName(bit) { return C.faultBitInfo[bit]?.label || "未知故障" }
function faultIcon(bit) { return C.faultBitInfo[bit]?.icon || "info" }
function severity(v) { return ["提示","警告","严重"][v] || "—" }
function levelIcon(v) { return ["sev-Info","sev-Warning","sev-Critical"][v] || "info" }
function phase(v) { return ["未恢复","物理恢复","改规失效","恢复未知"][v] || "—" }
function command(v) { return ["—","注入故障","清除故障","插入任务","取消任务","切换倍速"][v] || "未知" }
function commandIcon(v) { return ["info","cmd-InjectFault","cmd-ClearFault","cmd-InsertJob","cmd-CancelJob","cmd-SetSpeedMultiplier"][v] || "info" }
function lifecycle(v) { return ["未发出","待核实","已结束","结果未知"][v] || "—" }
function archive(v) { return ["待落库","已落库","落库失败"][v] || "—" }
function exec(r) { return r.hasEvidence ? ["已受理","已执行","冲突拒绝","参数拒绝","重复请求","未知","已过期"][r.execStatus] : "未知" }
function status(d,n) { return d && d.sample_seq !== "0" ? C.fieldStatus(d.field_states, n) : 1 }
const fields = Object.values(C.TelemetryFieldIndex).sort((a,b)=>a.n-b.n)
const keys = ["hotend","bed","heaterPower","fanSpeed","feedRate","materialFlow","currentLayer","totalLayers","progress","remainingTime","remainingFilamentMg","consumedDeltaMg","jobId","deviceState","faultMask"]
function val(d,n) { return status(d,n) === 0 ? d[fields[n].prop]/fields[n].div : null }
function read(d,n,precision) {
    const st=status(d,n)
    if(st) return ["","缺测","无效","不适用"][st]
    const f=fields[n]
    if(n===9)return duration(val(d,n))
    if(n===12)return d.job_id
    return val(d,n).toFixed(precision===undefined ? f.digits : precision)+(f.unit==="%"?"":" ")+f.unit
}
function deviceRow(r,id) {
    const d={ device_id:id, sample_seq:r?.sampleSeq||"0", offline:!!r?.offline, data_stale:!!r?.dataStale,
        active_fault_mask:r?.activeFaultMask||0, unacknowledged_count:r?.unacknowledgedCount||0,
        highest_unacknowledged:r?.highestUnacknowledged||0, awaiting_first_beat:r?.connection==="PendingFirstBeat",
        device_version:r?.deviceVersion||0, global_control_version:r?.globalControlVersion||0,
        process_time_ms:r?.processMs||"0",sample_real_utc_ms:r?.sampleUtcMs||"0",recv_real_utc_ms:r?.recvUtcMs||"0",
        field_states:r?r.fieldStates:0x15555555}
    for (let j=0;j<keys.length;j++) {
        const entry = r?.[keys[j]]
        d[fields[j].prop]=entry?.valid?entry.value:(j===12?"0":0)
    }
    return d
}
function ruleName(r) {
    if(!r)return "未知规则"
    if(r.clock===1)return "心跳离线"
    let s=fields[r.field]?.label || "规则 "+r.ruleId
    return s+(r.kind===2 ? (+r.rate>0?"上升过快":"下降过快") : (r.kind===1?"持续":"")+(r.triggerBelow?"偏低":"偏高"))
}
function limit(r) {
    if(!r)return "—"
    if(r.clock===1)return "超过 5 秒"
    let f=fields[r.field]
    return (r.kind===2?"变化率 ":r.triggerBelow?"低于 ":"高于 ")+Number((+(r.kind===2?r.rate:r.threshold)/(f?.div||1)).toFixed(2))+" "+(f?.unit||"")+(r.kind===2?"/s":"")
}

function reportTime(report) {
    return numOrNull(report?.window?.to_utc_ms) ?? numOrNull(report?.generated_utc_ms)
}
function wallSeconds(processSeconds, factor) {
    return processSeconds * 100 / Math.max(100, factor || 100)
}
function calculableRefill(row) {
    return row.eta_calculable === true && numOrNull(row.eta_to_empty_process_s) !== null
}
// Keep signed int64 mg as decimal text all the way to the gram label.
function thresholdLabel(mg) {
    const text=String(mg), sign=text.startsWith("-")?"-":""
    const digits=text.slice(sign.length).padStart(4,"0")
    const fraction=digits.slice(-3).replace(/0+$/,"")
    return sign+digits.slice(0,-3)+(fraction?"."+fraction:"")+" g"
}
