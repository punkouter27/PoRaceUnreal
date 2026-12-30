// Pure simulation helpers shared by web/sim_worker.js, web/app.js, and Node tests (web/race.test.mjs).
// Zero DOM or Worker globals so Node.js can import and verify every rule directly.

export const DT = 0.004;
export const DECIMATION = 5;
export const CTRL_DT = 0.02;
export const CMD_SLEW_STEP = 0.04;
export const COUNTDOWN_STEPS = 750; // 3 s
export const FALLEN_STEPS = 1250; // 5 s
export const STUMBLE_Z = 0.7;
export const FALLEN_HEIGHT_FRAC = 0.55;
export const UPRIGHT_RECOVERY_Z = 0.9;
export const UPRIGHT_RECOVERY_HEIGHT_FRAC = 0.75;
export const UPRIGHT_RECOVERY_DECISIONS = 25;
export const STEER_GAIN = 1.5;
export const SPEED_SPREAD = 0.06;
export const YELLOW_SCALE = 0.8;
export const YELLOW_STEPS = 1250;
export const YELLOW_COOLDOWN = 3750;
export const ATTRACT_RESULTS_DWELL_S = 6;

export const SLOT_COLORS = [
  [0.0, 0.45, 0.7], // blue
  [0.9, 0.62, 0.0], // orange
  [0.0, 0.62, 0.45], // bluish green
  [0.84, 0.37, 0.0], // vermillion
  [0.8, 0.47, 0.65], // reddish purple
  [0.34, 0.71, 0.91], // sky blue
  [0.94, 0.89, 0.26], // yellow
  [0.95, 0.95, 0.95], // bright neutral
];

export function rgbCss(rgb) {
  return `rgb(${Math.round(rgb[0] * 255)}, ${Math.round(rgb[1] * 255)}, ${Math.round(rgb[2] * 255)})`;
}

export function displayName(creature) {
  if (creature === "go2") return "Go2";
  if (creature === "unitree_r1_a5") return "Unitree R1";
  if (creature === "audience_worm3") return "Audience Worm3";
  if (creature === "audience_spider8") return "Audience Spider8";
  if (creature === "racing_cheetah") return "Racing Cheetah";
  if (creature === "racing_greyhound") return "Racing Greyhound";
  if (creature === "robot_ostrich_racer") return "Robot Ostrich";
  if (creature === "armored_racing_crab") return "Racing Crab";
  if (creature === "racing_beetle_bot") return "Racing Beetle";
  if (creature === "racing_panther") return "Racing Panther";
  return String(creature || "Unknown").replaceAll("_", " ");
}

/** Deterministic SplitMix64 PRNG matching racelib/rng.py. */
export function createRng(seed) {
  let s = BigInt(seed >>> 0);
  const mask = (1n << 64n) - 1n;
  const next = () => {
    s = (s + 0x9e3779b97f4a7c15n) & mask;
    let z = s;
    z = ((z ^ (z >> 30n)) * 0xbf58476d1ce4e5b9n) & mask;
    z = ((z ^ (z >> 27n)) * 0x94d049bb133111ebn) & mask;
    return z ^ (z >> 31n);
  };
  return {
    uniform() {
      return Number(next() >> 11n) / 9007199254740992;
    },
    shuffle(arr) {
      const out = arr.slice();
      for (let i = out.length - 1; i > 0; i--) {
        const j = Number(next() % BigInt(i + 1));
        [out[i], out[j]] = [out[j], out[i]];
      }
      return out;
    },
  };
}

function racerSkillRank(skill) {
  const sk = String(skill || "").trim().toLowerCase();
  if (sk === "run" || sk === "sprint") return 0;
  if (sk === "walk") return 1;
  if (sk === "trotting_pace" || sk === "trot" || sk === "jog") return 2;
  if (sk === "walk_slow") return 3;
  return 4;
}

function creatureOrderRank(creature) {
  if (creature === "go2") return 0;
  if (creature === "unitree_r1_a5") return 1;
  return 2;
}

