// Landscape 8-player UNITE web app (Option A: in-browser MuJoCo WASM + onnxruntime-web).
// Mirrors the Unreal portrait mobile app: dynamic roster discovery, 8 selectable slots (duplicates allowed),
// Quick Start, sideline Audience Worm3 spectators, live 1st-8th standings, 8-place results, and 30 s Attract Mode.
import { createIdleClock } from "./idle.js";
import {
  ATTRACT_RESULTS_DWELL_S,
  SLOT_COLORS,
  buildTrackGeometry,
  displayName,
  quickStartLineup,
  rgbCss,
} from "./sim_core.js";

const $ = (id) => document.getElementById(id);
const canvas = $("race-canvas");
const ctx = canvas.getContext("2d");

let rosterData = null;
let tracks = [];
let packages = [];
let eligible = [];
let selectedTrackId = "";
let laps = 1;
let slotBrains = [];
let worker = null;
let inRace = false;
let paused = false;
let attract = false;
let cameraMode = "auto";
let lastSnap = null;
let resultsAt = -1;
let orbitYaw = -Math.PI * 0.5;
let fps = 0;
let fpsFrames = 0;
let fpsT0 = performance.now();
let lastFrame = performance.now();

const idle = createIdleClock();

function currentTrack() {
  return tracks.find((t) => t.id === selectedTrackId) || tracks[0] || null;
}

function setMenuError(msg) {
  const el = $("menu-error");
  if (!msg) {
    el.hidden = true;
    el.textContent = "";
  } else {
    el.hidden = false;
    el.textContent = msg;
  }
}

function updateLapUi() {
  const tr = currentTrack();
  if (!tr) return;
  const closed = Boolean(tr.closed);
  $("btn-lap-dec").disabled = !closed;
  $("btn-lap-inc").disabled = !closed;
  $("lap-count").textContent = closed ? String(laps) : "1 (sprint)";
}

function renderSlotGrid() {
  const grid = $("slot-grid");
  grid.innerHTML = "";
  const canPick = eligible.length > 0;
  for (let i = 0; i < 8; i++) {
    const card = document.createElement("div");
    card.className = "slot-card";
    const color = rgbCss(SLOT_COLORS[i % SLOT_COLORS.length]);

    const head = document.createElement("div");
    head.className = "slot-card__head";
    const dot = document.createElement("span");
    dot.className = "slot-dot";
    dot.style.background = color;
    const badge = document.createElement("strong");
    badge.textContent = `#${i + 1}`;
    badge.style.color = color;
    head.append(dot, badge);

    const sel = document.createElement("select");
    sel.id = `slot-select-${i + 1}`;
    sel.name = `slot_${i + 1}`;
    sel.disabled = !canPick;
    sel.setAttribute("aria-label", `Slot ${i + 1} racer brain`);
    if (!canPick) {
      sel.add(new Option("No eligible racers", ""));
    } else {
      for (const p of eligible) {
        sel.add(new Option(`${displayName(p.creature)} · ${p.skill} (${p.name})`, p.name));
      }
      if (slotBrains[i] && eligible.some((p) => p.name === slotBrains[i])) {
        sel.value = slotBrains[i];
      } else {
        sel.value = eligible[i % eligible.length].name;
        slotBrains[i] = sel.value;
      }
    }
    sel.onchange = () => {
      slotBrains[i] = sel.value;
    };

    card.append(head, sel);
    grid.append(card);
  }

  $("btn-quick-start").disabled = !canPick;
  $("btn-start-race").disabled = !canPick;
  if (!canPick) {
    setMenuError("No eligible UNITE locomotion agents deployed. Deploy a walk/run brain first.");
  } else {
    setMenuError("");
  }
}

