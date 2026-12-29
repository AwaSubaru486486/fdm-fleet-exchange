/*
 * Mock fleet that speaks the K10 contract (console_contracts.h / models.h / types.h).
 * Field names and enum values mirror the C++ structs so the views can be rewired to
 * IConsoleController + IDataReadRepository without renaming anything.
 * Nothing here talks to a network. Everything is deterministic enough for a 3-minute demo.
 */
(function () {
  "use strict";

  // ---- enums (types.h / console_contracts.h) ----
  const FAULTS = [
    { bit: 1,  key: "HotendOverTemperature", zh: "喷头超温", remote: true },
    { bit: 2,  key: "BedOverTemperature",    zh: "热床超温", remote: false },
    { bit: 4,  key: "NozzleClog",            zh: "堵料",     remote: false },
    { bit: 8,  key: "FilamentRunout",        zh: "断料",     remote: true },
    { bit: 16, key: "HeaterFailure",         zh: "加热失效", remote: true },
    { bit: 32, key: "MotorStall",            zh: "电机堵转", remote: true },
  ];
  const STATE_ZH = { Offline: "离线", Idle: "待机", Printing: "打印中", Paused: "暂停", Fault: "故障", Stopping: "停止中" };
  const SEV_ZH = { Info: "提示", Warning: "警告", Critical: "严重" };
  const SEV_RANK = { Info: 0, Warning: 1, Critical: 2 };
  const PHASE_ZH = {
    Active: "活动中", RecoveredPhysical: "物理恢复",
    InvalidatedByRuleChange: "改规失效", BatchEndedRecoveryUnknown: "批次结束·恢复未知",
  };
  const LIFE_ZH = { NotSent: "未发送", SentPending: "已发待核", Concluded: "已结", UnknownStopped: "结果未知·已终止" };
  const EXEC_ZH = {
    Accepted: "已受理", Executed: "已执行", RejectedConflict: "拒绝·冲突", RejectedInvalid: "拒绝·无效",
    DuplicateReplay: "重复回放", Unknown: "未知", Expired: "证据过期",
  };
  const ARCH_ZH = { Pending: "待写", Committed: "已提交", Failed: "写失败" };
  const SIM_ZH = { Stopped: "已停止", RunningVerified: "运行·已核验", LinkLostUnverified: "断链·待核实", CrashedExited: "已崩溃退出" };
  const CMD_ZH = { InjectFault: "注入故障", ClearFault: "解除故障", InsertJob: "插单", CancelJob: "取消任务", SetSpeedMultiplier: "全场倍速" };
  const SCOPE_ZH = { SingleDevice: "单机", Task: "任务", Fleet: "全场" };

  const OFFLINE_MS = 5000;       // real seconds, never scaled by 10x
  const STALE_MS = 2500;         // > two report periods without a fresh sample
  const STEP_MS = 500;           // process_sample_interval_ms
  const AMBIENT = 2500;

  // ---- deterministic PRNG so the demo looks the same every time ----
  let seed = 37;
  const rnd = () => ((seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296);
  const between = (a, b) => a + (b - a) * rnd();
  const pick = (arr) => arr[Math.floor(rnd() * arr.length)];
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

  const S = {
    now: Date.now() - 240000,
    procMs: 6 * 3600 * 1000 + 12 * 60 * 1000,
    speed: 100,
    globalVer: 3,
    batchSeq: 8,
    ctrlGen: 1,
    devices: [],
    alarms: [],
    commands: [],
    tasks: [],
    rules: [],
    receipts: [],
    buckets: {},     // batch -> [{label, consumed_mg}]
    acc: {},         // batch -> device -> {printing_ms, observed_ms}
    health: null,
    flags: { dropNextAck: false, failQueries: false },
    nextEvent: 9001, nextCmd: 1001, nextJob: 50001, nextReq: 1,
    listeners: new Set(),
    transient: null, // "booting" | "recovering" | "saving"
  };
  const batchName = (n) => "B-" + String(n).padStart(4, "0");
  S.batch = batchName(S.batchSeq);
  S.prevBatch = batchName(S.batchSeq - 1);

  // ---- fleet from config/default_fleet.example.json (100 x FDM-Pro-250) ----
  for (let i = 1; i <= 100; i++) {
    const z = Math.floor((i - 1) / 25);
    const k = (i - 1) % 25;
    S.devices.push({
      id: i,
      name: "Printer " + String(i).padStart(3, "0"),
      short: String(i).padStart(3, "0"),
      model: "FDM-Pro-250",
      zone: "ABCD"[z], col: k % 5, row: Math.floor(k / 5),
      st: "Idle", fault: 0, job: null, idleUntil: 0,
      hot: AMBIENT, bed: AMBIENT, power: 0, fan: 0, feed: 0, flow: 0,
      fil: 2000000, delta: 0, layerFrac: 0,
      seq: 0, devVer: 1,
      seenBeat: true, lastBeat: 0, lastSample: 0, bootAt: 0,
      silentBeat: false, silentData: false, pinned: null,
      missing: {},
      cond: {},          // rule key -> condition start (process ms)
      prevHot: AMBIENT,
      hist: [],
      vis: null,
      noSchedule: i >= 95,
    });
  }
  const dev = (id) => S.devices[id - 1];

  // ---- rules (AlarmRule). device_id 0 = fleet default ----
  const baseRules = [
    { rule_id: 1, name: "喷头超温", field: "HotendTemperature", kind: "Sustained", trigger_below: false, threshold_value: 26500, duration_ms: 3000, rate_threshold_per_s: 0, suppression_window_ms: 30000, clock: "Process", severity: "Critical", unit: "centiC" },
    { rule_id: 2, name: "热床超温", field: "BedTemperature", kind: "Sustained", trigger_below: false, threshold_value: 11500, duration_ms: 3000, rate_threshold_per_s: 0, suppression_window_ms: 30000, clock: "Process", severity: "Warning", unit: "centiC" },
    { rule_id: 3, name: "喷头升温过快", field: "HotendTemperature", kind: "RateOfChange", trigger_below: false, threshold_value: 0, duration_ms: 0, rate_threshold_per_s: 1500, suppression_window_ms: 30000, clock: "Process", severity: "Warning", unit: "centiC" },
    { rule_id: 4, name: "低料补料", field: "RemainingFilament", kind: "OverLimit", trigger_below: true, threshold_value: 500000, duration_ms: 0, rate_threshold_per_s: 0, suppression_window_ms: 300000, clock: "Process", severity: "Info", unit: "mg" },
    { rule_id: 5, name: "设备故障位", field: "FaultMask", kind: "OverLimit", trigger_below: false, threshold_value: 0, duration_ms: 0, rate_threshold_per_s: 0, suppression_window_ms: 60000, clock: "Real", severity: "Critical", unit: "mask" },
  ];
  baseRules.forEach((r) => S.rules.push(Object.assign({ rule_version: 1, device_id: 0 }, r)));
  // a single-device override, keyed (base_rule_id, device_id)
  S.rules.push(Object.assign({}, baseRules[0], { rule_version: 2, device_id: 37, threshold_value: 26000 }));

  function ruleFor(baseId, deviceId) {
    let best = null;
    for (const r of S.rules) {
      if (r.rule_id !== baseId) continue;
      if (r.device_id === deviceId) return r;
      if (r.device_id === 0) best = r;
    }
    return best;
  }

  // ---- helpers ----
  const emit = (type, payload) => S.listeners.forEach((fn) => fn(type, payload));
  const later = (ms, fn) => setTimeout(fn, ms);

  function accFor(batch, id) {
    S.acc[batch] = S.acc[batch] || {};
    return (S.acc[batch][id] = S.acc[batch][id] || { printing_ms: 0, observed_ms: 0 });
  }

  function bucketAdd(mg) {
    const hourIdx = Math.floor(S.procMs / 3600000);
    const arr = (S.buckets[S.batch] = S.buckets[S.batch] || []);
    let b = arr[arr.length - 1];
    if (!b || b.hour !== hourIdx) {
      b = { hour: hourIdx, label: String(hourIdx % 24).padStart(2, "0") + ":00", consumed_mg: 0 };
      arr.push(b);
    }
    b.consumed_mg += mg;
  }

  function startJob(d, params) {
    const layers = params ? params.total_layers : Math.round(between(60, 180));
    const layerS = params ? params.layer_duration_s : Math.round(between(10, 60));
    const est = params ? params.estimated_filament_mg : Math.round(between(200000, 500000));
    d.job = {
      job_id: params && params.job_id ? params.job_id : S.nextJob++,
      total_layers: layers, layer_duration_s: layerS, estimated_filament_mg: est,
      layer: params && params.layer ? params.layer : 0, elapsed: 0,
      hotTarget: Math.round(between(21000, 24000)), bedTarget: Math.round(between(6000, 9500)),
      fanTarget: Math.round(between(6000, 10000)), feedTarget: Math.round(between(3000, 8000)),
    };
    d.st = "Printing";
  }

  function endJob(d, state, cmdId) {
    if (!d.job) return;
    S.tasks.push({
      run_batch_id: S.batch, device_id: d.id, job_id: String(d.job.job_id), sample_seq: String(d.seq),
      cmd_id: cmdId ? String(cmdId) : "0", ended_utc_ms: S.now, process_ms: S.procMs, state,
    });
    d.job = null;
    d.st = d.fault ? "Fault" : "Idle";
    d.idleUntil = S.procMs + between(20000, 120000);
  }

  // ---- physics: one process step for one device ----
  function physics(d, dt) {
    const s = dt / 1000;
    const j = d.job;
    if (d.pinned) d.st = d.pinned;
    const printing = d.st === "Printing" && !d.fault;
    let hotT = AMBIENT, bedT = AMBIENT, rate = 300;
    if (j && (printing || d.st === "Paused" || d.st === "Stopping" || d.fault)) { hotT = j.hotTarget; bedT = j.bedTarget; }
    if (d.st === "Stopping") { hotT = AMBIENT + 2000; }
    if (d.fault & 1) { hotT = 28600; rate = 320; }
    if (d.fault & 16) { hotT = AMBIENT; rate = 160; }
    const step = (cur, tgt, r) => (Math.abs(tgt - cur) <= r * s ? tgt : cur + Math.sign(tgt - cur) * r * s);
    d.prevHot = d.hot;
    d.hot = step(d.hot, hotT, rate);
    d.bed = step(d.bed, bedT, 120);
    const heating = hotT > d.hot + 200;
    d.power = d.fault & 16 ? 0 : heating ? 10000 : j && hotT > AMBIENT ? Math.round(between(3600, 5600)) : 0;
    d.fan = printing ? j.fanTarget : 0;
    const motionDead = (d.fault & 8) || (d.fault & 32);
    d.feed = printing && !motionDead ? j.feedTarget + Math.round(between(-300, 300)) : 0;
    d.delta = 0;
    if (printing && !motionDead) {
      const totalS = j.total_layers * j.layer_duration_s;
      d.flow = Math.round(j.estimated_filament_mg / (totalS / 60));
      const used = Math.round((d.flow * s) / 60);
      d.fil = Math.max(0, d.fil - used);
      d.delta = used;
      bucketAdd(used);
      if (d.fil === 0) d.fault |= 8;
      j.elapsed += s;
      if (j.elapsed >= j.layer_duration_s) { j.elapsed = 0; j.layer += 1; }
      if (j.layer >= j.total_layers) endJob(d, "Completed");
    } else {
      d.flow = 0;
    }
    if (d.fault && d.st !== "Fault") d.st = "Fault";
    if (!d.fault && d.st === "Fault") d.st = d.job ? "Printing" : "Idle";
    if (!d.job && !d.fault && d.st === "Idle" && !d.noSchedule && !d.pinned && S.procMs > d.idleUntil && d.fil > 260000) startJob(d);
  }

  // ---- sample -> TelemetrySample with per-field FieldStatus ----
  function makeSample(d) {
    const fs = {};
    const set = (k, v) => (fs[k] = d.missing[k] || v);
    ["HotendTemperature", "BedTemperature", "HeaterPower", "FanSpeedCentiPct", "FeedRate", "MaterialFlow",
     "RemainingFilament", "ConsumedDelta", "DeviceState", "FaultMask"].forEach((k) => set(k, "Valid"));
    const jobNA = d.job ? "Valid" : "NotApplicable";
    ["JobId", "CurrentLayer", "TotalLayers", "Progress", "RemainingTime"].forEach((k) => set(k, jobNA));
    const j = d.job;
    const noise = () => Math.round(between(-150, 150));
    return {
      device_id: d.id, sample_seq: String(d.seq), sample_real_utc_ms: S.now, recv_real_utc_ms: S.now + 3,
      process_time_ms: S.procMs, global_control_version: S.globalVer, device_version: d.devVer,
      field_states: fs,
      job_id: j ? String(j.job_id) : "0",
      device_state: d.st, fault_mask: d.fault,
      hotend_temperature_centi_c: Math.round(d.hot + (d.hot > AMBIENT + 500 ? noise() : 0)),
      bed_temperature_centi_c: Math.round(d.bed + (d.bed > AMBIENT + 500 ? noise() / 2 : 0)),
      heater_power_centi_pct: d.power, fan_speed_centi_pct: d.fan,
      feed_rate_centi_mm_s: d.feed, material_flow_mg_per_min: d.flow,
      current_layer: j ? j.layer : 0, total_layers: j ? j.total_layers : 0,
      progress_centi_pct: j ? Math.round((j.layer / j.total_layers) * 10000) : 0,
      remaining_time_s: j ? Math.round((j.total_layers - j.layer) * j.layer_duration_s - j.elapsed) : 0,
      filament_remaining_mg: Math.round(d.fil), filament_consumed_delta_mg: d.delta,
    };
  }

  // ---- alarm engine (03 semantics, simplified for the prototype) ----
  function fieldValue(sample, field) {
    switch (field) {
      case "HotendTemperature": return sample.hotend_temperature_centi_c;
      case "BedTemperature": return sample.bed_temperature_centi_c;
      case "RemainingFilament": return sample.filament_remaining_mg;
      case "FaultMask": return sample.fault_mask;
      default: return null;
    }
  }

  function lastAnchor(deviceId, ruleId) {
    let a = null;
    for (const e of S.alarms) {
      if (e.run_batch_id === S.batch && e.device_id === deviceId && e.rule_id === ruleId && e.has_remind_anchor) {
        const t = e.clock === "Process" ? e.last_reminded_process_ms : e.last_reminded_real_utc_ms;
        if (a === null || t > a) a = t;
      }
    }
    return a;
  }

  function openEvent(d, rule, value) {
    const anchor = lastAnchor(d.id, rule.rule_id);
    const t = rule.clock === "Process" ? S.procMs : S.now;
    const remind = anchor === null || t >= anchor + rule.suppression_window_ms; // half-open [t, t+W)
    const ev = {
      run_batch_id: S.batch, event_id: String(S.nextEvent++), device_id: d.id,
      rule_id: rule.rule_id, rule_version: rule.rule_version, rule_name: rule.name, rule_scope: rule.device_id ? "单机覆盖" : "全场默认",
      severity: rule.severity, effective_threshold: rule.kind === "RateOfChange" ? rule.rate_threshold_per_s : rule.threshold_value,
      kind: rule.kind, unit: rule.unit, observed: value,
      raised_utc_ms: S.now, raised_process_ms: S.procMs, ended_utc_ms: 0,
      phase: "Active", acknowledged: false, acked_utc_ms: 0,
      reminder_count: remind ? 1 : 0, suppressed: !remind,
      clock: rule.clock, has_remind_anchor: remind,
      last_reminded_process_ms: remind && rule.clock === "Process" ? S.procMs : 0,
      last_reminded_real_utc_ms: remind && rule.clock === "Real" ? S.now : 0,
      archive_status: S.health.storage_degraded ? "Failed" : "Committed",
      fault_label: rule.rule_id === 5 ? faultNames(value & 56)[0] : rule.rule_id <= 2 ? rule.name : null,
    };
    S.alarms.unshift(ev);
    emit("alarm", ev);
    return ev;
  }

  function activeEvent(d, ruleId) {
    return S.alarms.find((e) => e.run_batch_id === S.batch && e.device_id === d.id && e.rule_id === ruleId && e.phase === "Active");
  }

  function evaluate(d, sample) {
    for (let base = 1; base <= 5; base++) {
      const rule = ruleFor(base, d.id);
      if (!rule) continue;
      const key = base;
      if (sample.field_states[rule.field] && sample.field_states[rule.field] !== "Valid") { d.cond[key] = null; continue; }
      let hit = false;
      const v = fieldValue(sample, rule.field);
      if (rule.kind === "Sustained") {
        const over = rule.trigger_below ? v < rule.threshold_value : v > rule.threshold_value;
        if (over) { if (d.cond[key] == null) d.cond[key] = S.procMs; hit = S.procMs - d.cond[key] >= rule.duration_ms; }
        else d.cond[key] = null;
      } else if (rule.kind === "RateOfChange") {
        const r = ((d.hot - d.prevHot) / STEP_MS) * 1000;
        hit = r > rule.rate_threshold_per_s;
      } else if (rule.field === "FaultMask") {
        hit = (v & (8 | 16 | 32)) !== 0;
      } else {
        hit = rule.trigger_below ? v < rule.threshold_value : v > rule.threshold_value;
      }
      const ev = activeEvent(d, base);
      if (hit && !ev) openEvent(d, rule, v);
      if (!hit && ev && rule.kind !== "RateOfChange") { ev.phase = "RecoveredPhysical"; ev.ended_utc_ms = S.now; emit("alarm", ev); }
      if (!hit && ev && rule.kind === "RateOfChange" && S.procMs - ev.raised_process_ms > 4000) { ev.phase = "RecoveredPhysical"; ev.ended_utc_ms = S.now; }
    }
  }

  // ---- DeviceVisualState ----
  function refreshVisual(d) {
    const firstBeatPending = !d.seenBeat && S.health.simulator_state !== "Stopped";
    const offline = S.health.simulator_state === "Stopped" ? true : firstBeatPending ? false : S.now - d.lastBeat >= OFFLINE_MS;
    const stale = firstBeatPending || !S.health.data_handshake_ready || S.health.simulator_state === "Stopped" || S.now - d.lastSample > STALE_MS;
    let unacked = 0, highest = "Info";
    for (const e of S.alarms) {
      if (e.device_id === d.id && !e.acknowledged) {
        unacked++;
        if (SEV_RANK[e.severity] > SEV_RANK[highest]) highest = e.severity;
      }
    }
    const sample = d.lastSampleObj || makeSample(d);
    d.vis = {
      run_batch_id: S.batch, sample, source: d.lastSource || "Snapshot",
      data_stale: stale, offline, first_beat_pending: firstBeatPending,
      active_fault_mask: sample.fault_mask,
      unacknowledged_count: unacked, highest_unacknowledged: highest,
      effective_rule_version: (ruleFor(1, d.id) || {}).rule_version || 0,
      last_sample_age_ms: d.lastSample ? S.now - d.lastSample : null,
      last_beat_age_ms: d.lastBeat ? S.now - d.lastBeat : null,
    };
  }

  // ---- health (ConsoleHealthState) ----
  S.health = {
    active_batch_id: S.batch, ctrl_handshake_ready: true, data_handshake_ready: true,
    speed_multiplier_centi: 100, storage_degraded: false, simulator_state: "RunningVerified",
    can_recover_simulator: false, can_dispatch_command: true, status_summary: "",
  };
  function refreshHealth() {
    const h = S.health;
    h.active_batch_id = S.batch;
    h.speed_multiplier_centi = S.speed;
    h.can_recover_simulator = h.simulator_state === "CrashedExited" && !S.transient;
    h.can_dispatch_command = h.ctrl_handshake_ready && h.simulator_state === "RunningVerified" && !h.storage_degraded && !S.transient;
    h.dispatch_block_reason = h.can_dispatch_command ? "" :
      S.transient ? "正在" + ({ booting: "启动", recovering: "恢复", saving: "保存" })[S.transient] + "，稍候" :
      h.simulator_state === "Stopped" ? "模拟器未运行" :
      h.simulator_state === "CrashedExited" ? "模拟器已崩溃退出，先恢复" :
      !h.ctrl_handshake_ready ? "控制通道断开，无法登记并发出指令" :
      h.storage_degraded ? "存储降级，无法可靠登记指令意图" : "后台未许可";
    h.recover_block_reason = h.can_recover_simulator ? "" :
      h.simulator_state === "LinkLostUnverified" ? "通信中断，实例待核实，不盲拉" :
      h.simulator_state === "RunningVerified" ? "模拟器运行正常，无需恢复" :
      h.simulator_state === "Stopped" ? "模拟器是正常停止的，用「启动」" : "处理中";
    h.status_summary =
      h.simulator_state === "CrashedExited" ? "模拟器进程已退出（句柄核验）" :
      h.simulator_state === "LinkLostUnverified" ? "控制通道中断，模拟器实例待核实" :
      !h.data_handshake_ready ? "遥测通道断开，读数过期，控制仍在" :
      h.storage_degraded ? "存储降级：非关键输出已限流" : "";
  }

  // ---- tick ----
  function tick(realNow) {
    const prevNow = S.now;
    S.now = realNow;
    const dtReal = Math.max(0, Math.min(2000, S.now - prevNow));
    const running = S.health.simulator_state === "RunningVerified" || S.health.simulator_state === "LinkLostUnverified";
    if (running && S.health.simulator_state !== "CrashedExited") {
      const dProc = (dtReal * S.speed) / 100;
      let left = dProc;
      while (left > 0) {
        const dt = Math.min(STEP_MS, left);
        S.procMs += dt;
        for (const d of S.devices) physics(d, dt);
        left -= dt;
      }
      for (const d of S.devices) {
        const booted = S.now >= d.bootAt;
        if (booted && S.health.ctrl_handshake_ready && !d.silentBeat) { d.lastBeat = S.now; d.seenBeat = true; }
        if (booted && S.health.data_handshake_ready && !d.silentData && d.seenBeat) {
          d.seq += Math.max(1, Math.round(dProc / STEP_MS));
          d.lastSample = S.now;
          d.lastSampleObj = makeSample(d);
          d.lastSource = "Live";
          d.hist.push({ r: S.now, p: S.procMs, hot: d.lastSampleObj.hotend_temperature_centi_c, bed: d.lastSampleObj.bed_temperature_centi_c, bedOk: d.lastSampleObj.field_states.BedTemperature === "Valid", seq: d.lastSampleObj.sample_seq });
          if (d.hist.length > 240) d.hist.shift();
          evaluate(d, d.lastSampleObj);
          const a = accFor(S.batch, d.id);
          a.observed_ms += dProc;
          if (d.st === "Printing") a.printing_ms += dProc;
        }
      }
    }
    for (const d of S.devices) refreshVisual(d);
    refreshHealth();
    emit("tick");
  }

  // ---- commands (IConsoleController::dispatch) ----
  function currentStateOf(rec) {
    const d = rec.request.device_id ? dev(rec.request.device_id) : null;
    if (rec.run_batch_id !== S.batch) return "已换批次（" + S.batch + "），当前态不可对照";
    if (!d) return "全场 v" + S.globalVer + " · " + S.speed / 100 + "×";
    const p = rec.request.params || {};
    if (p.job_id) {
      const t = S.tasks.find((x) => x.job_id === String(p.job_id) && x.device_id === d.id && x.run_batch_id === rec.run_batch_id);
      if (t) return "v" + d.devVer + " · 任务 " + p.job_id + (t.state === "Canceled" ? " 已取消" : t.state === "Completed" ? " 已完成" : " 终态未知");
      if (d.job && String(d.job.job_id) === String(p.job_id)) return "v" + d.devVer + " · 任务 " + p.job_id + " 进行中";
    }
    return "v" + d.devVer + " · " + STATE_ZH[d.vis && d.vis.offline ? "Offline" : d.st] + (d.fault ? " · " + faultNames(d.fault).join("、") : "");
  }

  function faultNames(mask) { return FAULTS.filter((f) => mask & f.bit).map((f) => f.zh); }

  function evidenceFor(rec, status, d, summary) {
    return {
      cmd_id: rec.request.cmd_id, exec_status: status, evidence_time_utc_ms: S.now,
      applied_device_version: d ? d.devVer : 0, applied_global_control_version: S.globalVer,
      device_state: d ? d.st : "Idle", fault_mask: d ? d.fault : 0, state_summary: summary,
    };
  }

  function applyCommand(rec) {
    const r = rec.request;
    const d = r.device_id ? dev(r.device_id) : null;
    const p = r.params || {};
    if (d && (d.vis.offline || d.silentBeat)) return null; // never reaches the device
    switch (r.cmd_type) {
      case "InjectFault":
        if (d.fault & p.fault) return ["RejectedConflict", "该故障已存在"];
        d.fault |= p.fault; d.devVer++; d.st = "Fault";
        return ["Executed", "v" + d.devVer + " 已注入" + faultNames(p.fault)[0]];
      case "ClearFault":
        if (!(d.fault & p.fault)) return ["RejectedInvalid", "当前没有该故障"];
        d.fault &= ~p.fault; d.devVer++;
        if (p.fault & 8 && d.fil < 50000) d.fil = 2000000;
        return ["Executed", "v" + d.devVer + " 已解除" + faultNames(p.fault)[0]];
      case "InsertJob":
        if (d.job) return ["RejectedConflict", "设备已有任务 " + d.job.job_id];
        if (d.fault) return ["RejectedConflict", "设备故障中"];
        startJob(d, p); d.devVer++;
        return ["Executed", "v" + d.devVer + " 插单成功 · 任务 " + p.job_id];
      case "CancelJob":
        if (!d.job || String(d.job.job_id) !== String(p.job_id)) return ["RejectedInvalid", "任务 " + p.job_id + " 不在该设备上"];
        d.devVer++; endJob(d, "Canceled", r.cmd_id);
        return ["Executed", "v" + d.devVer + " 任务 " + p.job_id + " 已取消"];
      case "SetSpeedMultiplier":
        S.speed = p.speed_multiplier_centi; S.globalVer++;
        return ["Executed", "全场 v" + S.globalVer + " 切到 " + S.speed / 100 + "×"];
    }
    return ["RejectedInvalid", "未知指令"];
  }

  function dispatch(cmdType, deviceId, params) {
    const h = S.health;
    const scope = cmdType === "SetSpeedMultiplier" ? "Fleet" : cmdType === "CancelJob" || cmdType === "InsertJob" ? "Task" : "SingleDevice";
    if (cmdType === "InsertJob" && !params.job_id) params.job_id = String(S.nextJob++); // only 03 assigns job_id
    const rec = {
      run_batch_id: S.batch, request_id: String(S.nextReq++),
      request: { cmd_id: String(S.nextCmd++), target_scope: scope, device_id: deviceId || 0, cmd_type: cmdType, params },
      issued_utc_ms: S.now, issued_ctrl_gen: S.ctrlGen,
      lifecycle: "NotSent", exec_status: "Unknown", has_evidence: false, evidence: null,
      archive_status: "Pending", status_detail: "",
    };
    S.commands.unshift(rec);
    if (!h.can_dispatch_command) {
      rec.status_detail = h.dispatch_block_reason;
      rec.archive_status = h.storage_degraded ? "Failed" : "Committed";
      emit("command", rec);
      return rec;
    }
    rec.lifecycle = "SentPending";
    rec.status_detail = "已发出，等回执";
    emit("command", rec);
    later(250, () => { rec.archive_status = S.health.storage_degraded ? "Failed" : "Committed"; emit("command", rec); });
    const drop = S.flags.dropNextAck;
    S.flags.dropNextAck = false;
    later(between(450, 900), () => {
      const res = applyCommand(rec);
      if (!res) {
        rec.status_detail = "设备未应答，按命令号对账中";
        emit("command", rec);
        later(4200, () => concludeUnknown(rec, "同批次查无记录，旧代通道已关闭"));
        return;
      }
      const d = deviceId ? dev(deviceId) : null;
      const ev = evidenceFor(rec, res[0], d, res[1]);
      if (drop) {
        rec.status_detail = "回执丢失，按命令号查询当时证据…";
        emit("command", rec);
        later(2600, () => {
          rec.lifecycle = "Concluded"; rec.exec_status = ev.exec_status;
          rec.has_evidence = true; rec.evidence = ev;
          rec.status_detail = "查回当时证据（CmdQuery Found），未重发";
          emit("command", rec);
        });
        return;
      }
      rec.lifecycle = "Concluded"; rec.exec_status = res[0];
      rec.has_evidence = true; rec.evidence = ev; rec.status_detail = "回执到达";
      emit("command", rec);
    });
    return rec;
  }

  function concludeUnknown(rec, why) {
    if (rec.lifecycle !== "SentPending") return;
    rec.lifecycle = "UnknownStopped"; rec.exec_status = "Unknown";
    rec.status_detail = "结果未知，停止自动对账（" + why + "），不补发";
    emit("command", rec);
  }

  // ---- rules (IConsoleController::updateRule) ----
  function updateRule(baseId, deviceId, patch) {
    const cur = ruleFor(baseId, deviceId);
    const receipt = { request_id: String(S.nextReq++), status: "Pending", rule_id: baseId, device_id: deviceId, detail: "写入中", at: S.now };
    S.receipts.unshift(receipt);
    emit("receipt", receipt);
    later(800, () => {
      if (S.health.storage_degraded) {
        receipt.status = "Failed";
        receipt.detail = "落库失败，保留 v" + cur.rule_version;
        emit("receipt", receipt);
        return;
      }
      const maxVer = Math.max(...S.rules.filter((r) => r.rule_id === baseId).map((r) => r.rule_version));
      const next = Object.assign({}, cur, patch, { device_id: deviceId, rule_version: maxVer + 1 });
      const idx = S.rules.findIndex((r) => r.rule_id === baseId && r.device_id === deviceId);
      if (idx >= 0) S.rules[idx] = next; else S.rules.push(next);
      for (const e of S.alarms) {
        if (e.run_batch_id === S.batch && e.rule_id === baseId && e.phase === "Active" && (deviceId === 0 || e.device_id === deviceId)) {
          if (deviceId === 0 && S.rules.some((r) => r.rule_id === baseId && r.device_id === e.device_id)) continue;
          e.phase = "InvalidatedByRuleChange"; e.ended_utc_ms = S.now;
        }
      }
      for (const d of S.devices) if (deviceId === 0 || d.id === deviceId) d.cond[baseId] = null;
      receipt.status = "Committed";
      receipt.detail = "已提交 v" + next.rule_version + "，自下一条受理样本起生效";
      emit("receipt", receipt);
      emit("rules");
    });
    return receipt;
  }

  function acknowledge(eventId) {
    const e = S.alarms.find((x) => x.event_id === String(eventId));
    if (!e || e.acknowledged) return null;
    e.acknowledged = true; e.acked_utc_ms = S.now;
    for (const d of S.devices) if (d.id === e.device_id) refreshVisual(d);
    emit("alarm", e);
    return { status: S.health.storage_degraded ? "Failed" : "Committed" };
  }

  // ---- lifecycle ----
  function newBatch(resetDevices) {
    for (const e of S.alarms) if (e.run_batch_id === S.batch && e.phase === "Active") { e.phase = "BatchEndedRecoveryUnknown"; e.ended_utc_ms = S.now; }
    for (const c of S.commands) if (c.run_batch_id === S.batch && c.lifecycle === "SentPending") { c.lifecycle = "UnknownStopped"; c.status_detail = "换批次，结果未知，停止自动对账，不补发"; }
    S.prevBatch = S.batch;
    S.batchSeq++;
    S.batch = batchName(S.batchSeq);
    S.ctrlGen++;
    S.procMs = 0;
    if (resetDevices) {
      S.devices.forEach((d) => {
        Object.assign(d, { st: "Idle", fault: 0, job: null, idleUntil: between(2000, 15000), hot: AMBIENT, bed: AMBIENT, fil: 2000000, seq: 0, devVer: 1, seenBeat: false, lastBeat: 0, lastSample: 0, lastSampleObj: null, hist: [], cond: {}, silentBeat: false, silentData: false, pinned: null, missing: {} });
      });
    }
  }

  function boot(kind) {
    S.transient = kind;
    refreshHealth(); emit("tick");
    const t0 = Date.now();
    S.devices.forEach((d, i) => { d.bootAt = t0 + 600 + Math.floor(i / 10) * 260 + rnd() * 200; d.seenBeat = false; });
    later(kind === "recovering" ? 1600 : 700, () => {
      newBatch(true);
      S.devices.forEach((d, i) => { d.bootAt = Date.now() + 300 + Math.floor(i / 10) * 280 + rnd() * 220; });
      S.health.simulator_state = "RunningVerified";
      S.health.ctrl_handshake_ready = true;
      S.health.data_handshake_ready = true;
      S.transient = null;
      emit("lifecycle", kind);
    });
  }

  const Api = {
    S, FAULTS, STATE_ZH, SEV_ZH, SEV_RANK, PHASE_ZH, LIFE_ZH, EXEC_ZH, ARCH_ZH, SIM_ZH, CMD_ZH, SCOPE_ZH,
    OFFLINE_MS, dev, ruleFor, faultNames, currentStateOf,
    on(fn) { S.listeners.add(fn); return () => S.listeners.delete(fn); },
    dispatch, updateRule, acknowledge,
    start() { if (S.health.simulator_state !== "Stopped") return false; boot("booting"); return true; },
    recover() { if (!S.health.can_recover_simulator) return false; boot("recovering"); return true; },
    endDemo() {
      S.transient = "saving"; refreshHealth(); emit("tick");
      later(1600, () => {
        S.health.simulator_state = "Stopped"; S.health.ctrl_handshake_ready = false; S.health.data_handshake_ready = false;
        S.transient = null;
        for (const c of S.commands) if (c.lifecycle === "SentPending") concludeUnknown(c, "演示结束");
        emit("lifecycle", "stopped");
      });
    },
    setLink(which, up) {
      const h = S.health;
      if (which === "ctrl") {
        h.ctrl_handshake_ready = up;
        if (!up && h.simulator_state === "RunningVerified") h.simulator_state = "LinkLostUnverified";
        if (up && h.simulator_state === "LinkLostUnverified") { h.simulator_state = "RunningVerified"; S.ctrlGen++; }
      } else h.data_handshake_ready = up;
      refreshHealth(); emit("tick");
    },
    crash() {
      const h = S.health;
      h.simulator_state = "CrashedExited"; h.ctrl_handshake_ready = false; h.data_handshake_ready = false;
      for (const c of S.commands) if (c.lifecycle === "SentPending") concludeUnknown(c, "模拟器退出");
      refreshHealth(); emit("tick");
    },
    setStorage(degraded) { S.health.storage_degraded = degraded; refreshHealth(); emit("tick"); },
    stopNow() {
      S.transient = null;
      S.health.simulator_state = "Stopped"; S.health.ctrl_handshake_ready = false; S.health.data_handshake_ready = false;
      S.health.storage_degraded = false;
      for (const c of S.commands) if (c.lifecycle === "SentPending") concludeUnknown(c, "演示重置");
      for (const d of S.devices) refreshVisual(d);
      refreshHealth(); emit("tick");
    },
    tick: () => tick(Date.now()),
    // IDataReadRepository-shaped reads
    query(kind, f) {
      if (S.flags.failQueries) return { ok: false, error: "读连接超时（模拟 04 只读 WAL 繁忙）" };
      const inBatch = (b) => !f.batch || f.batch === "all" || b === f.batch;
      const inDev = (id) => !f.device || Number(f.device) === id;
      const inTime = (t) => (!f.from || t >= f.from) && (!f.to || t <= f.to);
      let rows = [];
      if (kind === "alarms") rows = S.alarms.filter((e) => inBatch(e.run_batch_id) && inDev(e.device_id) && inTime(e.raised_utc_ms) && (!f.severity || f.severity === "all" || e.severity === f.severity));
      if (kind === "history") rows = S.devices.filter((d) => inDev(d.id)).flatMap((d) => d.hist.filter((h) => inTime(h.r)).map((h) => ({ run_batch_id: S.batch, device_id: d.id, sample_seq: h.seq, real: h.r, process: h.p, hot: h.hot, bed: h.bedOk ? h.bed : null }))).filter((r) => inBatch(r.run_batch_id));
      if (kind === "commands") rows = S.commands.filter((c) => inBatch(c.run_batch_id) && inDev(c.request.device_id) && inTime(c.issued_utc_ms));
      if (kind === "tasks") rows = S.tasks.filter((t) => inBatch(t.run_batch_id) && inDev(t.device_id) && inTime(t.ended_utc_ms));
      return { ok: true, rows };
    },
    statistics(f) {
      const batches = !f.batch || f.batch === "all" ? Object.keys(S.acc) : [f.batch];
      const inScope = (id) => (!f.zone || f.zone === "all" || dev(id).zone === f.zone) && (!f.device || Number(f.device) === id);
      let printing = 0, observed = 0;
      for (const b of batches) for (const [id, a] of Object.entries(S.acc[b] || {})) if (inScope(Number(id))) { printing += a.printing_ms; observed += a.observed_ms; }
      const tasks = S.tasks.filter((t) => batches.includes(t.run_batch_id) && inScope(t.device_id));
      const alarms = S.alarms.filter((e) => batches.includes(e.run_batch_id) && inScope(e.device_id) && e.rule_id === 5 || (batches.includes(e.run_batch_id) && inScope(e.device_id) && (e.rule_id === 1 || e.rule_id === 2)));
      const top = {};
      for (const e of alarms) { const k = e.fault_label || e.rule_name; top[k] = (top[k] || 0) + 1; }
      const consumed = batches.flatMap((b) => S.buckets[b] || []);
      const scale = f.device ? 0.01 : f.zone && f.zone !== "all" ? 0.25 : 1;
      return {
        completed_jobs: tasks.filter((t) => t.state === "Completed").length,
        canceled_jobs: tasks.filter((t) => t.state === "Canceled").length,
        consumed_mg: Math.round(consumed.reduce((s, b) => s + b.consumed_mg, 0) * scale),
        top_faults: Object.entries(top).sort((a, b) => b[1] - a[1]).slice(0, 5),
        printing_ms: printing, observed_ms: observed, fault_events: alarms.length,
        trend: consumed.map((b) => ({ label: b.label, batch: b.batch || "", mg: Math.round(b.consumed_mg * scale) })),
      };
    },
  };

  // ---- seed history: previous batch, ledger examples, scenario devices ----
  (function seedHistory() {
    const prev = S.prevBatch;
    S.acc[prev] = {};
    S.buckets[prev] = [];
    for (let h = 0; h < 12; h++) S.buckets[prev].push({ hour: h, label: String((20 + h) % 24).padStart(2, "0") + ":00", batch: prev, consumed_mg: Math.round(between(2.6e6, 5.2e6) * (h < 2 ? 0.45 : 1)) });
    for (const d of S.devices) {
      const observed = d.noSchedule ? 12 * 3600e3 : 12 * 3600e3;
      S.acc[prev][d.id] = { observed_ms: observed, printing_ms: d.noSchedule ? 0 : Math.round(observed * between(0.48, 0.82)) };
      const n = d.noSchedule ? 0 : Math.round(between(2, 6));
      for (let k = 0; k < n; k++) S.tasks.push({ run_batch_id: prev, device_id: d.id, job_id: String(40000 + d.id * 10 + k), sample_seq: String(1000 + k * 300), cmd_id: "0", ended_utc_ms: S.now - between(4e6, 4e7), process_ms: 0, state: rnd() < 0.9 ? "Completed" : "Canceled" });
    }
    const faultPool = [["设备故障位", "Critical", 5, "断料"], ["设备故障位", "Critical", 5, "电机堵转"], ["设备故障位", "Critical", 5, "加热失效"], ["喷头超温", "Critical", 1, "喷头超温"], ["热床超温", "Warning", 2, "热床超温"], ["低料补料", "Info", 4, null], ["喷头升温过快", "Warning", 3, null]];
    const weights = [9, 5, 3, 7, 2, 12, 4];
    for (let i = 0; i < 42; i++) {
      let r = rnd() * weights.reduce((a, b) => a + b, 0), idx = 0;
      while (r > weights[idx]) { r -= weights[idx]; idx++; }
      const [name, sev, rid, label] = faultPool[idx];
      const t = S.now - between(3e6, 4.2e7);
      S.alarms.push({ run_batch_id: prev, event_id: String(S.nextEvent++), device_id: Math.ceil(between(1, 94)), rule_id: rid, rule_version: 1, rule_name: name, rule_scope: "全场默认", severity: sev, effective_threshold: 0, kind: "", unit: "", observed: 0, raised_utc_ms: t, raised_process_ms: 0, ended_utc_ms: t + between(2e4, 6e5), phase: "RecoveredPhysical", acknowledged: true, acked_utc_ms: t + 9e4, reminder_count: rnd() < 0.8 ? 1 : 0, suppressed: false, clock: "Process", has_remind_anchor: true, last_reminded_process_ms: 0, last_reminded_real_utc_ms: 0, archive_status: "Committed", fault_label: label });
    }
    S.alarms.sort((a, b) => b.raised_utc_ms - a.raised_utc_ms);
  })();

  // start most of the fleet mid-job so the floor looks like a real shift
  for (const d of S.devices) {
    if (d.noSchedule) continue;
    if (rnd() < 0.8) {
      startJob(d);
      d.job.layer = Math.floor(d.job.total_layers * between(0.05, 0.9));
      d.hot = d.job.hotTarget; d.bed = d.job.bedTarget;
      d.fil = Math.round(between(700000, 1900000));
    } else d.idleUntil = S.procMs + between(5000, 90000);
  }

  // warm up 240 seconds of real time so curves and accumulators have data
  for (let i = 0; i < 240; i++) tick(S.now + 1000);

  // scenario devices, applied after warm-up so they are visible from the first frame
  (function scenarios() {
    const d7 = dev(7); d7.fault = 16; d7.st = "Fault"; d7.silentBeat = true; d7.silentData = true; d7.lastBeat = S.now - 41000; d7.lastSample = S.now - 41000;
    d7.lastSampleObj = makeSample(d7); d7.lastSampleObj.fault_mask = 16; d7.lastSampleObj.device_state = "Fault";
    openEvent(d7, ruleFor(5, 7), 16).raised_utc_ms = S.now - 44000;

    const d12 = dev(12); d12.fault = 32; d12.st = "Fault"; d12.silentData = true; d12.lastSample = S.now - 17000;
    d12.lastSampleObj = makeSample(d12); openEvent(d12, ruleFor(5, 12), 32).raised_utc_ms = S.now - 19000;

    const d23 = dev(23); const e23 = openEvent(d23, ruleFor(1, 23), 26810); e23.phase = "RecoveredPhysical"; e23.raised_utc_ms = S.now - 95000; e23.ended_utc_ms = S.now - 71000;

    const d19 = dev(19); d19.silentBeat = true; d19.silentData = true; d19.lastBeat = S.now - 12000; d19.lastSample = S.now - 12000;
    const d31 = dev(31); d31.silentData = true; d31.lastSample = S.now - 9000;
    dev(45).missing.BedTemperature = "Missing"; dev(45).lastSampleObj = makeSample(dev(45));
    const d58 = dev(58); if (!d58.job) startJob(d58); d58.pinned = "Paused";
    const d64 = dev(64); if (!d64.job) startJob(d64); d64.pinned = "Stopping";
    const d88 = dev(88); if (!d88.job) startJob(d88); d88.fil = 540000;
    const d37 = dev(37); if (!d37.job) startJob(d37); d37.fil = 1460000; d37.job.layer = Math.floor(d37.job.total_layers * 0.42);
    const d52 = dev(52); d52.fil = 380000; openEvent(d52, ruleFor(4, 52), 380000);

    // ledger examples: lost ack v10 insert, later v11 cancel (DEC-010 example), and an unknown-stopped
    const exJob = String(S.nextJob++);
    const insert = { run_batch_id: S.batch, request_id: String(S.nextReq++), request: { cmd_id: String(S.nextCmd++), target_scope: "Task", device_id: 66, cmd_type: "InsertJob", params: { job_id: exJob, total_layers: 90, layer_duration_s: 24, estimated_filament_mg: 260000 } }, issued_utc_ms: S.now - 150000, issued_ctrl_gen: S.ctrlGen, lifecycle: "Concluded", exec_status: "Executed", has_evidence: true, evidence: { cmd_id: "", exec_status: "Executed", evidence_time_utc_ms: S.now - 149400, applied_device_version: 10, applied_global_control_version: 3, device_state: "Printing", fault_mask: 0, state_summary: "v10 插单成功 · 任务 " + exJob }, archive_status: "Committed", status_detail: "回执丢失 → 重连后按命令号查回当时证据，未重发" };
    insert.evidence.cmd_id = insert.request.cmd_id;
    const cancel = { run_batch_id: S.batch, request_id: String(S.nextReq++), request: { cmd_id: String(S.nextCmd++), target_scope: "Task", device_id: 66, cmd_type: "CancelJob", params: { job_id: exJob } }, issued_utc_ms: S.now - 120000, issued_ctrl_gen: S.ctrlGen, lifecycle: "Concluded", exec_status: "Executed", has_evidence: true, evidence: { cmd_id: "", exec_status: "Executed", evidence_time_utc_ms: S.now - 119500, applied_device_version: 11, applied_global_control_version: 3, device_state: "Idle", fault_mask: 0, state_summary: "v11 任务 " + exJob + " 已取消" }, archive_status: "Committed", status_detail: "回执到达" };
    cancel.evidence.cmd_id = cancel.request.cmd_id;
    const d66 = dev(66); d66.devVer = 11; if (d66.job) { d66.job = null; d66.st = "Idle"; d66.noSchedule = true; }
    S.tasks.push({ run_batch_id: S.batch, device_id: 66, job_id: exJob, sample_seq: "412", cmd_id: cancel.request.cmd_id, ended_utc_ms: S.now - 119500, process_ms: S.procMs - 1e5, state: "Canceled" });
    const lost = { run_batch_id: S.batch, request_id: String(S.nextReq++), request: { cmd_id: String(S.nextCmd++), target_scope: "SingleDevice", device_id: 19, cmd_type: "ClearFault", params: { fault: 32 } }, issued_utc_ms: S.now - 60000, issued_ctrl_gen: S.ctrlGen - 1, lifecycle: "UnknownStopped", exec_status: "Unknown", has_evidence: false, evidence: null, archive_status: "Committed", status_detail: "同批次查无记录，旧代 ctrl_gen 已关闭 → 结果未知，停止自动对账，不补发" };
    S.commands.push(cancel, insert, lost);
    S.commands.sort((a, b) => b.issued_utc_ms - a.issued_utc_ms);
    for (const d of S.devices) refreshVisual(d);
  })();

  S.now = Date.now();
  for (const d of S.devices) {
    if (!d.silentBeat) d.lastBeat = S.now;
    if (!d.silentData && !d.silentBeat) d.lastSample = S.now;
  }
  dev(7).lastBeat = S.now - 41000; dev(7).lastSample = S.now - 41000;
  dev(19).lastBeat = S.now - 12000; dev(19).lastSample = S.now - 12000;
  dev(12).lastSample = S.now - 17000; dev(31).lastSample = S.now - 9000;
  for (const d of S.devices) refreshVisual(d);
  refreshHealth();

  window.Fleet = Api;
})();