/** Fill `numSlots` distinct-creature-first across eligible UNITE locomotion packages, then remaining brains round-robin. */
export function quickStartLineup(packages, numSlots = 8) {
  const racers = (packages || []).filter((p) => p.eligibleForRace);
  if (racers.length === 0) {
    throw new Error("no eligible UNITE locomotion agents deployed");
  }
  const bestByCreature = new Map();
  for (const pkg of racers) {
    const cur = bestByCreature.get(pkg.creature);
    if (!cur) {
      bestByCreature.set(pkg.creature, pkg);
    } else {
      const rn = racerSkillRank(pkg.skill);
      const rc = racerSkillRank(cur.skill);
      if (rn < rc || (rn === rc && pkg.name < cur.name)) {
        bestByCreature.set(pkg.creature, pkg);
      }
    }
  }
  const creatureIds = [...bestByCreature.keys()].sort((a, b) => {
    const ra = creatureOrderRank(a);
    const rb = creatureOrderRank(b);
    return ra !== rb ? ra - rb : a < b ? -1 : a > b ? 1 : 0;
  });
  const ordered = [];
  const chosen = new Set();
  for (const cid of creatureIds) {
    const best = bestByCreature.get(cid);
    ordered.push(best);
    chosen.add(best.name);
  }
  for (const pkg of racers) {
    if (!chosen.has(pkg.name)) ordered.push(pkg);
  }
  const out = [];
  for (let i = 0; i < numSlots; i++) {
    const pkg = ordered[i % ordered.length];
    out.push({
      slot: i,
      label: `${displayName(pkg.creature)} #${i + 1}`,
      color: SLOT_COLORS[i % SLOT_COLORS.length],
      brain: pkg.name,
      creature: pkg.creature,
      skill: pkg.skill,
      getupBrain: pkg.getupBrain || null,
    });
  }
  return out;
}

export function buildTrackGeometry(track) {
  const pts = track.centerline.map((p) => [Number(p.x), Number(p.y)]);
  const closed = Boolean(track.closed);
  const n = closed ? pts.length : pts.length - 1;
  const P = (i) =>
    closed ? pts[((i % pts.length) + pts.length) % pts.length] : pts[Math.min(Math.max(i, 0), pts.length - 1)];
  const cum = [0];
  for (let i = 0; i < n; i++) {
    const a = P(i);
    const b = P(i + 1);
    cum.push(cum[cum.length - 1] + Math.hypot(b[0] - a[0], b[1] - a[1]));
  }
  return { ...track, pts, closed, n, cum, length: cum[cum.length - 1], P };
}

export function wrapS(g, s) {
  const r = s % g.length;
  return r < 0 ? r + g.length : r;
}

export function leftOf(t) {
  return [-t[1], t[0]];
}

export function pointAt(g, s) {
  let u = s;
  if (g.closed) {
    u = wrapS(g, u);
  } else if (u < 0) {
    const a = g.P(0);
    const b = g.P(1);
    const dx = b[0] - a[0];
    const dy = b[1] - a[1];
    const ln = Math.hypot(dx, dy);
    const t = [dx / ln, dy / ln];
    return { p: [a[0] + t[0] * u, a[1] + t[1] * u], t };
  }
  let i = 0;
  if (u >= g.length) {
    i = g.n - 1;
  } else if (u > 0) {
    while (i < g.n - 1 && g.cum[i + 1] <= u) i++;
  }
  const a = g.P(i);
  const b = g.P(i + 1);
  const dx = b[0] - a[0];
  const dy = b[1] - a[1];
  const ln = Math.hypot(dx, dy);
  const t = [dx / ln, dy / ln];
  return { p: [a[0] + t[0] * (u - g.cum[i]), a[1] + t[1] * (u - g.cum[i])], t };
}

export function segmentAt(g, s) {
  let u = s;
  if (g.closed) u = wrapS(g, u);
  let i = 0;
  if (u >= g.length) i = g.n - 1;
  else if (u > 0) {
    while (i < g.n - 1 && g.cum[i + 1] <= u) i++;
  }
  return i;
}

export function lanePoint(g, s, lane) {
  const { p, t } = pointAt(g, s);
  const l = leftOf(t);
  return { p: [p[0] + l[0] * lane, p[1] + l[1] * lane], t };
}

export function laneOffsets(track, n) {
  const spacing =
    n > track.gridSlots
      ? Math.min(track.laneSpacing, (2.0 * (track.halfWidth - 0.35)) / Math.max(1, n - 1))
      : track.laneSpacing;
  return Array.from({ length: n }, (_, i) => ((n - 1) * 0.5 - i) * spacing);
}

/** Staggered 8-slot grid matching tools/racesim/racelib/track.py and Source/PoRaceUnreal/RaceTrack.cpp. */
export function gridPoses(track, n) {
  if (n <= track.gridSlots) {
    return laneOffsets(track, n).map((lat) => [0.0, lat]);
  }
  const latMag = Math.min(0.65, Math.max(0.35, track.halfWidth - 0.55));
  const out = [];
  for (let i = 0; i < n; i++) {
    const row = Math.floor(i / 2);
    const col = i % 2;
    out.push([-row * 1.5, col === 0 ? latMag : -latMag]);
  }
  return out;
}