function buildSelectedSlots() {
  const pkgByName = new Map(packages.map((p) => [p.name, p]));
  return slotBrains.slice(0, 8).map((brainName, i) => {
    const pkg = pkgByName.get(brainName) || eligible[i % eligible.length];
    return {
      slot: i,
      label: `${displayName(pkg.creature)} #${i + 1}`,
      color: SLOT_COLORS[i % SLOT_COLORS.length],
      brain: pkg.name,
      creature: pkg.creature,
      skill: pkg.skill,
      getupBrain: pkg.getupBrain || null,
    };
  });
}

function ensureWorker() {
  if (!worker) {
    worker = new Worker("./sim_worker.js?v=2", { type: "module" });
    worker.onmessage = (ev) => {
      const msg = ev.data;
      if (!msg) return;
      if (msg.type === "status") {
        $("race-status").textContent = msg.message;
      } else if (msg.type === "ready") {
        $("race-status").textContent = "";
      } else if (msg.type === "error") {
        $("race-status").textContent = `Simulation error: ${msg.message}`;
      } else if (msg.type === "snapshot") {
        lastSnap = msg;
        renderHud(msg);
      }
    };
    worker.onerror = (err) => {
      $("race-status").textContent = `Worker error: ${err.message || err}`;
    };
  }
  return worker;
}

function resizeCanvas() {
  if ($("race-view").hidden) return;
  const rect = canvas.getBoundingClientRect();
  const dpr = Math.max(1, window.devicePixelRatio || 1);
  canvas.width = Math.max(1, Math.round(rect.width * dpr));
  canvas.height = Math.max(1, Math.round(rect.height * dpr));
}

function startRace({ useQuickStart = false, advanceTrack = false, isAttract = false, randomizeSeed = false } = {}) {
  if (eligible.length === 0) {
    setMenuError("No eligible UNITE locomotion agents deployed.");
    return;
  }
  if (advanceTrack && tracks.length > 1) {
    const idx = tracks.findIndex((t) => t.id === selectedTrackId);
    selectedTrackId = tracks[(idx + 1) % tracks.length].id;
    $("sel-track").value = selectedTrackId;
    laps = currentTrack().defaultLaps;
    updateLapUi();
  }
  if (useQuickStart) {
    const line = quickStartLineup(packages, 8);
    slotBrains = line.map((s) => s.brain);
    renderSlotGrid();
  }
  const tr = currentTrack();
  const slots = buildSelectedSlots();
  const seedInput = Number($("inp-seed").value);
  const seed = randomizeSeed || !Number.isFinite(seedInput) ? Math.floor(Math.random() * 65535) + 1 : Math.max(1, seedInput);
  $("inp-seed").value = String(seed);

  inRace = true;
  paused = false;
  attract = isAttract;
  resultsAt = -1;
  lastSnap = null;
  $("btn-pause").textContent = "Pause";
  $("menu-view").hidden = true;
  $("race-view").hidden = false;
  $("results-card").hidden = true;
  $("attract-banner").hidden = !attract;
  $("race-status").textContent = "Initializing MuJoCo WASM & ONNX brains…";
  resizeCanvas();

  ensureWorker().postMessage({
    type: "start",
    track: tr,
    slots,
    models: rosterData.models,
    packages,
    laps: tr.closed ? laps : 1,
    handicap: $("chk-handicap").checked,
    includeAudience: $("chk-audience").checked,
    seed,
  });
}

function returnToMenu() {
  if (worker) worker.postMessage({ type: "stop" });
  inRace = false;
  paused = false;
  attract = false;
  resultsAt = -1;
  lastSnap = null;
  $("race-view").hidden = true;
  $("menu-view").hidden = false;
  $("results-card").hidden = true;
  $("attract-banner").hidden = true;
  $("race-overlay").hidden = true;
}

