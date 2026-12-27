/*
 * Workshop twin on a plain 2D canvas: orthographic camera, painter's algorithm, no WebGL,
 * no third-party engine. Pitch 90 degrees is the exact floor plan, so 3D -> 2D is one camera move.
 */
(function () {
  "use strict";
  const PITCH_MIN = 0.42, PITCH_MAX = Math.PI / 2;
  const SP = 2.5, ZGAP = 3.4, BOX = 1.5, H = 1.7;

  function Twin(canvas, hooks) {
    const ctx = canvas.getContext("2d");
    const cam = { yaw: -0.62, pitch: 0.78, zoom: 1, panX: 0, panY: 0 };
    const target = { yaw: cam.yaw, pitch: cam.pitch };
    let anim = null, dirty = true, w = 0, h = 0, dpr = 1, colors = {}, layer = "none", hoverId = 0;
    let selected = 0, hatch = null, drag = null, onArrive = null, spot = null;
    const LX = -0.55, LZ = -0.83; // light from back-left, fixed in world space
    const NORM = [[0, -1], [1, 0], [0, 1], [-1, 0]];

    const zoneSize = 5 * SP;
    const worldW = 2 * zoneSize + ZGAP, worldD = 2 * zoneSize + ZGAP;
    const pos = (d) => {
      const zx = d.zone === "B" || d.zone === "D" ? 1 : 0;
      const zy = d.zone === "C" || d.zone === "D" ? 1 : 0;
      return {
        x: zx * (zoneSize + ZGAP) + d.col * SP + SP / 2 - worldW / 2,
        z: zy * (zoneSize + ZGAP) + d.row * SP + SP / 2 - worldD / 2,
      };
    };

    function readColors() {
      const cs = getComputedStyle(document.documentElement);
      const g = (n) => cs.getPropertyValue(n).trim();
      colors = {
        canvas: g("--canvas"), surface: g("--surface"), sunk: g("--surface-sunk"), line: g("--line"), lineStrong: g("--line-strong"),
        ink: g("--ink"), ink2: g("--ink-2"), ink3: g("--ink-3"), accent: g("--accent"),
        printing: g("--printing"), printingFill: g("--printing-fill"), idle: g("--idle"), paused: g("--paused"), pausedFill: g("--paused-fill"),
        offline: g("--offline"), stale: g("--stale"), fault: g("--fault"), info: g("--info"), warning: g("--warning"), critical: g("--critical"),
        dark: document.documentElement.dataset.theme === "dark",
      };
      const pc = document.createElement("canvas");
      pc.width = pc.height = 8;
      const p = pc.getContext("2d");
      p.strokeStyle = colors.stale; p.globalAlpha = 0.75; p.lineWidth = 1;
      p.beginPath(); p.moveTo(0, 8); p.lineTo(8, 0); p.stroke();
      hatch = ctx.createPattern(pc, "repeat");
      dirty = true;
    }

    function resize() {
      const r = canvas.getBoundingClientRect();
      dpr = Math.min(2, window.devicePixelRatio || 1);
      w = r.width; h = r.height;
      canvas.width = Math.round(w * dpr); canvas.height = Math.round(h * dpr);
      dirty = true;
    }

    function scale() {
      const fit = Math.min(w / (worldW * 1.06), h / (worldD * (0.5 + 0.5 * Math.sin(cam.pitch)) * 1.12 + 6));
      return fit * cam.zoom;
    }

    function project(x, y, z) {
      const c = Math.cos(cam.yaw), s = Math.sin(cam.yaw);
      const xr = x * c - z * s, zr = x * s + z * c;
      const sp = Math.sin(cam.pitch), cp = Math.cos(cam.pitch);
      const k = scale();
      return {
        x: w / 2 + cam.panX + xr * k,
        y: h / 2 + cam.panY + (zr * sp - y * cp) * k + (1 - sp) * k * 1.2,
        d: zr * cp + y * sp,
      };
    }

    function poly(pts, fill, stroke, alpha) {
      ctx.beginPath();
      pts.forEach((p, i) => (i ? ctx.lineTo(p.x, p.y) : ctx.moveTo(p.x, p.y)));
      ctx.closePath();
      if (fill) { ctx.globalAlpha = alpha == null ? 1 : alpha; ctx.fillStyle = fill; ctx.fill(); }
      if (stroke) { ctx.globalAlpha = Math.min(1, (alpha == null ? 1 : alpha) + 0.2); ctx.strokeStyle = stroke; ctx.stroke(); }
      ctx.globalAlpha = 1;
    }

    function mix(hex, other, t) {
      const p = (c) => { const v = c.replace("#", ""); return [0, 2, 4].map((i) => parseInt(v.substr(i, 2), 16)); };
      const a = p(hex), b = p(other);
      return "#" + a.map((v, i) => Math.round(v + (b[i] - v) * t).toString(16).padStart(2, "0")).join("");
    }

    function floorCircle(x, z, r, from, to) {
      const pts = [];
      const n = 40;
      for (let i = 0; i <= n; i++) {
        const a = from + (to - from) * (i / n);
        pts.push(project(x + Math.cos(a) * r, 0.01, z + Math.sin(a) * r));
      }
      return pts;
    }

    function heatColor(t) {
      t = Math.max(0, Math.min(1, t));
      if (t < 0.5) return mix(colors.sunk, colors.warning, t * 2);
      return mix(colors.warning, colors.fault, (t - 0.5) * 2);
    }

    function draw() {
      if (!w) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);
      ctx.lineJoin = "round";
      const devices = hooks.devices();

      // floor per zone
      ["A", "B", "C", "D"].forEach((zn, zi) => {
        const zx = zi % 2, zy = Math.floor(zi / 2);
        const x0 = zx * (zoneSize + ZGAP) - worldW / 2 - 0.5, z0 = zy * (zoneSize + ZGAP) - worldD / 2 - 0.5;
        const x1 = x0 + zoneSize + 1, z1 = z0 + zoneSize + 1;
        ctx.lineWidth = 1;
        poly([project(x0, 0, z0), project(x1, 0, z0), project(x1, 0, z1), project(x0, 0, z1)], colors.sunk, colors.line);
        ctx.strokeStyle = colors.line; ctx.globalAlpha = 0.55; ctx.beginPath();
        for (let i = 1; i < 5; i++) {
          const a = project(x0 + 0.5 + i * SP, 0, z0), b = project(x0 + 0.5 + i * SP, 0, z1);
          const c = project(x0, 0, z0 + 0.5 + i * SP), e = project(x1, 0, z0 + 0.5 + i * SP);
          ctx.moveTo(a.x, a.y); ctx.lineTo(b.x, b.y); ctx.moveTo(c.x, c.y); ctx.lineTo(e.x, e.y);
        }
        ctx.stroke(); ctx.globalAlpha = 1;
        const lp = project(x0 + 0.2, 0, z0 - 0.9);
        ctx.fillStyle = colors.ink3;
        ctx.font = "600 " + Math.max(11, Math.round(scale() * 0.55)) + "px " + getComputedStyle(document.body).getPropertyValue("--font-serif");
        ctx.fillText(zn + " 区", lp.x, lp.y);
      });

      // heat / refill layers on the floor
      const k = scale();
      const now = performance.now();
      const spotOn = spot && now < spot.until;
      // soft contact shadows, one blurred pass
      ctx.save();
      ctx.filter = "blur(" + Math.max(2, k * 0.28).toFixed(1) + "px)";
      ctx.fillStyle = colors.dark ? "rgba(0,0,0,0.55)" : "rgba(70,50,30,0.20)";
      ctx.beginPath();
      for (const d of devices) {
        const p = pos(d), r = 0.82, ox = -LX * 0.75, oz = -LZ * 0.75;
        const q = [project(p.x - r + ox, 0, p.z - r + oz), project(p.x + r + ox, 0, p.z - r + oz), project(p.x + r + ox, 0, p.z + r + oz), project(p.x - r + ox, 0, p.z + r + oz)];
        ctx.moveTo(q[0].x, q[0].y); q.slice(1).forEach((pt) => ctx.lineTo(pt.x, pt.y)); ctx.closePath();
      }
      ctx.fill();
      ctx.restore();
      // fault glow on the floor
      for (const d of devices) {
        if (!d.vis.sample.fault_mask) continue;
        const p = pos(d);
        poly(floorCircle(p.x, p.z, 1.75, 0, Math.PI * 2), colors.fault, null, 0.14 + 0.08 * Math.sin(now / 420));
      }
      for (const d of devices) {
        const p = pos(d);
        const v = d.vis;
        if (layer === "heat") {
          const hot = v.sample.hotend_temperature_centi_c;
          const t = (hot - 2500) / (28500 - 2500);
          const r = SP / 2;
          poly([project(p.x - r, 0.005, p.z - r), project(p.x + r, 0.005, p.z - r), project(p.x + r, 0.005, p.z + r), project(p.x - r, 0.005, p.z + r)], heatColor(t), null, v.offline ? 0.25 : 0.85);
        }
        if (layer === "refill") {
          const s = v.sample;
          const frac = Math.max(0, Math.min(1, s.filament_remaining_mg / 2000000));
          const mins = s.material_flow_mg_per_min > 0 ? (s.filament_remaining_mg - 500000) / s.material_flow_mg_per_min : Infinity;
          const soon = mins < 30;
          ctx.lineWidth = Math.max(1.5, k * 0.12);
          ctx.strokeStyle = colors.line;
          ctx.beginPath(); floorCircle(p.x, p.z, 1.12, 0, Math.PI * 2).forEach((q, i) => (i ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y))); ctx.stroke();
          ctx.strokeStyle = s.filament_remaining_mg < 500000 ? colors.fault : soon ? colors.warning : colors.ink3;
          if (soon) ctx.globalAlpha = 0.55 + 0.45 * Math.abs(Math.sin(performance.now() / 380));
          ctx.beginPath(); floorCircle(p.x, p.z, 1.12, -Math.PI / 2, -Math.PI / 2 + frac * Math.PI * 2).forEach((q, i) => (i ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y))); ctx.stroke();
          ctx.globalAlpha = 1;
        }
        if (d.id === selected) {
          const pulse = Math.sin(now / 520);
          poly(floorCircle(p.x, p.z, 1.5, 0, Math.PI * 2), colors.accent, null, 0.12);
          ctx.lineWidth = 2.5; ctx.strokeStyle = colors.accent;
          ctx.beginPath(); floorCircle(p.x, p.z, 1.36 + 0.08 * pulse, 0, Math.PI * 2).forEach((q, i) => (i ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y))); ctx.stroke();
          ctx.lineWidth = 1; ctx.globalAlpha = 0.35 - 0.2 * pulse;
          ctx.beginPath(); floorCircle(p.x, p.z, 1.7 + 0.12 * pulse, 0, Math.PI * 2).forEach((q, i) => (i ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y))); ctx.stroke();
          ctx.globalAlpha = 1;
        }
      }

      // printers, far to near
      const order = devices.map((d) => ({ d, p: pos(d) })).map((o) => Object.assign(o, { depth: project(o.p.x, 0, o.p.z).d })).sort((a, b) => a.depth - b.depth);
      const overlays = [];
      for (const { d, p } of order) {
        const v = d.vis, s = v.sample;
        const r = BOX / 2;
        const off = v.offline;
        const stale = v.data_stale;
        const st = s.device_state;
        const prog = st === "Printing" || st === "Paused" || st === "Stopping" || (s.fault_mask && s.field_states.Progress === "Valid") ? s.progress_centi_pct / 10000 : 0;
        const fillCol = mix(st === "Paused" || st === "Stopping" ? colors.paused : colors.printing, colors.surface, colors.dark ? 0.18 : 0.2);
        const shell = colors.surface;
        const corners = (y) => [project(p.x - r, y, p.z - r), project(p.x + r, y, p.z - r), project(p.x + r, y, p.z + r), project(p.x - r, y, p.z + r)];
        const bot = corners(0), top = corners(H), mid = corners(H * prog);
        const alpha = (off ? 0.42 : 1) * (spotOn && d.id !== spot.id ? 0.22 : 1);
        ctx.lineWidth = 1;
        const sides = [[0, 1], [1, 2], [2, 3], [3, 0]].map(([a, b]) => ({ a, b, dd: (bot[a].d + bot[b].d) / 2 })).sort((x, y) => x.dd - y.dd);
        if (off) ctx.setLineDash([3, 3]);
        for (const sd of sides) {
          const face = [bot[sd.a], bot[sd.b], top[sd.b], top[sd.a]];
          const n = NORM[sd.a];
          const t = 0.03 + 0.3 * (1 - Math.max(0, n[0] * LX + n[1] * LZ));
          poly(face, mix(shell.startsWith("#") ? shell : "#FAF7F1", colors.dark ? "#000000" : "#6b5a44", colors.dark ? t * 0.55 : t), off ? colors.offline : colors.lineStrong, alpha);
          if (prog > 0) {
            const band = [bot[sd.a], bot[sd.b], mid[sd.b], mid[sd.a]];
            poly(band, mix(fillCol, colors.dark ? "#000000" : "#2b2418", t * 0.8), null, (off ? 0.3 : 0.92) * (spotOn && d.id !== spot.id ? 0.22 : 1));
          }
          if (stale) { poly(face, hatch, null, 0.9); }
        }
        const topCol = off ? colors.offline : st === "Printing" ? mix(colors.printing, "#ffffff", colors.dark ? 0.1 : 0.55) : st === "Paused" || st === "Stopping" ? mix(colors.paused, "#ffffff", 0.5) : mix(colors.idle, "#ffffff", colors.dark ? 0.05 : 0.6);
        poly(top, topCol, off ? colors.offline : colors.lineStrong, alpha);
        if (stale) poly(top, hatch, null, 0.9);
        ctx.setLineDash([]);
        const head = project(p.x, H, p.z);
        if (s.fault_mask) overlays.push({ kind: "beacon", d, base: head, top: project(p.x, H + 2.6, p.z) });
        if (v.unacknowledged_count) overlays.push({ kind: "badge", d, at: project(p.x - r, H + 0.25, p.z - r) });
        if (d.id === selected || d.id === hoverId) overlays.push({ kind: "label", d, at: project(p.x, H + (s.fault_mask ? 2.9 : 0.6), p.z), strong: d.id === selected });
        d._screen = head;
      }

      // overlays never desaturate: beacons, badges, labels
      for (const o of overlays) {
        if (o.kind === "beacon") {
          const g = ctx.createLinearGradient(o.base.x, o.base.y, o.top.x, o.top.y);
          g.addColorStop(0, colors.fault); g.addColorStop(1, "rgba(0,0,0,0)");
          const bw = Math.max(3, k * 0.32);
          ctx.fillStyle = g; ctx.globalAlpha = 0.9;
          ctx.fillRect(o.base.x - bw / 2, o.top.y, bw, o.base.y - o.top.y);
          ctx.globalAlpha = 1;
          ctx.beginPath(); ctx.arc(o.base.x, o.base.y, Math.max(3, k * 0.22), 0, Math.PI * 2); ctx.fillStyle = colors.fault; ctx.fill();
        }
      }
      for (const o of overlays) if (o.kind === "badge") drawBadge(o.at.x, o.at.y, o.d.vis, Math.max(7, k * 0.36));
      for (const o of overlays) if (o.kind === "label") drawLabel(o.at.x, o.at.y, o.d, o.strong);
      // a thin lead from the selected machine to the detail panel on the right
      const sd = devices.find((x) => x.id === selected);
      if (sd && sd._screen && cam.pitch < 1.45 && !anim) {
        const a = sd._screen, bx = w - 2, by = 56;
        ctx.save();
        ctx.strokeStyle = colors.accent; ctx.globalAlpha = 0.45; ctx.lineWidth = 1; ctx.setLineDash([2, 4]);
        ctx.beginPath(); ctx.moveTo(a.x, a.y - 34); ctx.bezierCurveTo(a.x + (bx - a.x) * 0.5, a.y - 80, bx - 60, by, bx, by); ctx.stroke();
        ctx.setLineDash([]); ctx.globalAlpha = 0.8; ctx.fillStyle = colors.accent;
        ctx.beginPath(); ctx.arc(bx - 2, by, 2.5, 0, Math.PI * 2); ctx.fill();
        ctx.restore();
      }
    }

    function drawBadge(x, y, v, r) {
      const sev = v.highest_unacknowledged;
      const col = sev === "Critical" ? colors.critical : sev === "Warning" ? colors.warning : colors.info;
      ctx.fillStyle = col; ctx.strokeStyle = colors.surface; ctx.lineWidth = 1.5;
      ctx.beginPath();
      if (sev === "Critical") { ctx.moveTo(x, y - r); ctx.lineTo(x + r, y); ctx.lineTo(x, y + r); ctx.lineTo(x - r, y); }
      else if (sev === "Warning") { ctx.moveTo(x, y - r); ctx.lineTo(x + r * 0.95, y + r * 0.75); ctx.lineTo(x - r * 0.95, y + r * 0.75); }
      else ctx.arc(x, y, r * 0.85, 0, Math.PI * 2);
      ctx.closePath(); ctx.fill(); ctx.stroke();
      ctx.fillStyle = "#fff"; ctx.font = "700 " + Math.round(r * 1.05) + "px system-ui"; ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillText(String(v.unacknowledged_count), x, y + (sev === "Warning" ? r * 0.22 : 0.5));
      ctx.textAlign = "start"; ctx.textBaseline = "alphabetic";
    }

    function drawLabel(x, y, d, strong) {
      ctx.font = "600 12px " + getComputedStyle(document.body).getPropertyValue("--font-sans");
      const text = d.short + "  " + (d.vis.offline ? "离线" : window.Fleet.STATE_ZH[d.vis.sample.device_state]);
      const tw = ctx.measureText(text).width + 16;
      const bx = x - tw / 2, by = y - 30;
      ctx.fillStyle = colors.surface; ctx.strokeStyle = strong ? colors.accent : colors.lineStrong; ctx.lineWidth = strong ? 1.5 : 1;
      ctx.beginPath(); ctx.roundRect(bx, by, tw, 22, 6); ctx.fill(); ctx.stroke();
      ctx.fillStyle = colors.ink; ctx.fillText(text, bx + 8, by + 15);
    }

    function frame(t) {
      if (anim) {
        const k = Math.min(1, (t - anim.t0) / anim.dur);
        const e = 1 - Math.pow(1 - k, 3);
        cam.yaw = anim.from.yaw + (anim.to.yaw - anim.from.yaw) * e;
        cam.pitch = anim.from.pitch + (anim.to.pitch - anim.from.pitch) * e;
        cam.zoom = anim.from.zoom + (anim.to.zoom - anim.from.zoom) * e;
        cam.panX = anim.from.panX + ((anim.to.panX || 0) - anim.from.panX) * e; cam.panY = anim.from.panY + ((anim.to.panY || 0) - anim.from.panY) * e;
        dirty = true;
        if (k >= 1) { anim = null; if (onArrive) { const f = onArrive; onArrive = null; f(); } }
      }
      if (layer === "refill" || selected || hooks.devices().some((d) => d.vis.sample.fault_mask) || (spot && t < spot.until + 300)) dirty = true;
      if (dirty) { draw(); dirty = false; }
      requestAnimationFrame(frame);
    }

    function pick(mx, my) {
      let best = null, bd = 30 * 30;
      for (const d of hooks.devices()) {
        if (!d._screen) continue;
        const dx = d._screen.x - mx, dy = d._screen.y + scale() * 0.5 - my;
        const dd = dx * dx + dy * dy;
        if (dd < bd) { bd = dd; best = d; }
      }
      return best;
    }

    canvas.addEventListener("pointerdown", (e) => { drag = { x: e.clientX, y: e.clientY, yaw: cam.yaw, pitch: cam.pitch, moved: false, pan: e.shiftKey || e.button === 1 || e.button === 2, px: cam.panX, py: cam.panY }; canvas.setPointerCapture(e.pointerId); });
    canvas.addEventListener("pointermove", (e) => {
      const r = canvas.getBoundingClientRect();
      if (drag) {
        const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
        if (Math.abs(dx) + Math.abs(dy) > 3) drag.moved = true;
        if (drag.pan) { cam.panX = drag.px + dx; cam.panY = drag.py + dy; }
        else { cam.yaw = drag.yaw + dx * 0.008; cam.pitch = Math.max(PITCH_MIN, Math.min(PITCH_MAX - 0.02, drag.pitch + dy * 0.006)); }
        dirty = true;
        return;
      }
      const d = pick(e.clientX - r.left, e.clientY - r.top);
      const id = d ? d.id : 0;
      if (id !== hoverId) { hoverId = id; dirty = true; canvas.style.cursor = id ? "pointer" : "grab"; }
      if (hooks.hover) hooks.hover(id, e.clientX, e.clientY);
    });
    canvas.addEventListener("pointerup", (e) => {
      const r = canvas.getBoundingClientRect();
      if (drag && !drag.moved) { const d = pick(e.clientX - r.left, e.clientY - r.top); if (d) hooks.select(d.id); }
      drag = null;
    });
    canvas.addEventListener("pointerleave", () => { if (hoverId) { hoverId = 0; dirty = true; } if (hooks.hover) hooks.hover(0); });
    canvas.addEventListener("contextmenu", (e) => e.preventDefault());
    canvas.addEventListener("wheel", (e) => { e.preventDefault(); cam.zoom = Math.max(0.6, Math.min(3.2, cam.zoom * (e.deltaY > 0 ? 0.92 : 1.08))); dirty = true; }, { passive: false });

    new ResizeObserver(resize).observe(canvas);
    resize(); readColors();
    requestAnimationFrame(frame);

    return {
      redraw() { dirty = true; },
      theme() { readColors(); },
      select(id) { selected = id; dirty = true; },
      layer(l) { layer = l; dirty = true; },
      reset() { cam.panX = 0; cam.panY = 0; this.toView(); },
      toPlan(cb) {
        anim = { t0: performance.now(), dur: matchMedia("(prefers-reduced-motion: reduce)").matches ? 1 : 720, from: Object.assign({}, cam), to: { yaw: 0, pitch: PITCH_MAX, zoom: 1 } };
        onArrive = cb;
      },
      toView(cb) {
        anim = { t0: performance.now(), dur: matchMedia("(prefers-reduced-motion: reduce)").matches ? 1 : 720, from: Object.assign({}, cam), to: { yaw: -0.62, pitch: 0.78, zoom: 1 } };
        onArrive = cb;
      },
      snapPlan() { Object.assign(cam, { yaw: 0, pitch: PITCH_MAX, zoom: 1, panX: 0, panY: 0 }); dirty = true; },
      focus(id, cb) {
        const d = hooks.devices().find((x) => x.id === id);
        if (!d || !w) return;
        const p = pos(d);
        const save = Object.assign({}, cam);
        const to = { yaw: cam.pitch > 1.45 ? -0.62 : cam.yaw, pitch: cam.pitch > 1.45 ? 0.78 : cam.pitch, zoom: 1.9 };
        Object.assign(cam, to, { panX: 0, panY: 0 });
        const q = project(p.x, H * 0.6, p.z);
        Object.assign(cam, save);
        to.panX = w * 0.46 - q.x; to.panY = h * 0.55 - q.y;
        anim = { t0: performance.now(), dur: matchMedia("(prefers-reduced-motion: reduce)").matches ? 1 : 820, from: Object.assign({}, cam), to };
        onArrive = cb || null;
      },
      spotlight(id, ms) { spot = { id, until: performance.now() + (ms || 1400) }; dirty = true; },
    };
  }

  window.Twin = Twin;
})();