export function progress(g, entry, pos) {
  let t = 0;
  let ln = 1;
  let a = [0, 0];
  let d = [1, 0];
  for (let guard = 0; guard < g.n + 1; guard++) {
    a = g.P(entry.segment);
    const b = g.P(entry.segment + 1);
    const dx = b[0] - a[0];
    const dy = b[1] - a[1];
    ln = Math.hypot(dx, dy);
    d = [dx / ln, dy / ln];
    t = (pos[0] - a[0]) * d[0] + (pos[1] - a[1]) * d[1];
    if (t <= ln) break;
    if (entry.segment + 1 < g.n) entry.segment++;
    else if (g.closed) {
      entry.segment = 0;
      entry.lap++;
    } else break;
  }
  const l = leftOf(d);
  const lateral = (pos[0] - a[0]) * l[0] + (pos[1] - a[1]) * l[1];
  const along = g.closed ? Math.min(Math.max(t, 0), ln) : Math.max(0, t);
  return { distance: entry.lap * g.length + g.cum[entry.segment] + along, lateral };
}

export function yawRemainder(angle) {
  const twoPi = 2 * Math.PI;
  let r = (angle + Math.PI) % twoPi;
  if (r < 0) r += twoPi;
  return r - Math.PI;
}

export const MAX_LATERAL = 0.25;
export const OFFSET_SLEW = 0.6 * DT;
export const PASS_GAP = 0.65;
export const PASS_CLEAR = 1.0;
export const AVOID_GAP = 0.85;
export const MARGIN = 0.45;
export const CLEARANCE = 0.2;
export const ALONGSIDE = 0.8;
export const OVERTAKE_HYST = 0.25;

function moveTowards(cur, target, delta) {
  return Math.abs(target - cur) <= delta ? target : cur + Math.sign(target - cur) * delta;
}

function sideGap(a, b, base) {
  return Math.max(base, 0.5 * ((a.width || 0.35) + (b.width || 0.35)) + CLEARANCE);
}

function roomAt(entries, i, lat) {
  const r = entries[i];
  let best = 5.0;
  for (let k = 0; k < entries.length; k++) {
    const o = entries[k];
    if (k !== i && o.finishTime < 0 && Math.abs(o.distance - r.distance) < 3.0) {
      best = Math.min(best, Math.abs(o.lateral - lat));
    }
  }
  return best;
}