function renderHud(snap) {
  $("hud-track").textContent = snap.laps > 1 ? `${snap.trackName} · ${snap.laps} laps` : snap.trackName;
  $("hud-clock").textContent = `${snap.raceTime.toFixed(2)} s`;

  const list = $("hud-standings");
  list.innerHTML = "";
  for (const r of snap.standings) {
    const li = document.createElement("li");
    const status =
      r.finishTime >= 0
        ? `${r.finishTime.toFixed(2)} s`
        : snap.phase === "Finished"
          ? `DNF ${r.distance.toFixed(0)} m`
          : `${r.distance.toFixed(0)} m${r.recovering ? " RECOVERING" : r.state === "STUMBLE" ? " stumble" : ""}`;
    const dot = document.createElement("span");
    dot.className = "slot-dot";
    dot.style.background = rgbCss(r.color);
    const name = document.createElement("span");
    name.className = "standings__name";
    name.textContent = `${r.rank}. ${r.label}`;
    const stat = document.createElement("span");
    stat.className = "standings__stat";
    stat.textContent = status;
    li.append(dot, name, stat);
    list.append(li);
  }

  const banner = $("hud-banner");
  if (snap.phase === "Countdown") {
    banner.hidden = false;
    banner.textContent = String(Math.max(1, Math.ceil(snap.countdownLeft)));
    banner.className = "race-banner race-banner--countdown";
  } else if (snap.phase === "Racing" && snap.raceTime < 1.0) {
    banner.hidden = false;
    banner.textContent = "GO!";
    banner.className = "race-banner race-banner--go";
  } else if (snap.yellow) {
    banner.hidden = false;
    banner.textContent = "YELLOW FLAG · 80% pace";
    banner.className = "race-banner race-banner--yellow";
  } else {
    banner.hidden = true;
  }

  if (snap.phase === "Finished") {
    if (resultsAt < 0) resultsAt = performance.now();
    const card = $("results-card");
    if (card.hidden) {
      $("results-title").textContent = `${snap.trackName} · Results`;
      const ol = $("results-list");
      ol.innerHTML = "";
      for (const r of snap.standings) {
        const li = document.createElement("li");
        li.innerHTML = `<span class="slot-dot" style="background:${rgbCss(r.color)}"></span><strong>${r.rank}. ${r.label}</strong><span>${r.finishTime >= 0 ? r.finishTime.toFixed(2) + " s" : "DNF " + r.distance.toFixed(0) + " m"}</span>`;
        ol.append(li);
      }
      card.hidden = false;
    }
  } else {
    $("results-card").hidden = true;
  }

  if (!$("race-overlay").hidden) {
    $("rov-fps").textContent = fps.toFixed(0);
    $("rov-hz").textContent = `${snap.simHz.toFixed(0)} Hz`;
    $("rov-infer").textContent = `${snap.inferMs.toFixed(2)} ms`;
    $("rov-nan").textContent = String(snap.nanInf);
    $("rov-mode").textContent = attract ? "Attract (30 s idle)" : "Manual";
  }
}

