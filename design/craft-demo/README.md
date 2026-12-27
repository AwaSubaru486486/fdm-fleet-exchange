# FDM-Fleet Stage-1 Craft Interaction & Spatial Motion Demo

> **Scope & Honesty Notice**: This directory holds a standalone, offline HTML/WebGL/CSS interaction and motion prototype driven entirely by local simulated data. It makes zero network calls, does not connect to the real C++ backend (`fdm_simulator` / `fdm_server` / `fdm_data`), and does **not** represent `M1`–`M5` completion. It exists as an interactive visual & choreography reference for reviewing spatial transitions, 3D camera feel, 2D `100 ⇄ 25` expansion, and anti-clutter layout before Qt 6.12 Quick / Quick 3D (`05`) production UI implementation.

## Directory Contents

- `index.html` — Full readable source (~118 KB, no inline base64 font blob so reviewers and AI agents can read every line cleanly).
- `fonts/NotoSerifSC-SemiBold.subset.woff` — Title glyph subset (SIL Open Font License 1.1), matching the stage-1 visual baseline.
- `shots/` — Reference renders at `1600×900`:
  - `01-3d-panorama-dark-1600.png` — Default ~37° stereoscopic 3D panorama (Obsidian Dark).
  - `02-3d-panorama-light-1600.png` — Synchronized daylight lighting & material theme (Alabaster Light).
  - `03-3d-zenith-dark-1600.png` — True-perspective straight overhead zenith view (pixel-registered to 2D).
  - `04-2d-100-dark-1600.png` — 100-device 4-zone 2D plan (Dark, ~1.62:1 landscape tiles).
  - `05-2d-100-light-1600.png` — 100-device 4-zone 2D plan (Light).
  - `06-2d-25-dark-1600.png` — 25-device single-zone spatial FLIP expansion (Zone B).

## Implemented Interaction & Choreography Decisions

1. **True Perspective Only + Straight Overhead Reset**
   - No perspective/orthographic projection toggle; all 3D views keep true perspective.
   - Uses a fixed yaw-oriented camera basis (`M4.viewFromRig`) so straight overhead (`pitch = π/2`) has zero Euler gimbal flip.
   - Clicking `3D 车间` while already in 3D ascends smoothly and stops at straight overhead perspective (`yaw = 0`, `pitch = π/2`).
2. **Pixel-Registered 3D ↔ 2D Shared Coordinate Table**
   - Both 3D and 2D share one world table (`CELL_X = 2.12`, `CELL_Z = 1.36`, `ZONE_MX = 0.34`, `ZONE_MT = 0.66`, `ZONE_MB = 0.28`, `AISLE_X = 0.72`, `AISLE_Z = 0.60`), preserving ~1.45:1 full-stage framing and ~1.62:1 landscape tiles while keeping 3D printers at undistorted `1:1:1` geometry with right-side filament spool bays.
   - Exact overhead distance `dTop = stageH / (2 * pxPerUnit * tan(FOV/2))` plus half-gap CSS grid compensation registers all 100 2D tile centers to all 100 3D floor base centers (`≤ 0.5 CSS px`).
   - `3D → 平面`: align to overhead → soften 3D bodies keeping floor footprints aligned → cross-fade into 100-device 2D.
   - `平面 → 3D`: collapse from 25 to 100 if expanded → fade out 2D revealing aligned overhead 3D → rotate and descend to ~37° panorama.
3. **2D `100 ⇄ 25` Dedicated Outer-Frame Hit-Band**
   - Hovering a zone's outer frame scales it subtly (`1.012×`) inside reserved aisle margins with zero overlap across adjacent zones.
   - Clicking **only the outer frame margin/header** triggers spatial-anchor FLIP expansion (`100 → 25`), fading in two extra decision readouts (`余时` / `余料`) only after the transform settles; inner printer tiles select devices only, and inner grid gaps do nothing.
   - Clicking top `平面` or pressing `Esc` collapses `25 → 100` back to the exact origin coordinates. Expanding another zone does not override the currently selected printer.
4. **3D Camera Controls & Zero Floating Clutter**
   - Left-drag orbit (safe free-drag pitch clamp), right/middle-drag (or `Shift+Left`) ground-plane `1:1` pan with workshop bounds clamp, cursor-anchored wheel zoom, immediate pointer/wheel handover during any tween, and 4px click deadzone.
   - Zero floating screen-space alert pills, laser columns, or cursor-chasing tooltips. Faults use solid top-gantry Andon tower caps; unacknowledged alarms use an opposite-end quiet notch; selection uses 4 static depth-occluded floor corner brackets.
5. **Four Precision Craft Details**
   - **Etched Address Ticks**: Outer aisle row/column ticks exist in both 3D world space and mirrored 2D coordinates; selecting a printer highlights only its exact row and column tick.
   - **`F` Macro Focus + Same-Angle Neighbor Comparison**: Pressing `F` (or double-clicking a printer) glides to a close 3/4 pose (press `F`/`Esc` again to return); arrow keys translate only the focus point while locking yaw/pitch/distance so adjacent machines compare at identical screen coordinates.
   - **Synchronized Dual-Curve Oscilloscope Cursor & Event Ticks**: Separate borderless adaptive-Y Hotend and Bed sparklines share a hover probe cursor (in-place readout with explicit process-clock timestamp, honest gap breaks on missing samples such as Printer `031`) and clickable `发 / 确 / 复` event ticks along a shared baseline (e.g. Printer `023`).
   - **Principle-Clear Thermal Fault Demo (`确认 ≠ 恢复`)**: Injecting OverTemp on Printer `037` emits a receipt first, ramps real nozzle temperature past `260 ℃` before activating the threshold line, tower lamp, and alarm; acknowledging clears only the unacknowledged marker while the red tower lamp remains active until clearing cools temperature back below threshold.
6. **Day/Night Material Synchronization**
   - Two themes only: Warm Obsidian Dark ⇄ Warm Alabaster Light (`~320 ms` synchronized CSS + WebGL lighting/floor/albedo interpolation).

## Local Preview

Open `design/craft-demo/index.html` directly in Chromium/Edge/Firefox (offline). Optional URL hash shortcuts for quick inspection:

- `#light` — open in Warm Alabaster Light
- `#zenith` — open in straight overhead 3D perspective
- `#2d` — open in 100-device 2D plan (`#light-2d` for light mode)
- `#2d-B` — open in 25-device Zone B view