/** Port of FRaceRules::Tactic + predictive TTC (< 0.9 s) overtaking for web/Unreal parity. */
export function computeTactic(entries, i, line, halfWidth, predictive = true) {
  const r = entries[i];
  const edge = halfWidth - MARGIN;
  const me = line + (r.offset || 0);
  if (r.state !== "RACING") {
    r.intent = "";
    r.passing = -1;
    return me;
  }
  let block = -1;
  let bestGap = Infinity;
  for (let k = 0; k < entries.length; k++) {
    const o = entries[k];
    if (k === i || o.finishTime >= 0) continue;
    const ds = o.distance - r.distance;
    const down = o.state !== "RACING";
    const held = k === r.passing;
    const win = down ? 0.8 : Math.max(0.55, 0.5 * ((r.width || 0.35) + (o.width || 0.35)) + 0.1);
    if (ds <= (held ? -PASS_CLEAR : 0) || ds > (down ? 5.0 : 2.5)) continue;
    if (Math.abs(o.lateral - me) > win + (held ? sideGap(r, o, PASS_GAP) : 0)) continue;
    if ((down || o.speed < r.speed - 0.01) && ds < bestGap) {
      bestGap = ds;
      block = k;
    }
  }
  if (block >= 0) {
    const b = entries[block];
    const gap = sideGap(r, b, b.state !== "RACING" ? AVOID_GAP : PASS_GAP);
    const lft = b.lateral + gap;
    const rgt = b.lateral - gap;
    const roomL = lft <= edge ? roomAt(entries, i, lft) : -1;
    const roomR = rgt >= -edge ? roomAt(entries, i, rgt) : -1;
    if (roomL >= 0 || roomR >= 0) {
      const goLeft = roomL > roomR || (Math.abs(roomL - roomR) < 1e-6 && me >= b.lateral);
      r.passing = block;
      r.intent = b.state !== "RACING" ? "AVOID" : goLeft ? "PASS L" : "PASS R";
      return goLeft ? lft : rgt;
    }
  }
  if (predictive && block < 0) {
    let bestTtc = 0.9;
    let ttcTarget = -1;
    for (let k = 0; k < entries.length; k++) {
      const o = entries[k];
      if (k === i || o.finishTime >= 0) continue;
      const ds = o.distance - r.distance;
      const relSpeed = r.speed - o.speed;
      if (ds <= 0 || ds > 4.5 || relSpeed <= 0.05) continue;
      const win = Math.max(0.6, 0.5 * ((r.width || 0.35) + (o.width || 0.35)) + 0.15);
      if (Math.abs(o.lateral - me) > win) continue;
      const ttc = ds / relSpeed;
      if (ttc < bestTtc) {
        bestTtc = ttc;
        ttcTarget = k;
      }
    }
    if (ttcTarget >= 0) {
      const b = entries[ttcTarget];
      const gap = sideGap(r, b, PASS_GAP);
      const lft = b.lateral + gap;
      const rgt = b.lateral - gap;
      const roomL = lft <= edge ? roomAt(entries, i, lft) : -1;
      const roomR = rgt >= -edge ? roomAt(entries, i, rgt) : -1;
      if (roomL >= 0 || roomR >= 0) {
        const goLeft = roomL > roomR || (Math.abs(roomL - roomR) < 1e-6 && me >= b.lateral);
        r.passing = ttcTarget;
        r.intent = goLeft ? "TTC PASS L" : "TTC PASS R";
        return goLeft ? lft : rgt;
      }
    }
  }
  r.passing = -1;
  if ((r.aggression || 0) > 0.5) {
    for (let k = 0; k < entries.length; k++) {
      const p = entries[k];
      if (k === i || p.passing !== i) continue;
      const behind = r.distance - p.distance;
      if (behind > 0 && behind < 1.5) {
        r.intent = "BLOCK";
        let t = line + (p.lateral - line) * 0.4;
        const g = sideGap(r, p, PASS_GAP);
        if (Math.abs(t - p.lateral) < g) t = p.lateral + Math.sign(me - p.lateral || 1) * g;
        return Math.min(Math.max(t, -edge), edge);
      }
    }
  }
  for (let k = 0; k < entries.length; k++) {
    const o = entries[k];
    if (k === i || o.finishTime >= 0 || o.state !== "RACING" || Math.abs(o.distance - r.distance) >= ALONGSIDE) continue;
    const g = sideGap(r, o, PASS_GAP);
    if (Math.abs(line - o.lateral) < g) {
      r.intent = "ALONGSIDE";
      return Math.min(Math.max(o.lateral + Math.sign(me - o.lateral || 1) * g, -edge), edge);
    }
  }
  r.intent = "";
  return line;
}

export function stepOffset(cur, target) {
  return moveTowards(cur, target, OFFSET_SLEW);
}

/** Detect pairwise overtakes with 0.25 m hysteresis; returns newly emitted event objects. */
export function detectOvertakes(entries, aheadMap, raceTimeS) {
  const events = [];
  for (let i = 0; i < entries.length; i++) {
    for (let j = i + 1; j < entries.length; j++) {
      const a = entries[i];
      const b = entries[j];
      if (a.finishTime >= 0 || b.finishTime >= 0) continue;
      const dd = a.distance - b.distance;
      const now = dd > OVERTAKE_HYST ? 1 : dd < -OVERTAKE_HYST ? -1 : 0;
      if (now === 0) continue;
      const key = `${i}:${j}`;
      const before = aheadMap.get(key);
      if (before !== undefined && before !== now) {
        const passer = now > 0 ? a : b;
        const passed = now > 0 ? b : a;
        passer.passes = (passer.passes || 0) + 1;
        events.push({ type: "pass", time: raceTimeS, text: `${passer.label} passes ${passed.label}`, actor: passer.label, target: passed.label });
      }
      aheadMap.set(key, now);
    }
  }
  return events;
}

export const STALL_STEPS = 2500; // 10 s
export const STALL_SPEED = 0.05;
export const STUCK_STEPS = 125; // 0.5 s
export const STUCK_SPEED = 0.3;
export const BACKOFF_STEPS = 300; // 1.2 s
export const OFF_TRACK = 1.0;