function drawFrame() {
  if ($("race-view").hidden) return;
  const w = canvas.width;
  const h = canvas.height;
  ctx.fillStyle = "#0b0f17";
  ctx.fillRect(0, 0, w, h);

  const tr = currentTrack();
  if (!tr) return;
  const g = buildTrackGeometry(tr);

  // Camera target: leader root, or pack centroid for overview/auto.
  let fx = 0;
  let fy = 0;
  let viewM = 12;
  let yaw = orbitYaw;
  let pitch = 0.45;
  if (lastSnap && lastSnap.standings.length > 0) {
    const lead = lastSnap.standings[0].root;
    if (cameraMode === "follow") {
      fx = lead[0];
      fy = lead[1];
      viewM = 8;
      yaw = -Math.PI * 0.5;
      pitch = 0.42;
    } else if (cameraMode === "overview") {
      const xs = g.pts.map((p) => p[0]);
      const ys = g.pts.map((p) => p[1]);
      fx = (Math.min(...xs) + Math.max(...xs)) * 0.5;
      fy = (Math.min(...ys) + Math.max(...ys)) * 0.5;
      viewM = Math.max(24, Math.max(Math.max(...xs) - Math.min(...xs), Math.max(...ys) - Math.min(...ys)) * 1.15);
      yaw = -Math.PI * 0.5;
      pitch = 1.25;
    } else if (cameraMode === "orbit") {
      fx = lead[0];
      fy = lead[1];
      viewM = 11;
      pitch = 0.5;
    } else {
      fx = lead[0] - 1.5;
      fy = lead[1];
      viewM = 11;
      yaw = -Math.PI * 0.5;
      pitch = 0.48;
    }
  }

  const scale = Math.min(w / (viewM * 1.5), (h * 0.85) / viewM);
  const cx = w * 0.5;
  const cy = h * 0.58;
  const project = (x, y, z) => {
    const dx = x - fx;
    const dy = y - fy;
    const u = -dx * Math.sin(yaw) + dy * Math.cos(yaw);
    const v = dx * Math.cos(yaw) + dy * Math.sin(yaw);
    return [cx + u * scale, cy - (z * Math.cos(pitch) + v * Math.sin(pitch)) * scale];
  };

  // Golden-hour stadium horizon backdrop
  const sky = ctx.createLinearGradient(0, 0, 0, h);
  sky.addColorStop(0.0, "#1d2d44");
  sky.addColorStop(0.32, "#354f6b");
  sky.addColorStop(0.55, "#c58a62");
  sky.addColorStop(1.0, "#18331c");
  ctx.fillStyle = sky;
  ctx.fillRect(0, 0, w, h);

  // Mowed alternating Olympic turf bands (far beyond track perimeter)
  const step = viewM > 20 ? 6 : 4;
  const x0 = Math.floor((fx - viewM * 1.8) / step) * step;
  const xMax = fx + viewM * 2.2;
  const yMin = fy - viewM * 1.8;
  const yMax = fy + viewM * 1.8;
  for (let x = x0; x < xMax; x += step) {
    const idx = Math.abs(Math.floor(x / step));
    const a = project(x, yMin, -0.02);
    const b = project(x + step, yMin, -0.02);
    const c = project(x + step, yMax, -0.02);
    const d = project(x, yMax, -0.02);
    ctx.fillStyle = idx % 2 === 0 ? "rgba(26, 63, 30, 0.92)" : "rgba(33, 76, 37, 0.92)";
    ctx.beginPath();
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
    ctx.lineTo(c[0], c[1]);
    ctx.lineTo(d[0], d[1]);
    ctx.closePath();
    ctx.fill();
  }

  // Terracotta Mondo rubber track strip + outer white sidelines + subtle lane lines
  const nSeg = tr.closed ? g.pts.length : g.pts.length - 1;
  const hw = tr.halfWidth + 0.15;
  const drawQuad = (p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y, z, fill) => {
    const p0 = project(p0x, p0y, z);
    const p1 = project(p1x, p1y, z);
    const p2 = project(p2x, p2y, z);
    const p3 = project(p3x, p3y, z);
    ctx.fillStyle = fill;
    ctx.beginPath();
    ctx.moveTo(p0[0], p0[1]);
    ctx.lineTo(p1[0], p1[1]);
    ctx.lineTo(p2[0], p2[1]);
    ctx.lineTo(p3[0], p3[1]);
    ctx.closePath();
    ctx.fill();
  };
  for (let i = 0; i < nSeg; i++) {
    const pa = g.pts[i];
    const pb = g.pts[(i + 1) % g.pts.length];
    const dx = pb[0] - pa[0];
    const dy = pb[1] - pa[1];
    const ln = Math.hypot(dx, dy) || 1;
    const tx = dx / ln;
    const ty = dy / ln;
    const nx = -ty;
    const ny = tx;
    const ext0 = !tr.closed && i === 0 ? -8.0 : 0.0;
    const ext1 = !tr.closed && i === nSeg - 1 ? 8.0 : 0.0;
    const sStart = ext0;
    const sEnd = ln + ext1;
    const tiles = Math.max(1, Math.round((sEnd - sStart) / 5.0));
    const tStep = (sEnd - sStart) / tiles;
    for (let t = 0; t < tiles; t++) {
      const s0t = sStart + t * tStep;
      const s1t = s0t + tStep + 0.03;
      const ax = pa[0] + tx * s0t;
      const ay = pa[1] + ty * s0t;
      const bx = pa[0] + tx * s1t;
      const by = pa[1] + ty * s1t;
      drawQuad(
        ax - nx * hw, ay - ny * hw,
        bx - nx * hw, by - ny * hw,
        bx + nx * hw, by + ny * hw,
        ax + nx * hw, ay + ny * hw,
        0.0,
        (i + t) % 2 === 0 ? "#8a4136" : "#9d4c40",
      );
    }
    // Outer white sidelines + 2 inner lane lines
    for (const frac of [-0.92, -0.31, 0.31, 0.92]) {
      const off = tr.halfWidth * frac;
      const aL = project(pa[0] + tx * sStart + nx * off, pa[1] + ty * sStart + ny * off, 0.005);
      const bL = project(pa[0] + tx * sEnd + nx * off, pa[1] + ty * sEnd + ny * off, 0.005);
      ctx.strokeStyle = Math.abs(frac) > 0.8 ? "rgba(255,255,255,0.92)" : "rgba(255,255,255,0.45)";
      ctx.lineWidth = Math.max(1, scale * (Math.abs(frac) > 0.8 ? 0.06 : 0.03));
      ctx.beginPath();
      ctx.moveTo(aL[0], aL[1]);
      ctx.lineTo(bL[0], bL[1]);
      ctx.stroke();
    }
  }

  // Bevelled red/white FIA rumble curbs & outer LED barriers
  const rails = tr.rails || [];
  for (let ri = 0; ri < rails.length; ri++) {
    const r = rails[ri];
    const dx = Math.cos(r.yaw) * r.half;
    const dy = Math.sin(r.yaw) * r.half;
    const a = project(r.x - dx, r.y - dy, 0.06);
    const b = project(r.x + dx, r.y + dy, 0.06);
    ctx.strokeStyle = ri % 2 === 0 ? "#e62d26" : "#f1f5f9";
    ctx.lineWidth = Math.max(2.5, scale * 0.14);
    ctx.beginPath();
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
    ctx.stroke();
    // Glowing cyan LED perimeter rail strip
    const a2 = project(r.x - dx, r.y - dy, 0.22);
    const b2 = project(r.x + dx, r.y + dy, 0.22);
    ctx.strokeStyle = "rgba(14, 165, 233, 0.68)";
    ctx.lineWidth = Math.max(1, scale * 0.045);
    ctx.beginPath();
    ctx.moveTo(a2[0], a2[1]);
    ctx.lineTo(b2[0], b2[1]);
    ctx.stroke();
  }

  // Grandstands along straight flank + corner floodlight glow halos
  const drawStand = (sx, sy, sYaw, side) => {
    const c = Math.cos(sYaw);
    const s = Math.sin(sYaw);
    const nx = -s * side;
    const ny = c * side;
    const halfL = 3.8;
    const depth = 2.6;
    const p0x = sx - c * halfL;
    const p0y = sy - s * halfL;
    const p1x = sx + c * halfL;
    const p1y = sy + s * halfL;
    drawQuad(p0x, p0y, p1x, p1y, p1x + nx * depth, p1y + ny * depth, p0x + nx * depth, p0y + ny * depth, 0.02, "#475569");
    const seatColors = ["#0072b2", "#e69f00", "#56b4e9", "#d55e00"];
    for (let k = 0; k < 4; k++) {
      const f0 = 0.1 + k * 0.22;
      const f1 = f0 + 0.16;
      const zt = 0.35 + k * 0.42;
      drawQuad(
        p0x + nx * depth * f0, p0y + ny * depth * f0,
        p1x + nx * depth * f0, p1y + ny * depth * f0,
        p1x + nx * depth * f1, p1y + ny * depth * f1,
        p0x + nx * depth * f1, p0y + ny * depth * f1,
        zt, seatColors[k],
      );
    }
  };
  const standOff = tr.halfWidth + 2.9;
  const g0 = g.pts[0];
  const g1 = g.pts[1 % g.pts.length];
  const baseYaw = Math.atan2(g1[1] - g0[1], g1[0] - g0[0]);
  for (const sx of [6, 16, 26]) {
    drawStand(g0[0] + Math.cos(baseYaw) * sx - Math.sin(baseYaw) * standOff, g0[1] + Math.sin(baseYaw) * sx + Math.cos(baseYaw) * standOff, baseYaw, 1);
  }
  for (const [fxT, sgn] of [[2, -1], [18, -1], [34, 1]]) {
    const flx = g0[0] + Math.cos(baseYaw) * fxT - Math.sin(baseYaw) * sgn * (tr.halfWidth + 4.1);
    const fly = g0[1] + Math.sin(baseYaw) * fxT + Math.cos(baseYaw) * sgn * (tr.halfWidth + 4.1);
    const fb = project(flx, fly, 0.0);
    const ft = project(flx, fly, 6.2);
    ctx.strokeStyle = "#334155";
    ctx.lineWidth = Math.max(2, scale * 0.09);
    ctx.beginPath();
    ctx.moveTo(fb[0], fb[1]);
    ctx.lineTo(ft[0], ft[1]);
    ctx.stroke();
    const glow = ctx.createRadialGradient(ft[0], ft[1], 1, ft[0], ft[1], Math.max(12, scale * 1.1));
    glow.addColorStop(0, "rgba(255, 248, 220, 0.95)");
    glow.addColorStop(0.35, "rgba(255, 238, 185, 0.32)");
    glow.addColorStop(1, "rgba(255, 238, 185, 0)");
    ctx.fillStyle = glow;
    ctx.beginPath();
    ctx.arc(ft[0], ft[1], Math.max(12, scale * 1.1), 0, Math.PI * 2);
    ctx.fill();
  }

  // Checkered start line + staggered grid row ticks
  const nChk = 12;
  const sqW = (tr.halfWidth * 2) / nChk;
  for (let r = 0; r < 2; r++) {
    for (let cI = 0; cI < nChk; cI++) {
      const yA = g0[1] - tr.halfWidth + cI * sqW;
      const xA = g0[0] + (r - 1) * 0.28;
      drawQuad(xA, yA, xA + 0.28, yA, xA + 0.28, yA + sqW, xA, yA + sqW, 0.012, (r + cI) % 2 === 0 ? "#f8fafc" : "#0f172a");
    }
  }
  for (const rowS of [-1.5, -3.0, -4.5]) {
    for (const sideY of [-0.65, 0.65]) {
      const a = project(g0[0] + rowS, g0[1] + sideY - 0.32, 0.01);
      const b = project(g0[0] + rowS, g0[1] + sideY + 0.32, 0.01);
      ctx.strokeStyle = "rgba(255,255,255,0.85)";
      ctx.lineWidth = Math.max(1.5, scale * 0.05);
      ctx.beginPath();
      ctx.moveTo(a[0], a[1]);
      ctx.lineTo(b[0], b[1]);
      ctx.stroke();
    }
  }

  // Overhead Start Gantry Arch with 5 countdown lamps
  const archL0 = project(g0[0], g0[1] - (tr.halfWidth + 0.5), 0);
  const archL1 = project(g0[0], g0[1] - (tr.halfWidth + 0.5), 3.6);
  const archR0 = project(g0[0], g0[1] + (tr.halfWidth + 0.5), 0);
  const archR1 = project(g0[0], g0[1] + (tr.halfWidth + 0.5), 3.6);
  ctx.strokeStyle = "#0f172a";
  ctx.lineWidth = Math.max(3, scale * 0.14);
  ctx.beginPath();
  ctx.moveTo(archL0[0], archL0[1]);
  ctx.lineTo(archL1[0], archL1[1]);
  ctx.lineTo(archR1[0], archR1[1]);
  ctx.lineTo(archR0[0], archR0[1]);
  ctx.stroke();
  ctx.strokeStyle = "#22d3ee";
  ctx.lineWidth = Math.max(1.5, scale * 0.045);
  ctx.beginPath();
  ctx.moveTo(archL1[0], archL1[1]);
  ctx.lineTo(archR1[0], archR1[1]);
  ctx.stroke();
  const isGo = lastSnap && lastSnap.phase === "racing";
  for (let li = 0; li < 5; li++) {
    const ly = g0[1] - 1.4 + li * 0.7;
    const lp = project(g0[0], ly, 3.35);
    ctx.fillStyle = isGo ? "#22c55e" : "#ef4444";
    ctx.beginPath();
    ctx.arc(lp[0], lp[1], Math.max(2.5, scale * 0.09), 0, Math.PI * 2);
    ctx.fill();
  }

  if (!lastSnap) return;

  // Sideline Audience Worm3 spectators
  ctx.strokeStyle = "#34d399";
  ctx.lineWidth = Math.max(3, scale * 0.07);
  ctx.lineCap = "round";
  for (const wb of lastSnap.wormBodies || []) {
    ctx.beginPath();
    for (const seg of wb.segs) {
      const a = project(seg[0], seg[1], seg[2]);
      const b = project(seg[3], seg[4], seg[5]);
      ctx.moveTo(a[0], a[1]);
      ctx.lineTo(b[0], b[1]);
    }
    ctx.stroke();
  }

  // 8 racers (contact shadow + articulated segments + #1..#8 badge)
  const slotColorByIdx = new Map(lastSnap.standings.map((s) => [s.slot, s.color]));
  const slotRecovByIdx = new Map(lastSnap.standings.map((s) => [s.slot, Boolean(s.recovering)]));
  ctx.font = `700 ${Math.max(11, Math.round(scale * 0.22))}px Inter, system-ui, sans-serif`;
  ctx.textAlign = "center";
  for (let i = 0; i < (lastSnap.racerBodies || []).length; i++) {
    const rb = lastSnap.racerBodies[i];
    const sh = project(rb.root[0], rb.root[1], 0.01);
    ctx.fillStyle = "rgba(0, 0, 0, 0.36)";
    ctx.beginPath();
    ctx.ellipse(sh[0], sh[1], Math.max(7, scale * 0.28), Math.max(4, scale * 0.14), 0, 0, Math.PI * 2);
    ctx.fill();

    const col = rgbCss(slotColorByIdx.get(i) || SLOT_COLORS[i % SLOT_COLORS.length]);
    ctx.strokeStyle = col;
    ctx.lineWidth = Math.max(2.5, scale * 0.055);
    ctx.beginPath();
    for (const seg of rb.segs) {
      const a = project(seg[0], seg[1], seg[2]);
      const b = project(seg[3], seg[4], seg[5]);
      ctx.moveTo(a[0], a[1]);
      ctx.lineTo(b[0], b[1]);
    }
    ctx.stroke();

    const lblPt = project(rb.root[0], rb.root[1], rb.root[2] + 0.45);
    ctx.fillStyle = slotRecovByIdx.get(i) ? "#fbbf24" : col;
    ctx.fillText(slotRecovByIdx.get(i) ? `#${i + 1} REC` : `#${i + 1}`, lblPt[0], lblPt[1]);
  }
}

