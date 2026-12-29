/* FDM-Fleet stage-1 prototype UI. Classic script (works from file://). */
(function () {
  "use strict";
  const F = window.Fleet, S = F.S;
  const $ = (s, r) => (r || document).querySelector(s);
  const $$ = (s, r) => Array.from((r || document).querySelectorAll(s));
  const esc = (s) => String(s == null ? "" : s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const NA_ZH = { Missing: "缺测", Invalid: "无效", NotApplicable: "不适用" };
  const c1 = (centi) => (centi / 100).toFixed(1);
  const grams = (mg) => Math.round(mg / 1000).toLocaleString("zh-CN");
  const kg = (mg) => (mg / 1e6).toFixed(mg >= 1e7 ? 0 : 1);
  const pad = (n) => String(n).padStart(2, "0");
  const hms = (sec) => { sec = Math.max(0, Math.round(sec)); return Math.floor(sec / 3600) + ":" + pad(Math.floor((sec % 3600) / 60)) + ":" + pad(sec % 60); };
  const wall = (ms) => { const d = new Date(ms); return pad(d.getHours()) + ":" + pad(d.getMinutes()) + ":" + pad(d.getSeconds()); };
  const ago = (ms) => (ms == null ? "从未" : ms < 1500 ? "刚刚" : ms < 60000 ? Math.round(ms / 1000) + " 秒前" : Math.round(ms / 60000) + " 分钟前");
  const na = (st) => '<span class="na" title="' + NA_ZH[st] + '">—</span>';
  const val = (fs, key, text) => (fs[key] && fs[key] !== "Valid" ? na(fs[key]) : text);
  const sevShape = (sev, n) => '<span class="sev sev-' + sev.toLowerCase() + '" title="' + F.SEV_ZH[sev] + '">' + (n == null ? "" : n) + "</span>";

  const ui = {
    view: "floor", mode: "3d", layer: "none", order: "space", sel: 37, filter: null,
    alarmTab: "open", alarmSev: "all",
    hist: { type: "alarms", device: "", batch: "all", range: "all", severity: "all", result: null, ran: false },
    stats: { batch: S.batch, zone: "all", device: "" },
    insertOpen: false, script: -1, sceneOpen: false, saving: false,
  };

  // ------------------------------------------------------------------ shell
  const RAIL = [
    ["floor", "cube", "车间"], ["alarms", "bell", "告警"], ["commands", "terminal", "指令"],
    ["history", "history", "历史"], ["stats", "chart", "统计"], ["rules", "sliders", "规则"],
  ];
  function renderRail() {
    const open = S.alarms.filter((e) => !e.acknowledged).length;
    $("#rail").innerHTML = RAIL.map(([k, ic, zh]) =>
      '<button class="rail-btn' + (ui.view === k ? " is-on" : "") + '" data-view="' + k + '" aria-label="' + zh + '">' + icon(ic) + "<span>" + zh + "</span>" +
      (k === "alarms" && open ? '<i class="rail-dot">' + open + "</i>" : "") + "</button>").join("") +
      '<div class="rail-gap"></div><button class="rail-btn rail-opt' + (ui.view === "vision" ? " is-on" : "") + '" data-view="vision" aria-label="视觉识别（备选）">' + icon("scan") + "<span>视觉①</span></button>";
  }
  function goView(v) {
    ui.view = v;
    $$(".view").forEach((el) => el.classList.toggle("is-active", el.dataset.view === v));
    renderRail();
    renderView();
  }
  function renderView() {
    if (ui.view === "alarms") renderAlarms();
    if (ui.view === "commands") renderCommands();
    if (ui.view === "history") renderHistory();
    if (ui.view === "stats") renderStats();
    if (ui.view === "rules") renderRules();
    if (ui.view === "vision") renderVision();
  }

  function renderTop() {
    const h = S.health;
    const chan = (on, name, title) => '<span class="chan ' + (on ? "is-up" : "is-down") + '" title="' + title + '"><i></i>' + name + "</span>";
    const simTone = { RunningVerified: "ok", LinkLostUnverified: "warn", CrashedExited: "bad", Stopped: "mute" }[h.simulator_state];
    const sim = S.transient ? { booting: "启动中…", recovering: "恢复中…", saving: "保存中…" }[S.transient] : F.SIM_ZH[h.simulator_state];
    $("#health").innerHTML =
      chan(h.ctrl_handshake_ready, "控制", h.ctrl_handshake_ready ? "控制/心跳通道已握手" : "控制通道断开：禁遥控，按心跳判离线") +
      chan(h.data_handshake_ready, "遥测", h.data_handshake_ready ? "批量遥测通道已握手" : "遥测通道断开：读数过期") +
      '<span class="hsep"></span><span class="sim tone-' + simTone + (S.transient ? " is-busy" : "") + '" title="模拟器进程状态">' + icon(h.simulator_state === "CrashedExited" ? "server" : "printer") + sim + "</span>" +
      '<span class="store ' + (h.storage_degraded ? "is-bad" : "") + '" title="' + (h.storage_degraded ? "写库失败，非关键输出已限流" : "SQLite 写入正常") + '">' + icon("db") + (h.storage_degraded ? "存储降级" : "存储正常") + "</span>" +
      '<span class="batch" title="运行批次">' + h.active_batch_id + "</span>";
    const proc = Math.floor(S.procMs / 1000);
    $("#clocks").innerHTML =
      '<div class="clk" title="工艺时钟：持续时长、变化率、工艺抑制窗都按它走"><span>工艺</span><b>T+' + hms(proc) + "</b>" + (S.speed === 1000 ? '<em class="x10">×10</em>' : "") + "</div>" +
      '<div class="clk" title="真实时钟：心跳、离线（5 秒）和通信类判定只按它走"><span>真实</span><b>' + wall(S.now) + "</b></div>";
    const can = h.can_dispatch_command;
    const why = can ? "10× 只加速工艺时间；离线仍按 5 个真实秒判定" : h.dispatch_block_reason;
    $("#speed").innerHTML = [100, 1000].map((v) => '<button data-speed="' + v + '"' + (S.speed === v ? ' class="is-on"' : "") + (can ? "" : " disabled") + ' title="' + why + '">' + v / 100 + "×</button>").join("");
    const st = h.simulator_state;
    const startDis = st !== "Stopped" || S.transient;
    const startWhy = startDis ? (S.transient ? "处理中" : "模拟器已在运行（" + h.active_batch_id + "）") : "启动模拟器，开新批次并分批握手";
    $("#life").innerHTML =
      '<button class="btn" data-life="start"' + (startDis ? " disabled" : "") + ' title="' + startWhy + '">' + icon("play") + "启动 / 续接</button>" +
      '<button class="btn ' + (h.can_recover_simulator ? "btn-warn" : "") + '" data-life="recover"' + (h.can_recover_simulator ? "" : " disabled") + ' title="' + (h.can_recover_simulator ? "进程已确认退出，可一键恢复（防连点）" : h.recover_block_reason) + '">' + icon("rotate") + "崩溃恢复</button>" +
      '<span class="life-gap"></span>' +
      '<button class="btn btn-quiet" data-life="end"' + (st === "Stopped" || S.transient ? " disabled" : "") + ' title="正常停掉模拟器并结束本批次">' + icon("power") + "结束整场演示</button>";
    $("#btn-theme").innerHTML = icon(document.documentElement.dataset.theme === "dark" ? "sun" : "moon");
    $("#btn-scenes").innerHTML = icon("sliders");
  }

  // ------------------------------------------------------------------ floor
  const STATE_KEY = (v) => (v.sample.device_state || "Idle").toLowerCase();
  function issueScore(d) {
    const v = d.vis;
    return (v.active_fault_mask ? 1000 : 0) + (v.unacknowledged_count ? 400 + (F.SEV_RANK[v.highest_unacknowledged] * 50) : 0) + (v.offline ? 300 : 0) + (v.data_stale ? 200 : 0) + (v.sample.device_state === "Paused" || v.sample.device_state === "Stopping" ? 50 : 0);
  }

  function renderCensus() {
    const n = { printing: 0, idle: 0, hold: 0, fault: 0, offline: 0, stale: 0, unack: 0 };
    for (const d of S.devices) {
      const v = d.vis, st = v.sample.device_state;
      if (v.offline) n.offline++;
      else if (v.data_stale) n.stale++;
      if (v.active_fault_mask) n.fault++;
      if (v.unacknowledged_count) n.unack++;
      if (!v.offline && !v.active_fault_mask) { if (st === "Printing") n.printing++; else if (st === "Paused" || st === "Stopping") n.hold++; else if (st === "Idle") n.idle++; }
    }
    const chip = (k, label, count, sw) => '<button class="cen' + (ui.filter === k ? " is-on" : "") + (count ? "" : " is-zero") + '" data-filter="' + k + '"><i class="sw ' + sw + '"></i><b>' + count + "</b>" + label + "</button>";
    $("#census").innerHTML =
      chip("printing", "打印中", n.printing, "sw-print") + chip("idle", "待机", n.idle, "sw-idle") + chip("hold", "暂停", n.hold, "sw-hold") +
      '<span class="cen-sep"></span>' +
      chip("fault", "故障", n.fault, "sw-fault") + chip("offline", "离线", n.offline, "sw-off") + chip("stale", "过期", n.stale, "sw-stale") + chip("unack", "未确认", n.unack, "sw-badge");
  }
  function matchesFilter(d) {
    const v = d.vis, st = v.sample.device_state;
    switch (ui.filter) {
      case "printing": return !v.offline && !v.active_fault_mask && st === "Printing";
      case "idle": return !v.offline && !v.active_fault_mask && st === "Idle";
      case "hold": return !v.offline && (st === "Paused" || st === "Stopping");
      case "fault": return !!v.active_fault_mask;
      case "offline": return v.offline;
      case "stale": return v.data_stale && !v.offline;
      case "unack": return v.unacknowledged_count > 0;
      default: return true;
    }
  }

  const tiles = new Map();
  function buildPlan() {
    const plan = $("#plan");
    plan.innerHTML = "";
    for (const d of S.devices) {
      const el = document.createElement("button");
      el.className = "tile";
      el.dataset.id = d.id;
      el.innerHTML = '<span class="base"><span class="fill"></span><span class="fil"></span><span class="t-id"></span><span class="t-temp"></span><span class="t-lbl"></span></span><span class="hatch"></span><span class="flag"></span><span class="badge"></span>';
      tiles.set(d.id, el);
    }
    layoutPlan();
  }
  function layoutPlan() {
    const plan = $("#plan");
    plan.classList.toggle("is-issue", ui.order === "issue");
    plan.innerHTML = "";
    if (ui.order === "space") {
      for (const z of ["A", "B", "C", "D"]) {
        const zone = document.createElement("div");
        zone.className = "pzone";
        zone.innerHTML = '<div class="pzone-name" data-zone="' + z + '">' + z + " 区</div>";
        const grid = document.createElement("div");
        grid.className = "pgrid";
        S.devices.filter((d) => d.zone === z).forEach((d) => grid.appendChild(tiles.get(d.id)));
        zone.appendChild(grid);
        plan.appendChild(zone);
      }
    } else {
      const grid = document.createElement("div");
      grid.className = "pgrid pgrid-all";
      S.devices.slice().sort((a, b) => issueScore(b) - issueScore(a) || a.id - b.id).forEach((d) => grid.appendChild(tiles.get(d.id)));
      plan.appendChild(grid);
    }
    updatePlan();
    renderZones();
  }
  function updatePlan() {
    for (const d of S.devices) {
      const el = tiles.get(d.id);
      const v = d.vis, s = v.sample, fs = s.field_states;
      const st = s.device_state;
      const prog = s.field_states.Progress === "Valid" ? s.progress_centi_pct / 10000 : 0;
      const cls = ["tile", "st-" + STATE_KEY(v)];
      if (v.offline) cls.push("is-off");
      if (v.data_stale) cls.push(v.first_beat_pending ? "is-pending" : "is-stale");
      if (v.active_fault_mask) cls.push("has-fault");
      if (v.unacknowledged_count) cls.push("has-badge", "badge-" + v.highest_unacknowledged.toLowerCase());
      if (d.id === ui.sel) cls.push("is-sel");
      if (ui.filter && !matchesFilter(d)) cls.push("is-dim");
      if (ui.layer !== "none") cls.push("layer-" + ui.layer);
      el.className = cls.join(" ");
      el.style.setProperty("--p", (st === "Printing" || st === "Paused" || st === "Stopping" || v.active_fault_mask) ? prog.toFixed(3) : 0);
      const hot = s.hotend_temperature_centi_c;
      el.style.setProperty("--heat", Math.max(0, Math.min(1, (hot - 2500) / 26000)).toFixed(3));
      const frac = Math.max(0, Math.min(1, s.filament_remaining_mg / 2000000));
      const mins = s.material_flow_mg_per_min > 0 ? (s.filament_remaining_mg - 500000) / s.material_flow_mg_per_min : Infinity;
      el.style.setProperty("--fil", frac.toFixed(3));
      el.classList.toggle("fil-low", s.filament_remaining_mg < 500000);
      el.classList.toggle("fil-soon", mins < 30 && s.filament_remaining_mg >= 500000);
      el.querySelector(".t-id").textContent = d.short;
      const tempEl = el.querySelector(".t-temp");
      if (v.first_beat_pending) tempEl.textContent = "";
      else if (fs.HotendTemperature !== "Valid") tempEl.textContent = "—";
      else tempEl.textContent = Math.round(hot / 100) + "°";
      let lbl;
      if (v.first_beat_pending) lbl = "待确认";
      else if (v.offline) lbl = "离线 " + Math.round((v.last_beat_age_ms || 0) / 1000) + "s";
      else if (v.active_fault_mask) lbl = F.faultNames(v.active_fault_mask)[0];
      else if (v.data_stale) lbl = "过期 " + Math.round((v.last_sample_age_ms || 0) / 1000) + "s";
      else if (st === "Printing") lbl = Math.floor(prog * 100) + "%";
      else lbl = F.STATE_ZH[st];
      el.querySelector(".t-lbl").textContent = lbl;
      el.querySelector(".flag").innerHTML = v.active_fault_mask ? icon("alert") : "";
      el.querySelector(".badge").textContent = v.unacknowledged_count || "";
      el.setAttribute("aria-label", d.name + " " + (v.offline ? "离线" : F.STATE_ZH[st]) + (v.active_fault_mask ? " " + F.faultNames(v.active_fault_mask).join("、") : "") + (v.data_stale && !v.offline ? " 数据过期" : "") + (v.unacknowledged_count ? " 未确认 " + v.unacknowledged_count : ""));
    }
  }

  function renderZones() {
    const html = {};
    ["A", "B", "C", "D"].forEach((z) => {
      const ds = S.devices.filter((d) => d.zone === z);
      const live = ds.filter((d) => !d.vis.offline && !d.vis.data_stale && d.vis.sample.field_states.HotendTemperature === "Valid" && d.vis.sample.device_state === "Printing");
      const avg = live.length ? live.reduce((s, d) => s + d.vis.sample.hotend_temperature_centi_c, 0) / live.length : null;
      const pr = ds.filter((d) => !d.vis.offline && d.vis.sample.device_state === "Printing" && !d.vis.active_fault_mask).length;
      const ft = ds.filter((d) => d.vis.active_fault_mask).length;
      const off = ds.filter((d) => d.vis.offline).length;
      const low = ds.filter((d) => { const s = d.vis.sample; const m = s.material_flow_mg_per_min > 0 ? (s.filament_remaining_mg - 500000) / s.material_flow_mg_per_min : Infinity; return s.filament_remaining_mg < 500000 || m < 30; }).length;
      html[z] = '<span>打印 <em>' + pr + "</em>/25</span>" +
        '<span class="' + (ft ? "z-bad" : "") + '">故障 <em>' + ft + "</em></span>" +
        '<span class="' + (off ? "z-off" : "") + '">离线 <em>' + off + "</em></span>" +
        "<span>均温 <em>" + (avg == null ? "—" : Math.round(avg / 100) + "°") + "</em></span>" +
        '<span class="' + (low ? "z-warn" : "") + '">待补料 <em>' + low + "</em></span>";
    });
    $("#zones").innerHTML = '<div class="zones-t">区域聚合</div>' + ["A", "B", "C", "D"].map((z) => '<div class="zone"><b>' + z + " 区</b>" + html[z] + "</div>").join("");
    $$(".pzone-name").forEach((el) => { const z = el.dataset.zone; el.innerHTML = "<b>" + z + " 区</b>" + html[z]; });
  }

  function renderLegend() {
    $("#legend").innerHTML =
      '<div class="lg"><i class="lg-tile lg-print"></i>打印中（高度=进度）</div>' +
      '<div class="lg"><i class="lg-tile lg-off"></i>离线 · 虚线去色</div>' +
      '<div class="lg"><i class="lg-tile lg-stale"></i>过期 · 斜纹</div>' +
      '<div class="lg"><i class="lg-tile lg-fault"></i>故障 · 红角</div>' +
      '<div class="lg"><span class="sev sev-info"></span><span class="sev sev-warning"></span><span class="sev sev-critical"></span>未确认 · 提示/警告/严重</div>' +
      (ui.layer === "heat" ? '<div class="lg lg-ramp"><i></i>喷头 25° → 285°</div>' : "") +
      (ui.layer === "refill" ? '<div class="lg"><i class="lg-ring"></i>料量环 · 闪烁=30 工艺分钟内低于 500 g</div>' : "");
  }

  let twin;
  function setMode(mode) {
    if (mode === ui.mode && document.body.dataset.mode === mode) return;
    ui.mode = mode;
    document.body.dataset.mode = mode;
    $$("#seg-mode button").forEach((b) => b.classList.toggle("is-on", b.dataset.mode === mode));
    const plan = $("#plan"), canvas = $("#twin");
    if (mode === "plan") {
      plan.classList.remove("show");
      twin.toPlan(() => { plan.classList.add("show"); canvas.classList.add("fade"); });
    } else {
      if (ui.order === "issue") setOrder("space");
      plan.classList.remove("show");
      canvas.classList.remove("fade");
      twin.snapPlan();
      requestAnimationFrame(() => twin.toView());
    }
    $("#seg-order").classList.toggle("is-hidden", mode !== "plan");
  }
  function setLayer(l) {
    ui.layer = l;
    twin.layer(l);
    $$("#seg-layer button").forEach((b) => b.classList.toggle("is-on", b.dataset.layer === l));
    renderLegend(); updatePlan();
  }
  function setOrder(o) {
    ui.order = o;
    $$("#seg-order button").forEach((b) => b.classList.toggle("is-on", b.dataset.order === o));
    layoutPlan();
  }
  function select(id) {
    ui.sel = id;
    ui.insertOpen = false;
    twin.select(id);
    updatePlan();
    renderInspector(true);
  }
  function focusDevice(id) {
    if (ui.view !== "floor") goView("floor");
    select(id);
    if (ui.mode === "3d") setTimeout(() => twin.focus(id), 60); // wait one layout pass after the view becomes visible
    else { const el = tiles.get(id); el.classList.remove("is-ping"); void el.offsetWidth; el.classList.add("is-ping"); }
  }

  // ------------------------------------------------------------------ hover preview
  function showPeek(id, x, y) {
    const el = $("#peek");
    if (!id) { el.hidden = true; return; }
    const d = F.dev(id), v = d.vis, s = v.sample, fs = s.field_states;
    const st = v.first_beat_pending ? "待确认" : v.offline ? "离线" : F.STATE_ZH[s.device_state];
    const ghost = v.data_stale || v.first_beat_pending;
    const r = (k, html) => "<span>" + k + "</span><b>" + html + "</b>";
    el.innerHTML = '<div class="pk-h"><b>' + d.short + "</b><span>" + st + (v.data_stale && !v.first_beat_pending ? " · 过期" : "") + "</span></div>" +
      (v.active_fault_mask ? '<div class="pk-f">' + icon("alert") + F.faultNames(v.active_fault_mask).join("、") + "</div>" : "") +
      '<div class="pk-g' + (ghost ? " is-ghost" : "") + '">' +
      r("喷头", v.first_beat_pending ? na("Missing") : val(fs, "HotendTemperature", c1(s.hotend_temperature_centi_c) + "℃")) +
      r("热床", v.first_beat_pending ? na("Missing") : val(fs, "BedTemperature", c1(s.bed_temperature_centi_c) + "℃")) +
      r("进度", val(fs, "Progress", (s.progress_centi_pct / 100).toFixed(1) + "%")) +
      r("剩余", val(fs, "RemainingTime", hms(s.remaining_time_s))) +
      r("料量", val(fs, "RemainingFilament", grams(s.filament_remaining_mg) + " g")) +
      "</div>" +
      (v.unacknowledged_count ? '<div class="pk-a">' + sevShape(v.highest_unacknowledged, v.unacknowledged_count) + "未确认告警</div>" : "");
    el.hidden = false;
    const pw = el.offsetWidth, ph = el.offsetHeight;
    let left = x + 16, top = y + 16;
    if (left + pw > innerWidth - 8) left = x - pw - 16;
    if (top + ph > innerHeight - 56) top = y - ph - 12;
    el.style.left = left + "px"; el.style.top = top + "px";
  }

  function spotlightFault(id) {
    if (ui.view !== "floor") return;
    if (ui.mode === "3d") { twin.spotlight(id, 1500); return; }
    const el = tiles.get(id);
    document.body.classList.add("focus-dim"); el.classList.add("is-focus");
    setTimeout(() => { document.body.classList.remove("focus-dim"); el.classList.remove("is-focus"); }, 1500);
  }

  // ------------------------------------------------------------------ inspector
  function miniChart(pts, key, limit, label, ok, stale) {
    const W = 328, Hh = 64, pad = 5;
    const vals = pts.filter((p) => !ok || ok(p)).map((p) => p[key]);
    if (!vals.length) return '<div class="mchart"><div class="mc-h"><span>' + label + '</span><em>没有有效读数</em></div><div class="mc-na">' + na("Missing") + "</div></div>";
    let lo = Math.min(...vals), hi = Math.max(...vals);
    if (limit - hi < 2500) hi = Math.max(hi, limit);
    const span = Math.max(600, hi - lo), mid = (hi + lo) / 2;
    lo = mid - span * 0.62; hi = mid + span * 0.62;
    const y = (v) => Hh - pad - ((v - lo) / (hi - lo)) * (Hh - pad * 2);
    const x = (i) => pad + (i / 119) * (W - pad * 2 - 30);
    const off = 120 - pts.length;
    let dstr = "", pen = false;
    pts.forEach((p, i) => { if (ok && !ok(p)) { pen = false; return; } dstr += (pen ? "L" : "M") + x(i + off).toFixed(1) + " " + y(p[key]).toFixed(1); pen = true; });
    const yl = y(limit);
    const showLimit = limit >= lo && limit <= hi;
    const cid = "clip-" + key;
    const last = vals[vals.length - 1];
    return '<div class="mchart' + (stale ? " is-stale" : "") + '"><div class="mc-h"><span>' + label + "</span><em>" + (Math.min(...vals) / 100).toFixed(1) + "–" + (Math.max(...vals) / 100).toFixed(1) + " ℃</em>" + (showLimit ? '<em class="mc-lim">阈值 ' + c1(limit) + "</em>" : "") + "</div>" +
      '<svg class="chart" viewBox="0 0 ' + W + " " + Hh + '" preserveAspectRatio="none" role="img" aria-label="' + label + '温度曲线">' +
      '<line class="ch-grid" x1="0" x2="' + W + '" y1="' + y(mid) + '" y2="' + y(mid) + '"/>' +
      (showLimit ? '<defs><clipPath id="' + cid + '"><rect x="0" y="0" width="' + W + '" height="' + Math.max(0, yl) + '"/></clipPath></defs><rect class="ch-zone" x="0" y="0" width="' + W + '" height="' + Math.max(0, yl) + '"/><line class="ch-limit" x1="0" x2="' + W + '" y1="' + yl + '" y2="' + yl + '"/>' : "") +
      '<path class="ch-' + key + '" d="' + dstr + '"/>' +
      (showLimit ? '<path class="ch-over" clip-path="url(#' + cid + ')" d="' + dstr + '"/>' : "") +
      '<circle class="ch-dot' + (showLimit && last > limit ? " is-over" : "") + '" cx="' + x(119) + '" cy="' + y(last) + '" r="3"/>' +
      '<text class="ch-ax" x="' + (W - 2) + '" y="' + (y(mid) - 3) + '">' + (mid / 100).toFixed(0) + "</text>" +
      "</svg></div>";
  }
  function chart(d) {
    const pts = d.hist.slice(-120);
    const stale = d.vis.data_stale || d.vis.offline;
    return miniChart(pts, "hot", F.ruleFor(1, d.id).threshold_value, "喷头", null, stale) +
      miniChart(pts, "bed", F.ruleFor(2, d.id).threshold_value, "热床", (p) => p.bedOk, stale);
  }

  function stateRows(d) {
    const v = d.vis, s = v.sample;
    const row = (on, tone, label, valueHtml) => '<div class="srow ' + (on ? "is-on tone-" + tone : "") + '"><i></i><span>' + label + "</span><b>" + valueHtml + "</b></div>";
    return '<div class="srows">' +
      row(true, "run", "运行态", F.STATE_ZH[s.device_state] + (s.device_state === "Fault" ? "" : "")) +
      row(v.offline, "off", "心跳", v.first_beat_pending ? "首拍待确认" : v.offline ? "离线 · " + ago(v.last_beat_age_ms) : "在线") +
      row(v.data_stale, "stale", "数据", v.first_beat_pending ? "待确认" : v.data_stale ? "过期 · " + ago(v.last_sample_age_ms) : "新鲜 · " + ago(v.last_sample_age_ms)) +
      row(!!v.active_fault_mask, "fault", "故障", v.active_fault_mask ? F.faultNames(v.active_fault_mask).join("、") : "无") +
      row(v.unacknowledged_count > 0, "badge", "未确认告警", v.unacknowledged_count ? sevShape(v.highest_unacknowledged, v.unacknowledged_count) + " " + F.SEV_ZH[v.highest_unacknowledged] : "0") +
      "</div>";
  }

  function readings(d) {
    const v = d.vis, s = v.sample, fs = s.field_states;
    const ghost = v.data_stale;
    const r = (label, html, unit) => '<div class="rd"><span>' + label + "</span><b>" + html + (html.indexOf("na") < 0 && unit ? "<small>" + unit + "</small>" : "") + "</b></div>";
    return '<div class="rds' + (ghost ? " is-ghost" : "") + '">' +
      r("喷头", val(fs, "HotendTemperature", c1(s.hotend_temperature_centi_c)), "℃") +
      r("热床", val(fs, "BedTemperature", c1(s.bed_temperature_centi_c)), "℃") +
      r("加热功率", val(fs, "HeaterPower", c1(s.heater_power_centi_pct)), "%") +
      r("风扇", val(fs, "FanSpeedCentiPct", c1(s.fan_speed_centi_pct)), "%") +
      r("进给", val(fs, "FeedRate", c1(s.feed_rate_centi_mm_s)), "mm/s") +
      r("挤出流量", val(fs, "MaterialFlow", s.material_flow_mg_per_min.toLocaleString("zh-CN")), "mg/min") +
      "</div>";
  }

  function jobBlock(d) {
    const s = d.vis.sample, fs = s.field_states;
    const prog = fs.Progress === "Valid" ? s.progress_centi_pct / 100 : null;
    const fil = s.filament_remaining_mg;
    const mins = s.material_flow_mg_per_min > 0 ? (fil - 500000) / s.material_flow_mg_per_min : null;
    const forecast = fil < 500000 ? '<span class="fc fc-bad">已低于 500 g，需补料</span>' :
      mins == null ? '<span class="fc">当前无消耗，不做预测</span>' :
      '<span class="fc' + (mins < 30 ? " fc-warn" : "") + '">约 ' + (mins < 60 ? Math.round(mins) + " 工艺分钟" : (mins / 60).toFixed(1) + " 工艺小时") + "后低于 500 g</span>";
    return '<div class="job">' +
      '<div class="job-line"><span>任务</span><b>' + val(fs, "JobId", "#" + s.job_id) + "</b><span>层</span><b>" + val(fs, "CurrentLayer", s.current_layer + " / " + s.total_layers) + "</b></div>" +
      '<div class="bar"><i style="width:' + (prog || 0) + '%"></i></div>' +
      '<div class="job-line"><span>进度</span><b>' + val(fs, "Progress", (prog || 0).toFixed(1) + "%") + "</b><span>剩余</span><b>" + val(fs, "RemainingTime", hms(s.remaining_time_s)) + "</b></div>" +
      '<div class="job-line job-fil"><span>剩余料量</span><b>' + val(fs, "RemainingFilament", grams(fil) + "<small>g</small>") + "</b>" + forecast + "</div>" +
      '<div class="bar bar-fil' + (fil < 500000 ? " is-low" : "") + '"><i style="width:' + Math.min(100, fil / 20000) + '%"></i><em style="left:25%"></em></div>' +
      "</div>";
  }

  function cmdBlock(d) {
    const h = S.health;
    if (!h.can_dispatch_command) return h.dispatch_block_reason;
    if (d.vis.offline) return "设备离线，指令不会送达";
    if (d.vis.data_stale) return "数据过期，依赖新鲜状态的操作已禁用";
    return "";
  }

  function actions(d) {
    const block = cmdBlock(d);
    const dis = block ? ' disabled title="' + esc(block) + '"' : "";
    const v = d.vis;
    const inj = F.FAULTS.filter((f) => f.remote).map((f) => {
      const has = v.active_fault_mask & f.bit;
      return '<button class="btn btn-sm" data-inject="' + f.bit + '"' + (block ? dis : has ? ' disabled title="已存在该故障"' : "") + ">" + f.zh + "</button>";
    }).join("");
    const cur = F.FAULTS.filter((f) => v.active_fault_mask & f.bit);
    const clr = cur.length ? cur.map((f) => '<button class="btn btn-sm btn-ok" data-clear="' + f.bit + '"' + dis + ">解除" + f.zh + "</button>").join("") : '<span class="muted">没有可解除的故障</span>';
    const job = d.job;
    const recent = S.commands.filter((c) => c.request.device_id === d.id).slice(0, 3);
    return '<div class="acts">' +
      (block ? '<div class="why">' + icon("alert") + esc(block) + "</div>" : "") +
      '<div class="act-row"><span>注入故障</span><div>' + inj + "</div></div>" +
      '<div class="act-row"><span>解除</span><div>' + clr + "</div></div>" +
      '<div class="act-row"><span>任务</span><div>' +
        '<button class="btn btn-sm" data-insert' + (block ? dis : job ? ' disabled title="设备已有任务"' : "") + ">插单</button>" +
        '<button class="btn btn-sm" data-cancel="' + (job ? job.job_id : "") + '"' + (block ? dis : !job ? ' disabled title="没有进行中的任务"' : "") + ">取消任务" + (job ? " #" + job.job_id : "") + "</button>" +
      "</div></div>" +
      (ui.insertOpen && !job ? '<form class="ins" id="ins-form"><label>总层数<input name="layers" type="number" min="1" value="80"></label><label>单层秒数<input name="sec" type="number" min="10" max="60" value="20"></label><label>预计耗材 g<input name="g" type="number" min="1" value="240"></label><button class="btn btn-sm btn-accent" type="submit">发出插单</button><button class="btn btn-sm btn-quiet" type="button" data-insert-cancel>取消</button></form>' : "") +
      (recent.length ? '<div class="mini-ledger">' + recent.map(miniCmd).join("") + "</div>" : "") +
      "</div>";
  }
  function miniCmd(c) {
    return '<div class="mcmd life-' + c.lifecycle.toLowerCase() + '"><i></i><span>' + F.CMD_ZH[c.request.cmd_type] + " #" + c.request.cmd_id + "</span><b>" + F.LIFE_ZH[c.lifecycle] + (c.has_evidence ? " · " + F.EXEC_ZH[c.exec_status] : "") + "</b></div>";
  }

  let inspSig = "";
  function renderInspector(force) {
    const d = F.dev(ui.sel);
    const v = d.vis;
    const el = $("#inspector");
    if (force || !$("#insp-live", el)) {
      el.innerHTML = '<div class="insp-head"><div><h2>' + d.name + '</h2><p>' + d.model + " · " + d.zone + " 区 " + (d.row + 1) + " 排 " + (d.col + 1) + ' 列</p></div><div class="insp-nav"><button class="icon-btn" data-step="-1" aria-label="上一台">' + icon("chevL") + '</button><button class="icon-btn" data-step="1" aria-label="下一台">' + icon("chevR") + "</button></div></div>" +
        '<div id="insp-live"></div><div class="insp-sec"><h3>遥控</h3><div id="insp-acts"></div></div>';
      inspSig = "";
    }
    const ghost = v.data_stale;
    const unacked = S.alarms.filter((e) => e.device_id === d.id && !e.acknowledged);
    $("#insp-live").innerHTML = stateRows(d) +
      (ghost && !v.first_beat_pending ? '<div class="stale-note">' + icon("clock") + "下面是 " + ago(v.last_sample_age_ms) + "的读数，不是当前值</div>" : "") +
      (v.offline && !ghost ? '<div class="stale-note">' + icon("unplug") + "心跳已超时，遥测仍在到达</div>" : "") +
      (v.first_beat_pending ? '<div class="stale-note">' + icon("hourglass") + "首拍心跳未到，读数待确认</div>" : "") +
      '<div class="insp-sec"><h3>温度 <span class="legend-inline">近 120 个采样 · 纵轴自动缩放' + (F.ruleFor(1, d.id).device_id ? " · 喷头阈值为单机覆盖" : "") + "</span></h3>" + chart(d) + "</div>" +
      (v.first_beat_pending ? "" : readings(d) + '<div class="insp-sec"><h3>任务与耗材</h3>' + jobBlock(d) + "</div>") +
      (unacked.length ? '<div class="insp-sec"><h3>未确认告警</h3>' + unacked.slice(0, 4).map((e) => '<div class="ia">' + sevShape(e.severity) + '<span>' + esc(e.rule_name) + "<small>" + F.PHASE_ZH[e.phase] + " · " + wall(e.raised_utc_ms) + '</small></span><button class="btn btn-sm" data-ack="' + e.event_id + '">确认</button></div>').join("") + "</div>" : "");
    const sig = [cmdBlock(d), v.active_fault_mask, d.job ? d.job.job_id : 0, ui.insertOpen, S.commands.filter((c) => c.request.device_id === d.id).slice(0, 3).map((c) => c.request.cmd_id + c.lifecycle + c.exec_status).join()].join("|");
    if (sig !== inspSig) { $("#insp-acts").innerHTML = actions(d); inspSig = sig; }
  }

  // ------------------------------------------------------------------ alarms
  function alarmRows() {
    let rows = S.alarms;
    if (ui.alarmTab === "open") rows = rows.filter((e) => !e.acknowledged);
    if (ui.alarmTab === "active") rows = rows.filter((e) => e.phase === "Active");
    if (ui.alarmTab === "batch") rows = rows.filter((e) => e.run_batch_id === S.batch);
    if (ui.alarmSev !== "all") rows = rows.filter((e) => e.severity === ui.alarmSev);
    if (ui.alarmTab === "open") rows = rows.slice().sort((a, b) => F.SEV_RANK[b.severity] - F.SEV_RANK[a.severity] || b.raised_utc_ms - a.raised_utc_ms);
    return rows;
  }
  function thresholdText(e) {
    if (e.unit === "centiC") return c1(e.effective_threshold) + (e.kind === "RateOfChange" ? " ℃/s" : " ℃");
    if (e.unit === "mg") return grams(e.effective_threshold) + " g";
    if (e.unit === "mask") return "故障位";
    return "—";
  }
  function renderAlarms() {
    const rows = alarmRows();
    const tab = (k, zh, n) => '<button data-atab="' + k + '"' + (ui.alarmTab === k ? ' class="is-on"' : "") + ">" + zh + (n != null ? " <em>" + n + "</em>" : "") + "</button>";
    const sev = (k, zh) => '<button data-asev="' + k + '"' + (ui.alarmSev === k ? ' class="is-on"' : "") + ">" + (k === "all" ? "" : sevShape(k)) + zh + "</button>";
    $("#v-alarms").innerHTML =
      '<div class="vhead"><h1>告警</h1><div class="vtools">' +
      '<div class="seg">' + tab("open", "待确认", S.alarms.filter((e) => !e.acknowledged).length) + tab("active", "活动中", S.alarms.filter((e) => e.phase === "Active").length) + tab("batch", "本批次") + tab("all", "全部") + "</div>" +
      '<div class="seg">' + sev("all", "全部级别") + sev("Info", "提示") + sev("Warning", "警告") + sev("Critical", "严重") + "</div>" +
      '<button class="btn" data-export="alarms-view" title="按当前筛选导出告警 CSV（工程接入时由 05 把 alarms(filter) 结果写成 CSV）">' + icon("download") + "导出告警 CSV</button>" +
      "</div></div>" +
      (rows.length ? '<div class="tbl-wrap"><table class="tbl"><thead><tr><th>级别</th><th>设备</th><th>规则</th><th>冻结阈值</th><th>触发</th><th>阶段</th><th>确认</th><th>提醒</th><th></th></tr></thead><tbody>' +
        rows.slice(0, 200).map((e) => {
          const d = F.dev(e.device_id);
          return '<tr class="' + (e.acknowledged ? "" : "is-open") + '"><td>' + sevShape(e.severity) + F.SEV_ZH[e.severity] + '</td><td><button class="link" data-goto="' + e.device_id + '">' + d.short + "</button></td>" +
            "<td>" + esc(e.rule_name) + "<small>" + e.rule_scope + " · v" + e.rule_version + " · " + (e.clock === "Process" ? "工艺钟" : "真实钟") + "</small></td>" +
            '<td class="num">' + thresholdText(e) + "</td>" +
            '<td class="num">' + wall(e.raised_utc_ms) + "<small>" + e.run_batch_id + "</small></td>" +
            '<td><span class="phase ph-' + e.phase.toLowerCase() + '">' + F.PHASE_ZH[e.phase] + "</span></td>" +
            "<td>" + (e.acknowledged ? '<span class="ok-mark">' + icon("check") + wall(e.acked_utc_ms) + "</span>" : '<span class="muted">未确认</span>') + "</td>" +
            "<td>" + (e.suppressed ? '<span class="muted" title="同机同规则在抑制窗口内，只记事件不重复提醒">窗口内抑制</span>' : "已提醒") + "</td>" +
            "<td>" + (e.acknowledged ? "" : '<button class="btn btn-sm" data-ack="' + e.event_id + '">确认</button>') + "</td></tr>";
        }).join("") + "</tbody></table></div>"
        : '<div class="empty">' + icon("check") + "<b>没有待处理的告警</b><span>换个标签或级别看看</span></div>");
  }

  // ------------------------------------------------------------------ commands
  function renderCommands() {
    const rows = S.commands.slice(0, 120);
    const steps = ["NotSent", "SentPending", "Concluded", "UnknownStopped"];
    $("#v-commands").innerHTML = '<div class="vhead"><h1>指令账本</h1><div class="vtools"><span class="muted">丢回执只按命令号对账，不自动重发</span></div></div>' +
      '<div class="ledger"><div class="lg-head"><span>指令</span><span>生命周期</span><span>当时 · 执行证据</span><span>现在 · 设备状态</span><span>存档</span></div>' +
      rows.map((c) => {
        const idx = steps.indexOf(c.lifecycle);
        const track = '<div class="track">' + ["未发送", "已发待核", "已执行/拒绝", "结果未知"].map((zh, i) => {
          let cls = "";
          if (c.lifecycle === "UnknownStopped") cls = i === 3 ? "is-end is-unknown" : i <= 1 ? "is-past" : "is-skip";
          else if (c.lifecycle === "NotSent") cls = i === 0 ? "is-end is-notsent" : "is-skip";
          else cls = i < idx ? "is-past" : i === idx ? "is-now" : i === 3 ? "is-skip" : "";
          return '<i class="' + cls + '" title="' + zh + '"></i>';
        }).join("") + "</div>";
        const ev = c.has_evidence ? '<b class="ev ev-' + c.exec_status.toLowerCase() + '">' + F.EXEC_ZH[c.exec_status] + "</b><small>" + esc(c.evidence.state_summary) + " · " + wall(c.evidence.evidence_time_utc_ms) + "</small>" : '<b class="ev">—</b><small>' + esc(c.status_detail) + "</small>";
        const p = c.request.params || {};
        const what = F.CMD_ZH[c.request.cmd_type] + (p.fault ? " · " + F.faultNames(p.fault)[0] : "") + (p.job_id ? " · #" + p.job_id : "") + (p.speed_multiplier_centi ? " · " + p.speed_multiplier_centi / 100 + "×" : "");
        return '<div class="lg-row life-' + c.lifecycle.toLowerCase() + '"><div><b>' + what + "</b><small>#" + c.request.cmd_id + " · " + (c.request.device_id ? F.dev(c.request.device_id).short : "全场") + " · " + F.SCOPE_ZH[c.request.target_scope] + " · " + wall(c.issued_utc_ms) + "</small></div>" +
          "<div>" + track + "<small>" + F.LIFE_ZH[c.lifecycle] + (c.lifecycle === "SentPending" ? " · " + esc(c.status_detail) : "") + "</small></div>" +
          "<div>" + ev + "</div>" +
          "<div><b>" + esc(F.currentStateOf(c)) + "</b></div>" +
          '<div><span class="arch arch-' + c.archive_status.toLowerCase() + '">' + F.ARCH_ZH[c.archive_status] + "</span></div></div>";
      }).join("") + "</div>";
  }

  // ------------------------------------------------------------------ history
  function renderHistory() {
    const f = ui.hist;
    const opt = (v, zh, cur) => '<option value="' + v + '"' + (String(cur) === String(v) ? " selected" : "") + ">" + zh + "</option>";
    const sevOk = f.type === "alarms";
    const exportLabel = f.type === "history" ? "导出遥测明细 CSV" : f.type === "alarms" ? "导出告警 CSV" : "导出 CSV";
    const exportTip = f.type === "history" ? "对应 exportHistory()：导出的是遥测明细" : f.type === "alarms" ? "K10 无告警导出接口；工程接入时由 05 把 alarms(filter) 结果写成 CSV" : "按同一筛选口径导出";
    let body = "";
    const r = f.result;
    if (!f.ran) body = '<div class="empty">' + icon("search") + "<b>选好条件后查询</b><span>设备、时间段、级别、批次可以组合</span></div>";
    else if (!r.ok) body = '<div class="fail">' + icon("alert") + "<div><b>查询失败</b><span>" + esc(r.error) + '</span></div><button class="btn" data-hq>重试</button></div>';
    else if (!r.rows.length) body = '<div class="empty">' + icon("search") + "<b>查询成功，没有符合条件的记录</b><span>放宽时间段或换个批次</span></div>";
    else body = '<div class="res-meta">共 ' + r.rows.length.toLocaleString("zh-CN") + " 条" + (r.rows.length > 200 ? "，显示前 200 条" : "") + "</div>" + historyTable(f.type, r.rows.slice(0, 200));
    $("#v-history").innerHTML = '<div class="vhead"><h1>历史检索</h1></div>' +
      '<form class="filters" id="hist-form">' +
      '<label>内容<select name="type">' + opt("alarms", "告警记录", f.type) + opt("history", "遥测明细", f.type) + opt("commands", "指令", f.type) + opt("tasks", "任务终态", f.type) + "</select></label>" +
      '<label>设备<select name="device">' + opt("", "全部设备", f.device) + S.devices.map((d) => opt(d.id, d.name, f.device)).join("") + "</select></label>" +
      '<label>时间段<select name="range">' + opt("all", "全部", f.range) + opt("15m", "最近 15 分钟", f.range) + opt("1h", "最近 1 小时", f.range) + opt("12h", "最近 12 小时", f.range) + "</select></label>" +
      '<label>批次<select name="batch">' + opt("all", "全部批次", f.batch) + opt(S.batch, S.batch + "（当前）", f.batch) + opt(S.prevBatch, S.prevBatch, f.batch) + "</select></label>" +
      '<label class="' + (sevOk ? "" : "is-off") + '" title="' + (sevOk ? "" : "只有告警查询支持按级别过滤") + '">级别<select name="severity"' + (sevOk ? "" : " disabled") + ">" + opt("all", "全部级别", f.severity) + opt("Info", "提示", f.severity) + opt("Warning", "警告", f.severity) + opt("Critical", "严重", f.severity) + "</select></label>" +
      '<button class="btn btn-accent" type="submit">' + icon("search") + "查询</button>" +
      '<button class="btn" type="button" data-export="history"' + (f.ran && r.ok && r.rows.length ? "" : " disabled") + ' title="' + exportTip + '">' + icon("download") + exportLabel + "</button>" +
      "</form>" + body;
  }
  function historyTable(type, rows) {
    if (type === "alarms") return '<div class="tbl-wrap"><table class="tbl"><thead><tr><th>级别</th><th>设备</th><th>规则</th><th>触发</th><th>阶段</th><th>确认</th><th>批次</th></tr></thead><tbody>' + rows.map((e) => "<tr><td>" + sevShape(e.severity) + F.SEV_ZH[e.severity] + "</td><td>" + F.dev(e.device_id).short + "</td><td>" + esc(e.rule_name) + '</td><td class="num">' + wall(e.raised_utc_ms) + "</td><td>" + F.PHASE_ZH[e.phase] + "</td><td>" + (e.acknowledged ? "已确认" : "未确认") + "</td><td>" + e.run_batch_id + "</td></tr>").join("") + "</tbody></table></div>";
    if (type === "history") return '<div class="tbl-wrap"><table class="tbl"><thead><tr><th>设备</th><th>采样序号</th><th>真实时间</th><th>工艺时刻</th><th>喷头 ℃</th><th>热床 ℃</th><th>批次</th></tr></thead><tbody>' + rows.map((h) => "<tr><td>" + F.dev(h.device_id).short + '</td><td class="num">' + h.sample_seq + '</td><td class="num">' + wall(h.real) + '</td><td class="num">T+' + hms(h.process / 1000) + '</td><td class="num">' + c1(h.hot) + '</td><td class="num">' + (h.bed == null ? na("Missing") : c1(h.bed)) + "</td><td>" + h.run_batch_id + "</td></tr>").join("") + "</tbody></table></div>";
    if (type === "commands") return '<div class="tbl-wrap"><table class="tbl"><thead><tr><th>指令</th><th>设备</th><th>生命周期</th><th>当时执行</th><th>存档</th></tr></thead><tbody>' + rows.map((c) => "<tr><td>" + F.CMD_ZH[c.request.cmd_type] + " #" + c.request.cmd_id + "</td><td>" + (c.request.device_id ? F.dev(c.request.device_id).short : "全场") + "</td><td>" + F.LIFE_ZH[c.lifecycle] + "</td><td>" + (c.has_evidence ? F.EXEC_ZH[c.exec_status] : "—") + "</td><td>" + F.ARCH_ZH[c.archive_status] + "</td></tr>").join("") + "</tbody></table></div>";
    return '<div class="tbl-wrap"><table class="tbl"><thead><tr><th>任务</th><th>设备</th><th>终态</th><th>结束</th><th>批次</th></tr></thead><tbody>' + rows.map((t) => "<tr><td>#" + t.job_id + "</td><td>" + F.dev(t.device_id).short + "</td><td>" + ({ Completed: "完成", Canceled: "取消", Unknown: "未知" })[t.state] + '</td><td class="num">' + wall(t.ended_utc_ms) + "</td><td>" + t.run_batch_id + "</td></tr>").join("") + "</tbody></table></div>";
  }
  function runHistory() {
    const f = ui.hist;
    const span = { "15m": 9e5, "1h": 36e5, "12h": 432e5 }[f.range];
    f.result = F.query(f.type, { device: f.device, batch: f.batch, severity: f.severity, from: span ? S.now - span : 0 });
    f.ran = true;
    renderHistory();
  }

  // ------------------------------------------------------------------ CSV
  function csv(name, header, rows) {
    const q = (v) => { const s = String(v == null ? "" : v); return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s; };
    const text = "\ufeff" + [header, ...rows].map((r) => r.map(q).join(",")).join("\r\n");
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([text], { type: "text/csv;charset=utf-8" }));
    a.download = name;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 2000);
    toast("已导出 " + name + "（" + rows.length + " 行）", "ok");
  }
  function alarmCsv(rows, tag) {
    csv("alarms-" + tag + ".csv", ["run_batch_id", "event_id", "device_id", "rule_id", "rule_version", "rule_name", "severity", "effective_threshold", "raised_utc_ms", "ended_utc_ms", "phase", "acknowledged", "reminder_count"],
      rows.map((e) => [e.run_batch_id, e.event_id, e.device_id, e.rule_id, e.rule_version, e.rule_name, e.severity, e.effective_threshold, e.raised_utc_ms, e.ended_utc_ms, e.phase, e.acknowledged, e.reminder_count]));
  }

  // ------------------------------------------------------------------ stats
  function renderStats() {
    const f = ui.stats;
    const st = F.statistics(f);
    const util = st.observed_ms > 0 ? st.printing_ms / st.observed_ms : null;
    const ended = st.completed_jobs + st.canceled_jobs;
    const comp = ended > 0 ? st.completed_jobs / ended : null;
    const opt = (v, zh, cur) => '<option value="' + v + '"' + (String(cur) === String(v) ? " selected" : "") + ">" + zh + "</option>";
    const kpi = (label, v, sub, tip) => '<div class="kpi' + (v == null ? " is-na" : "") + '" title="' + (tip || "") + '"><span>' + label + "</span><b>" + (v == null ? "—" : v) + "</b><small>" + sub + "</small></div>";
    const zoneUtil = ["A", "B", "C", "D"].map((z) => { const s = F.statistics(Object.assign({}, f, { zone: z, device: "" })); return { z, u: s.observed_ms > 0 ? s.printing_ms / s.observed_ms : null }; });
    const trend = st.trend.slice(-14);
    const maxMg = Math.max(1, ...trend.map((t) => t.mg));
    const topMax = Math.max(1, ...st.top_faults.map((t) => t[1]));
    const batches = Object.keys(S.acc).sort().reverse();
    $("#v-stats").innerHTML = '<div class="vhead"><h1>统计</h1><form class="filters filters-inline" id="stats-form">' +
      '<label>批次<select name="batch">' + opt("all", "全部批次", f.batch) + batches.map((b) => opt(b, b + (b === S.batch ? "（当前）" : ""), f.batch)).join("") + "</select></label>" +
      '<label>区域<select name="zone">' + opt("all", "全场", f.zone) + ["A", "B", "C", "D"].map((z) => opt(z, z + " 区", f.zone)).join("") + "</select></label>" +
      '<label>设备<select name="device">' + opt("", "全部", f.device) + S.devices.map((d) => opt(d.id, d.name, f.device)).join("") + "</select></label>" +
      "</form></div>" +
      '<div class="kpis">' +
      kpi("设备利用率", util == null ? null : (util * 100).toFixed(1) + "%", util == null ? "不可计算 · 观测时长为 0" : "打印 " + hms(st.printing_ms / 1000) + " / 观测 " + hms(st.observed_ms / 1000), "printing_ms / observed_ms") +
      kpi("任务完成率", comp == null ? null : (comp * 100).toFixed(1) + "%", comp == null ? "不可计算 · 没有结束的任务" : "完成 " + st.completed_jobs + " · 取消 " + st.canceled_jobs) +
      kpi("耗材消耗", kg(st.consumed_mg) + "<small>kg</small>", "按挤出增量累计") +
      kpi("独立故障事件", st.fault_events, "按事件计，不按提醒计") +
      "</div>" +
      '<div class="charts">' +
      '<div class="chartbox"><h3>耗材消耗趋势 <small>每工艺小时 · kg</small></h3><div class="bars">' + (trend.length ? trend.map((t) => '<div class="bcol" title="' + t.label + " · " + kg(t.mg) + ' kg"><i style="height:' + ((t.mg / maxMg) * 100).toFixed(1) + '%"></i><span>' + t.label.slice(0, 2) + "</span></div>").join("") : '<div class="empty small">这段时间没有消耗记录</div>') + "</div></div>" +
      '<div class="chartbox"><h3>故障 TOP5 <small>独立事件数</small></h3>' + (st.top_faults.length ? '<div class="hbars">' + st.top_faults.map(([k, n]) => '<div class="hb"><span>' + esc(k) + '</span><i><b style="width:' + ((n / topMax) * 100).toFixed(1) + '%"></b></i><em>' + n + "</em></div>").join("") + "</div>" : '<div class="empty small">没有故障事件</div>') + "</div>" +
      '<div class="chartbox"><h3>区域利用率</h3><div class="hbars">' + zoneUtil.map((z) => '<div class="hb' + (z.u == null ? " is-na" : "") + '"><span>' + z.z + ' 区</span><i><b style="width:' + (z.u == null ? 0 : (z.u * 100).toFixed(1)) + '%"></b></i><em>' + (z.u == null ? "不可计算" : (z.u * 100).toFixed(1) + "%") + "</em></div>").join("") + "</div></div>" +
      '<div class="chartbox"><h3>任务终态</h3>' + (ended ? '<div class="split"><i class="sp-ok" style="flex:' + st.completed_jobs + '"></i><i class="sp-cancel" style="flex:' + st.canceled_jobs + '"></i></div><div class="split-legend"><span><i class="sp-ok"></i>完成 ' + st.completed_jobs + '</span><span><i class="sp-cancel"></i>取消 ' + st.canceled_jobs + "</span></div>" : '<div class="na-block">— 不可计算<small>筛选范围内没有结束的任务</small></div>') + "</div>" +
      "</div>";
  }

  // ------------------------------------------------------------------ rules
  function renderRules() {
    const bases = [1, 2, 3, 4];
    const row = (r) => {
      const isRate = r.kind === "RateOfChange";
      const isMg = r.unit === "mg";
      const thr = isRate ? r.rate_threshold_per_s / 100 : isMg ? r.threshold_value / 1000 : r.threshold_value / 100;
      const unit = isRate ? "℃/s" : isMg ? "g" : "℃";
      const rc = S.receipts.find((x) => x.rule_id === r.rule_id && x.device_id === r.device_id);
      return '<form class="rule" data-rule="' + r.rule_id + '" data-dev="' + r.device_id + '">' +
        '<div class="rule-name"><b>' + esc(r.name) + "</b><small>" + (r.device_id ? "单机覆盖 · " + F.dev(r.device_id).short : "全场默认") + " · v" + r.rule_version + " · " + F.SEV_ZH[r.severity] + "</small></div>" +
        '<label>' + (isRate ? "变化率" : r.trigger_below ? "低于" : "高于") + '<input name="thr" type="number" step="0.1" value="' + thr + '"><em>' + unit + "</em></label>" +
        (r.kind === "Sustained" ? '<label>持续<input name="dur" type="number" step="0.5" min="0" value="' + r.duration_ms / 1000 + '"><em>秒</em></label>' : '<label class="is-off">持续<input disabled value="—"><em></em></label>') +
        '<label>抑制窗<input name="win" type="number" step="1" min="0" value="' + r.suppression_window_ms / 1000 + '"><em>秒</em></label>' +
        '<span class="clock-tag ' + (r.clock === "Process" ? "is-proc" : "is-real") + '">' + (r.clock === "Process" ? "工艺钟" : "真实钟") + "</span>" +
        '<button class="btn btn-sm" type="submit">保存</button>' +
        (rc ? '<span class="rcpt rcpt-' + rc.status.toLowerCase() + '">' + esc(rc.detail) + "</span>" : '<span class="rcpt"></span>') +
        "</form>";
    };
    $("#v-rules").innerHTML = '<div class="vhead"><h1>告警规则</h1><div class="vtools"><span class="muted">保存成功后自下一条受理样本生效；失败保留旧值</span></div></div>' +
      bases.map((b) => {
        const def = S.rules.find((r) => r.rule_id === b && r.device_id === 0);
        const ovs = S.rules.filter((r) => r.rule_id === b && r.device_id !== 0);
        return '<div class="rule-group">' + row(def) + ovs.map(row).join("") +
          '<div class="add-ov"><select data-ovsel="' + b + '"><option value="">为某台设备加覆盖…</option>' + S.devices.filter((d) => !ovs.some((o) => o.device_id === d.id)).map((d) => '<option value="' + d.id + '">' + d.name + "</option>").join("") + "</select></div></div>";
      }).join("");
  }

  function renderVision() {
    $("#v-vision").innerHTML = '<div class="vhead"><h1>视觉异常识别 <small class="tag-opt">备选 ①</small></h1></div><div class="empty">' + icon("scan") + "<b>本阶段未纳入</b><span>是否纳入终版由项目方在 M2 结束前决定</span></div>";
  }

  // ------------------------------------------------------------------ demo script
  const CH = [
    { title: "百台启动", hint: "点「启动」：100 台虚拟设备分批握手，首拍到之前显示「待确认」。",
      enter() { goView("floor"); setMode("plan"); if (S.health.simulator_state !== "Stopped") F.stopNow(); },
      target: () => $('#life [data-life="start"]'),
      done: () => S.health.simulator_state === "RunningVerified" && S.devices.every((d) => d.seenBeat) },
    { title: "状态汇聚", hint: "四种状态各走一条通道，叠在一起也分得清。点 037 号机看详情。",
      enter() { goView("floor"); setMode("plan"); ui.sel = 0; updatePlan(); },
      target: () => tiles.get(37), done: () => ui.sel === 37 },
    { title: "故障注入", hint: "已切到 10×。给 037 注入「喷头超温」：先显示已发待核，回执到了才算执行。",
      enter() { goView("floor"); setMode("3d"); select(37); setTimeout(() => twin.focus(37), 780); if (S.speed !== 1000 && S.health.can_dispatch_command) F.dispatch("SetSpeedMultiplier", 0, { speed_multiplier_centi: 1000 }); },
      target: () => $('#insp-acts [data-inject="1"]'),
      done: () => S.alarms.some((e) => e.device_id === 37 && e.rule_id === 1 && e.run_batch_id === S.batch) },
    { title: "告警处置", hint: "先确认告警，再解除故障。确认和恢复是两件事，分开留痕。",
      enter() { ui.alarmTab = "open"; goView("alarms"); },
      target: () => { const e = S.alarms.find((x) => x.device_id === 37 && x.rule_id === 1 && !x.acknowledged); return e ? $('#v-alarms [data-ack="' + e.event_id + '"]') : $('#insp-acts [data-clear="1"]'); },
      done: () => !S.alarms.some((x) => x.device_id === 37 && x.rule_id === 1 && !x.acknowledged) && !(F.dev(37).fault & 1) },
    { title: "统计报表", hint: "利用率、完成率、耗材趋势、故障 TOP5。分母为 0 的写「不可计算」。",
      enter() { ui.stats = { batch: "all", zone: "all", device: "" }; goView("stats"); if (S.speed !== 100 && S.health.can_dispatch_command) F.dispatch("SetSpeedMultiplier", 0, { speed_multiplier_centi: 100 }); },
      target: () => $("#v-stats .kpis"), done: () => true },
  ];
  function renderScript() {
    const el = $("#script");
    if (ui.script < 0) {
      el.innerHTML = '<div class="sc-idle"><b>演示剧本</b><span>百台启动 → 状态汇聚 → 故障注入 → 告警处置 → 统计报表</span><button class="btn btn-accent btn-sm" data-sc="start">' + icon("play") + "开始</button></div>";
      $("#spot").hidden = true;
      return;
    }
    const ch = CH[ui.script];
    const done = ch.done();
    el.innerHTML = '<div class="sc-run"><ol class="sc-steps">' + CH.map((c, i) => '<li class="' + (i < ui.script ? "is-past" : i === ui.script ? "is-now" : "") + '"><button data-sc-go="' + i + '"><i>' + (i + 1) + "</i>" + c.title + "</button></li>").join("") + "</ol>" +
      '<div class="sc-ctl"><button class="btn btn-sm btn-quiet" data-sc="prev"' + (ui.script === 0 ? " disabled" : "") + ">上一步</button>" +
      '<button class="btn btn-sm ' + (done ? "btn-accent" : "") + '" data-sc="next">' + (ui.script === CH.length - 1 ? "完成" : "下一步") + "</button>" +
      '<button class="icon-btn" data-sc="exit" aria-label="退出剧本">' + icon("x") + "</button></div></div>";
  }
  function enterChapter(i) {
    ui.script = i;
    CH[i].enter();
    renderScript();
    $("#spot").hidden = false;
  }
  function spotLoop() {
    if (ui.script >= 0) {
      const ch = CH[ui.script];
      const t = ch.target && ch.target();
      const hole = $("#spot-hole"), coach = $("#coach");
      if (t && t.getBoundingClientRect().width) {
        const r = t.getBoundingClientRect();
        const p = 6;
        const last = ui.script === CH.length - 1;
        Object.assign(hole.style, { left: r.left - p + "px", top: r.top - p + "px", width: r.width + p * 2 + "px", height: r.height + p * 2 + "px", opacity: ch.done() && !last ? 0 : 1 });
        coach.style.opacity = ch.done() && !last ? 0 : 1;
        coach.innerHTML = "<b>" + (ui.script + 1) + " · " + ch.title + "</b><span>" + ch.hint + "</span>";
        const cw = 300, chh = coach.offsetHeight || 90;
        let left = Math.min(window.innerWidth - cw - 16, Math.max(16, r.left + r.width / 2 - cw / 2));
        let top = r.bottom + 14;
        if (top + chh > window.innerHeight - 60) top = r.top - chh - 14;
        top = Math.max(64, Math.min(top, window.innerHeight - 60 - chh));
        Object.assign(coach.style, { left: left + "px", top: top + "px", width: cw + "px" });
      }
    }
    requestAnimationFrame(spotLoop);
  }

  // ------------------------------------------------------------------ scenes, modal, toasts
  function renderScenes() {
    const h = S.health;
    const tg = (k, on, zh) => '<button class="scene' + (on ? " is-on" : "") + '" data-scene="' + k + '"><i></i>' + zh + "</button>";
    $("#scenes").innerHTML = "<h4>演示场景</h4>" +
      tg("ctrl", !h.ctrl_handshake_ready, "控制通道断开") + tg("data", !h.data_handshake_ready, "遥测通道断开") +
      tg("crash", h.simulator_state === "CrashedExited", "模拟器崩溃") + tg("storage", h.storage_degraded, "存储降级") +
      tg("ack", S.flags.dropNextAck, "下一条回执丢失") + tg("qfail", S.flags.failQueries, "历史查询失败");
  }
  function toast(text, tone) {
    const t = document.createElement("div");
    t.className = "toast tone-" + (tone || "info");
    t.textContent = text;
    $("#toasts").appendChild(t);
    requestAnimationFrame(() => t.classList.add("in"));
    setTimeout(() => { t.classList.remove("in"); setTimeout(() => t.remove(), 300); }, 3200);
  }
  function confirmEnd() {
    const m = $("#modal");
    m.hidden = false;
    m.innerHTML = '<div class="dialog" role="dialog" aria-modal="true" aria-labelledby="dlg-t"><h3 id="dlg-t">结束整场演示？</h3>' +
      "<p>正常停掉模拟器，结束批次 " + S.batch + "。</p>" +
      '<ul class="cmp"><li><b>结束整场演示</b>模拟器停止，批次结束</li><li><b>关闭窗口</b>驻留托盘，继续采集</li><li><b>只退出主控</b>模拟器继续跑，重开后续接</li></ul>' +
      '<div class="dlg-btns"><button class="btn btn-quiet" data-dlg="cancel">取消</button><button class="btn btn-danger" data-dlg="end">结束演示</button></div></div>';
    $('[data-dlg="cancel"]', m).focus();
  }

  // ------------------------------------------------------------------ events
  document.addEventListener("click", (e) => {
    if (ui.sceneOpen && !e.target.closest("#scenes, #btn-scenes")) { ui.sceneOpen = false; $("#scenes").hidden = true; }
    const t = e.target.closest("button, [data-goto]");
    if (!t) return;
    const ds = t.dataset;
    if (ds.view) goView(ds.view);
    if (ds.mode) setMode(ds.mode);
    if (ds.layer) setLayer(ds.layer);
    if (ds.order) { if (ui.mode !== "plan") setMode("plan"); setOrder(ds.order); }
    if (ds.filter) { ui.filter = ui.filter === ds.filter ? null : ds.filter; renderCensus(); updatePlan(); }
    if (t.classList.contains("tile")) select(Number(ds.id));
    if (ds.goto) { focusDevice(Number(ds.goto)); }
    if (ds.cam === "reset") twin.reset();
    if (ds.step) { let id = ui.sel + Number(ds.step); if (id < 1) id = 100; if (id > 100) id = 1; select(id); }
    if (ds.speed) { const rec = F.dispatch("SetSpeedMultiplier", 0, { speed_multiplier_centi: Number(ds.speed) }); toast(rec.lifecycle === "NotSent" ? "未发送：" + rec.status_detail : "倍速指令已发出 #" + rec.request.cmd_id, rec.lifecycle === "NotSent" ? "bad" : "info"); }
    if (ds.inject) { const rec = F.dispatch("InjectFault", ui.sel, { fault: Number(ds.inject) }); toast((rec.lifecycle === "NotSent" ? "未发送：" + rec.status_detail : "已发出 #" + rec.request.cmd_id + "，等回执"), rec.lifecycle === "NotSent" ? "bad" : "info"); renderInspector(); }
    if (ds.clear) { F.dispatch("ClearFault", ui.sel, { fault: Number(ds.clear) }); renderInspector(); }
    if (ds.insert !== undefined && t.hasAttribute("data-insert")) { ui.insertOpen = true; renderInspector(); }
    if (t.hasAttribute("data-insert-cancel")) { ui.insertOpen = false; renderInspector(); }
    if (ds.cancel) { F.dispatch("CancelJob", ui.sel, { job_id: ds.cancel }); renderInspector(); }
    if (ds.ack) { const r = F.acknowledge(ds.ack); if (r) toast(r.status === "Failed" ? "已确认，但写库失败" : "已确认（确认≠恢复）", r.status === "Failed" ? "bad" : "ok"); renderAll(); }
    if (ds.atab) { ui.alarmTab = ds.atab; renderAlarms(); }
    if (ds.asev) { ui.alarmSev = ds.asev; renderAlarms(); }
    if (ds.export === "alarms-view") alarmCsv(alarmRows(), ui.alarmTab + "-" + ui.alarmSev);
    if (ds.export === "history") {
      const f = ui.hist, rows = f.result.rows;
      if (f.type === "alarms") alarmCsv(rows, "query");
      else if (f.type === "history") csv("telemetry-history.csv", ["run_batch_id", "device_id", "sample_seq", "sample_real_utc_ms", "process_time_ms", "hotend_temperature_centi_c", "bed_temperature_centi_c"], rows.map((h) => [h.run_batch_id, h.device_id, h.sample_seq, h.real, h.process, h.hot, h.bed == null ? "" : h.bed]));
      else if (f.type === "commands") csv("commands.csv", ["run_batch_id", "cmd_id", "device_id", "cmd_type", "lifecycle", "exec_status", "archive_status", "state_summary"], rows.map((c) => [c.run_batch_id, c.request.cmd_id, c.request.device_id, c.request.cmd_type, c.lifecycle, c.exec_status, c.archive_status, c.evidence ? c.evidence.state_summary : ""]));
      else csv("tasks.csv", ["run_batch_id", "device_id", "job_id", "state", "ended_utc_ms"], rows.map((t) => [t.run_batch_id, t.device_id, t.job_id, t.state, t.ended_utc_ms]));
    }
    if (t.hasAttribute("data-hq")) runHistory();
    if (ds.life === "start") { F.start(); toast("启动模拟器：100 台分批握手", "info"); renderAll(); }
    if (ds.life === "recover") { F.recover(); toast("一键恢复：重新拉起模拟器，开新批次", "info"); renderAll(); }
    if (ds.life === "end") confirmEnd();
    if (ds.dlg === "cancel") $("#modal").hidden = true;
    if (ds.dlg === "end") { $("#modal").hidden = true; F.endDemo(); renderAll(); }
    if (t.id === "btn-theme") {
      const next = document.documentElement.dataset.theme === "dark" ? "light" : "dark";
      document.documentElement.dataset.theme = next;
      try { localStorage.setItem("fdm-theme", next); } catch (err) {}
      twin.theme(); renderTop();
    }
    if (t.id === "btn-scenes") { e.stopPropagation(); ui.sceneOpen = !ui.sceneOpen; $("#scenes").hidden = !ui.sceneOpen; renderScenes(); const r = t.getBoundingClientRect(); Object.assign($("#scenes").style, { top: r.bottom + 8 + "px", right: window.innerWidth - r.right + "px" }); }
    if (ds.scene) {
      const h = S.health;
      if (ds.scene === "ctrl") F.setLink("ctrl", !h.ctrl_handshake_ready);
      if (ds.scene === "data") F.setLink("data", !h.data_handshake_ready);
      if (ds.scene === "crash") { if (h.simulator_state !== "CrashedExited") F.crash(); }
      if (ds.scene === "storage") F.setStorage(!h.storage_degraded);
      if (ds.scene === "ack") S.flags.dropNextAck = !S.flags.dropNextAck;
      if (ds.scene === "qfail") S.flags.failQueries = !S.flags.failQueries;
      renderScenes(); renderAll();
    }
    if (ds.sc === "start") enterChapter(0);
    if (ds.sc === "next") { if (ui.script < CH.length - 1) enterChapter(ui.script + 1); else { ui.script = -1; renderScript(); } }
    if (ds.sc === "prev" && ui.script > 0) enterChapter(ui.script - 1);
    if (ds.sc === "exit") { ui.script = -1; renderScript(); }
    if (ds.scGo) enterChapter(Number(ds.scGo));
  });

  document.addEventListener("submit", (e) => {
    e.preventDefault();
    const f = e.target;
    if (f.id === "ins-form") {
      const fd = new FormData(f);
      F.dispatch("InsertJob", ui.sel, { total_layers: Number(fd.get("layers")), layer_duration_s: Number(fd.get("sec")), estimated_filament_mg: Number(fd.get("g")) * 1000 });
      ui.insertOpen = false; renderInspector();
    }
    if (f.id === "hist-form") runHistory();
    if (f.classList.contains("rule")) {
      const base = Number(f.dataset.rule), devId = Number(f.dataset.dev);
      const cur = F.ruleFor(base, devId);
      const fd = new FormData(f);
      const thr = Number(fd.get("thr"));
      const patch = {};
      if (cur.kind === "RateOfChange") patch.rate_threshold_per_s = Math.round(thr * 100);
      else if (cur.unit === "mg") patch.threshold_value = Math.round(thr * 1000);
      else patch.threshold_value = Math.round(thr * 100);
      if (fd.get("dur") != null) patch.duration_ms = Math.round(Number(fd.get("dur")) * 1000);
      patch.suppression_window_ms = Math.round(Number(fd.get("win")) * 1000);
      F.updateRule(base, devId, patch);
      renderRules();
    }
  });
  document.addEventListener("change", (e) => {
    const f = e.target.form;
    if (f && f.id === "hist-form") { const fd = new FormData(f); Object.assign(ui.hist, { type: fd.get("type"), device: fd.get("device"), range: fd.get("range"), batch: fd.get("batch"), severity: fd.get("severity") || "all" }); if (e.target.name === "type") { ui.hist.ran = false; renderHistory(); } }
    if (f && f.id === "stats-form") { const fd = new FormData(f); Object.assign(ui.stats, { batch: fd.get("batch"), zone: fd.get("zone"), device: fd.get("device") }); renderStats(); }
    if (e.target.dataset.ovsel) { const id = Number(e.target.value); if (id) { const base = Number(e.target.dataset.ovsel); F.updateRule(base, id, {}); renderRules(); } }
  });
  document.addEventListener("keydown", (e) => {
    if (e.target.matches("input, select, textarea")) return;
    if (e.key === "Escape") { $("#modal").hidden = true; ui.sceneOpen = false; $("#scenes").hidden = true; }
    if (ui.script >= 0 && (e.key === "ArrowRight" || e.key === "PageDown")) { if (ui.script < CH.length - 1) enterChapter(ui.script + 1); }
    if (ui.script >= 0 && (e.key === "ArrowLeft" || e.key === "PageUp") && ui.script > 0) enterChapter(ui.script - 1);
  });

  F.on((type, payload) => {
    if (type === "alarm" && payload.phase === "Active" && payload.severity === "Critical" && !payload._spot && payload.run_batch_id === S.batch) { payload._spot = true; spotlightFault(payload.device_id); }
    if (type === "command" && payload.lifecycle === "Concluded" && payload.status_detail !== "已发出，等回执") {
      const p = payload;
      if (p.has_evidence && !p._toasted) { p._toasted = true; toast(F.CMD_ZH[p.request.cmd_type] + " #" + p.request.cmd_id + " · " + F.EXEC_ZH[p.exec_status], p.exec_status === "Executed" ? "ok" : "bad"); }
    }
    if (type === "command" && payload.lifecycle === "UnknownStopped" && !payload._toasted) { payload._toasted = true; toast("#" + payload.request.cmd_id + " 结果未知，停止自动对账", "bad"); }
    if (type === "receipt" && payload.status !== "Pending") toast(payload.detail, payload.status === "Committed" ? "ok" : "bad");
    if (type === "receipt" || type === "rules") { if (ui.view === "rules") renderRules(); }
    if (type === "command") { if (ui.view === "commands") renderCommands(); renderInspector(); }
    if (type === "lifecycle") { renderAll(); if (payload === "stopped") toast("演示已结束，数据已落盘", "ok"); }
  });

  function renderAll() {
    renderTop(); renderRail(); renderCensus(); updatePlan(); renderZones(); renderInspector();
    if (ui.view === "alarms") renderAlarms();
    if (ui.view === "commands") renderCommands();
  }

  // ------------------------------------------------------------------ boot
  twin = window.Twin($("#twin"), { devices: () => S.devices, select: (id) => { select(id); twin.focus(id); }, hover: (id, x, y) => showPeek(id, x, y) });
  $("#plan").addEventListener("mousemove", (e) => { const t = e.target.closest(".tile"); showPeek(t ? Number(t.dataset.id) : 0, e.clientX, e.clientY); });
  $("#plan").addEventListener("mouseleave", () => showPeek(0));
  buildPlan();
  setLayer("none");
  setOrder("space");
  document.body.dataset.mode = "";
  const params = new URLSearchParams(location.search);
  setMode(params.has("safe-2d") ? "plan" : "3d");
  if (params.has("safe-2d")) { twin.snapPlan(); $("#plan").classList.add("show"); $("#twin").classList.add("fade"); $('#seg-mode [data-mode="3d"]').disabled = true; $('#seg-mode [data-mode="3d"]').title = "安全 2D 模式（--safe-2d）"; }
  twin.select(ui.sel);
  renderAll(); renderLegend(); renderScript();
  requestAnimationFrame(spotLoop);
  let lastAlarmRender = 0;
  setInterval(() => {
    F.tick();
    renderTop(); renderCensus(); updatePlan(); renderZones(); renderInspector(); renderRail();
    twin.redraw();
    if (ui.order === "issue" && ui.mode === "plan" && S.now - lastAlarmRender > 4000) { layoutPlan(); lastAlarmRender = S.now; }
    if (ui.view === "alarms" && !document.activeElement.closest("#v-alarms")) renderAlarms();
    if (ui.view === "commands") renderCommands();
    if (ui.script >= 0) renderScript();
  }, 1000);
})();