/** Choose the clearest candidate lane within +-2.5 m along track before respawning. */
export function safeSpawnLane(entries, idx, s, halfWidth) {
  const e = entries[idx];
  const edge = Math.max(0.35, halfWidth - MARGIN);
  let bestLane = e.lane;
  let bestClear = -1;
  for (const cand of [e.lane, edge, -edge, 0.0]) {
    let clear = 5.0;
    for (let k = 0; k < entries.length; k++) {
      if (k === idx || entries[k].finishTime >= 0) continue;
      if (Math.abs(entries[k].distance - s) < 2.5) {
        clear = Math.min(clear, Math.abs(entries[k].lateral - cand));
      }
    }
    if (clear > bestClear) {
      bestClear = clear;
      bestLane = cand;
    }
  }
  return bestLane;
}

/** Compose a single multi-creature MJCF XML string for MuJoCo WASM (or Python MuJoCo verification). */
export function composeRaceXml(track, slots, models, { includeAudience = true } = {}) {
  const usedCreatures = new Set(slots.map((s) => s.creature));
  const useAudience = Boolean(includeAudience && models.audience_worm3);
  const useSpider = Boolean(includeAudience && models.audience_spider8);
  if (useAudience) usedCreatures.add("audience_worm3");
  if (useSpider) usedCreatures.add("audience_spider8");

  const defaults = [];
  for (const cid of usedCreatures) {
    if (models[cid]?.defaultXml) defaults.push(models[cid].defaultXml);
  }

  const railLines = (track.rails || []).map((r) => {
    const q0 = Math.cos(r.yaw * 0.5).toFixed(8);
    const q3 = Math.sin(r.yaw * 0.5).toFixed(8);
    return `    <geom name="${r.name}" type="box" size="${r.half} 0.05 0.15" pos="${r.x} ${r.y} 0.15" quat="${q0} 0 0 ${q3}" rgba="0.85 0.25 0.15 1"/>`;
  });

  const bodies = [];
  const contacts = [];
  const actuators = [];

  for (let i = 0; i < slots.length; i++) {
    const s = slots[i];
    const tpl = models[s.creature];
    if (!tpl) throw new Error(`missing web model template for ${s.creature}`);
    const prefix = `slot${i}_`;
    bodies.push(tpl.bodyXml.replaceAll("__P__", prefix));
    if (tpl.contactXml) contacts.push(tpl.contactXml.replaceAll("__P__", prefix));
    if (tpl.actuatorXml) actuators.push(tpl.actuatorXml.replaceAll("__P__", prefix));
  }

  if (useAudience) {
    const wormTpl = models.audience_worm3;
    for (let w = 0; w < 2; w++) {
      const prefix = `worm${w}_`;
      bodies.push(wormTpl.bodyXml.replaceAll("__P__", prefix));
      if (wormTpl.contactXml) contacts.push(wormTpl.contactXml.replaceAll("__P__", prefix));
      if (wormTpl.actuatorXml) actuators.push(wormTpl.actuatorXml.replaceAll("__P__", prefix));
    }
  }

  if (useSpider) {
    const spiderTpl = models.audience_spider8;
    for (let sp = 0; sp < 2; sp++) {
      const prefix = `spider${sp}_`;
      bodies.push(spiderTpl.bodyXml.replaceAll("__P__", prefix));
      if (spiderTpl.contactXml) contacts.push(spiderTpl.contactXml.replaceAll("__P__", prefix));
      if (spiderTpl.actuatorXml) actuators.push(spiderTpl.actuatorXml.replaceAll("__P__", prefix));
    }
  }

  return (
    `<mujoco model="porace_web_${track.id}">\n` +
    '  <compiler angle="radian" autolimits="true"/>\n' +
    '  <option timestep="0.004" integrator="implicitfast" solver="Newton" iterations="10" ls_iterations="20" impratio="1.0" gravity="0 0 -9.81"/>\n' +
    "  <default>\n" +
    defaults.map((d) => `    ${d}`).join("\n") +
    "\n  </default>\n  <worldbody>\n" +
    '    <geom name="floor" type="plane" size="0 0 0.01" friction="1.0 0.005 0.0001"/>\n' +
    railLines.join("\n") +
    "\n" +
    bodies.map((b) => `    ${b}`).join("\n") +
    "\n  </worldbody>\n" +
    (contacts.length ? `  <contact>\n    ${contacts.join("\n    ")}\n  </contact>\n` : "") +
    `  <actuator>\n    ${actuators.join("\n    ")}\n  </actuator>\n` +
    "</mujoco>\n"
  );
}