function toggleOverlay() {
  const ov = $("race-overlay");
  ov.hidden = !ov.hidden;
  $("btn-diag").setAttribute("aria-expanded", String(!ov.hidden));
}

function onUserInput() {
  if (idle.input() === "stop" || attract) {
    if (attract && inRace) returnToMenu();
  }
}

for (const ev of ["keydown", "pointerdown", "wheel", "touchstart"]) {
  addEventListener(ev, onUserInput, { capture: true, passive: true });
}
addEventListener("keydown", (e) => {
  if (e.code === "Tab" && inRace && !e.shiftKey && !e.altKey && !e.ctrlKey) {
    e.preventDefault();
    toggleOverlay();
  }
});
addEventListener("resize", resizeCanvas);

function tick(now) {
  const rawDt = (now - lastFrame) / 1000;
  const dt = Math.min(0.1, Math.max(0, rawDt));
  lastFrame = now;

  if (!inRace && eligible.length > 0 && idle.frame(rawDt) === "start") {
    startRace({ useQuickStart: true, isAttract: true, randomizeSeed: true });
  }
  if (inRace && (cameraMode === "orbit" || attract)) {
    orbitYaw += dt * 0.25;
  }
  if (attract && inRace && lastSnap?.phase === "Finished" && resultsAt >= 0) {
    if ((now - resultsAt) / 1000 >= ATTRACT_RESULTS_DWELL_S) {
      startRace({ useQuickStart: true, advanceTrack: true, isAttract: true, randomizeSeed: true });
    }
  }

  drawFrame();
  fpsFrames++;
  if (now - fpsT0 >= 500) {
    fps = (fpsFrames * 1000) / (now - fpsT0);
    fpsFrames = 0;
    fpsT0 = now;
  }
  requestAnimationFrame(tick);
}

