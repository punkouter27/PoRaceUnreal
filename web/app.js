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

  // Floor grid
  ctx.strokeStyle = "#1b2436";
  ctx.lineWidth = 1;
  const step = viewM > 20 ? 5 : 2;
  const x0 = Math.floor((fx - viewM) / step) * step;
  const y0 = Math.floor((fy - viewM) / step) * step;
  ctx.beginPath();
  for (let x = x0; x <= fx + viewM * 1.4; x += step) {
    const a = project(x, fy - viewM, 0);
    const b = project(x, fy + viewM, 0);
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
  }
  for (let y = y0; y <= fy + viewM; y += step) {
    const a = project(fx - viewM * 1.4, y, 0);
    const b = project(fx + viewM * 1.4, y, 0);
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
  }
  ctx.stroke();

  // Track rails
  ctx.strokeStyle = "#e05a3a";
  ctx.lineWidth = Math.max(2, scale * 0.08);
  ctx.beginPath();
  for (const r of tr.rails || []) {
    const dx = Math.cos(r.yaw) * r.half;
    const dy = Math.sin(r.yaw) * r.half;
    const a = project(r.x - dx, r.y - dy, 0.12);
    const b = project(r.x + dx, r.y + dy, 0.12);
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
  }
  ctx.stroke();

  // Start line
  const s0 = project(g.pts[0][0], g.pts[0][1] - tr.halfWidth, 0.02);
  const s1 = project(g.pts[0][0], g.pts[0][1] + tr.halfWidth, 0.02);
  ctx.strokeStyle = "#fbbf24";
  ctx.lineWidth = Math.max(2, scale * 0.09);
  ctx.beginPath();
  ctx.moveTo(s0[0], s0[1]);
  ctx.lineTo(s1[0], s1[1]);
  ctx.stroke();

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

  // 8 racers (articulated segments + #1..#8 badge)
  const slotColorByIdx = new Map(lastSnap.standings.map((s) => [s.slot, s.color]));
  ctx.font = `700 ${Math.max(11, Math.round(scale * 0.22))}px Inter, system-ui, sans-serif`;
  ctx.textAlign = "center";
  for (let i = 0; i < (lastSnap.racerBodies || []).length; i++) {
    const rb = lastSnap.racerBodies[i];
    const col = rgbCss(slotColorByIdx.get(i) || SLOT_COLORS[i % SLOT_COLORS.length]);
    ctx.strokeStyle = col;
    ctx.lineWidth = Math.max(2.5, scale * 0.05);
    ctx.beginPath();
    for (const seg of rb.segs) {
      const a = project(seg[0], seg[1], seg[2]);
      const b = project(seg[3], seg[4], seg[5]);
      ctx.moveTo(a[0], a[1]);
      ctx.lineTo(b[0], b[1]);
    }
    ctx.stroke();

    const lblPt = project(rb.root[0], rb.root[1], rb.root[2] + 0.45);
    ctx.fillStyle = col;
    ctx.fillText(`#${i + 1}`, lblPt[0], lblPt[1]);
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