async function boot() {
  const res = await fetch("data/roster.gen.json");
  if (!res.ok) throw new Error(`data/roster.gen.json: HTTP ${res.status}`);
  rosterData = await res.json();
  tracks = rosterData.tracks || [];
  packages = rosterData.packages || [];
  eligible = packages.filter((p) => p.eligibleForRace);

  const selTrack = $("sel-track");
  for (const t of tracks) {
    selTrack.add(new Option(`${t.displayName} · ${t.length.toFixed(0)} m${t.closed ? " lap" : ""}`, t.id));
  }
  if (tracks.length > 0) {
    selectedTrackId = tracks[0].id;
    laps = tracks[0].defaultLaps;
    updateLapUi();
  }
  selTrack.onchange = () => {
    selectedTrackId = selTrack.value;
    laps = currentTrack().defaultLaps;
    updateLapUi();
  };

  $("btn-lap-dec").onclick = () => {
    laps = Math.max(1, laps - 1);
    updateLapUi();
  };
  $("btn-lap-inc").onclick = () => {
    laps = Math.min(5, laps + 1);
    updateLapUi();
  };

  if (eligible.length > 0) {
    slotBrains = quickStartLineup(packages, 8).map((s) => s.brain);
  }
  const sidelined = packages.filter((p) => !p.eligibleForRace);
  $("roster-status").textContent =
    `${eligible.length} eligible UNITE racing brain(s)` +
    (sidelined.length ? ` · not in slots: ${sidelined.map((p) => `${p.name} (${p.reason})`).join(", ")}` : "");
  renderSlotGrid();

  $("btn-quick-start").onclick = () => startRace({ useQuickStart: true, randomizeSeed: true });
  $("btn-start-race").onclick = () => startRace({ useQuickStart: false, randomizeSeed: false });
  $("btn-rematch").onclick = () => startRace({ randomizeSeed: true });
  $("btn-res-rematch").onclick = () => startRace({ randomizeSeed: true });
  $("btn-res-next").onclick = () => startRace({ advanceTrack: true, randomizeSeed: true });
  $("btn-menu").onclick = returnToMenu;
  $("btn-res-menu").onclick = returnToMenu;
  $("btn-pause").onclick = () => {
    paused = !paused;
    $("btn-pause").textContent = paused ? "Resume" : "Pause";
    if (worker) worker.postMessage({ type: "pause", paused });
  };
  $("sel-camera").onchange = (e) => {
    cameraMode = e.target.value;
    if (cameraMode !== "orbit") orbitYaw = -Math.PI * 0.5;
  };
  $("btn-diag").onclick = toggleOverlay;

  requestAnimationFrame(tick);
}

boot().catch((err) => {
  setMenuError(`Failed to load race roster: ${err.message || err}`);
});
