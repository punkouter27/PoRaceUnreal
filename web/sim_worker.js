// Web Worker running live 8-player MuJoCo WASM physics (250 Hz) + onnxruntime-web policies (50 Hz)
// plus optional sideline Audience Worm3 spectators. Zero Chaos, zero main-thread blocking.
import { CONTRACTS, buildRoleObs, mapRoleAction } from "./contract.gen.js";
import {
  BACKOFF_STEPS,
  CMD_SLEW_STEP,
  COUNTDOWN_STEPS,
  CTRL_DT,
  DECIMATION,
  DT,
  FALLEN_HEIGHT_FRAC,
  FALLEN_STEPS,
  OFF_TRACK,
  SPEED_SPREAD,
  STALL_SPEED,
  STALL_STEPS,
  STEER_GAIN,
  STUCK_SPEED,
  STUCK_STEPS,
  STUMBLE_Z,
  UPRIGHT_RECOVERY_DECISIONS,
  UPRIGHT_RECOVERY_HEIGHT_FRAC,
  UPRIGHT_RECOVERY_Z,
  YELLOW_COOLDOWN,
  YELLOW_SCALE,
  YELLOW_STEPS,
  buildTrackGeometry,
  composeRaceXml,
  computeTactic,
  createRng,
  detectOvertakes,
  gridPoses,
  lanePoint,
  leftOf,
  progress,
  safeSpawnLane,
  stepOffset,
  yawRemainder,
} from "./sim_core.js";

const MUJOCO_URL = "https://unpkg.com/mujoco-js@0.0.7/dist/mujoco_wasm.js";
const ORT_BASE = "https://unpkg.com/onnxruntime-web@1.20.1/dist/";
const ORT_URL = `${ORT_BASE}ort.wasm.min.mjs`;

let mujoco = null;
let ort = null;
let model = null;
let data = null;
let running = false;
let paused = false;
let timer = null;
let simLoopToken = 0;

const sessions = new Map();
let state = null;

async function ensureRuntimes() {
  if (!mujoco) {
    const mod = await import(MUJOCO_URL);
    const loadMujoco = mod.default || mod;
    mujoco = await loadMujoco();
    try {
      mujoco.FS.mkdir("/working");
    } catch {
      // already exists
    }
    try {
      mujoco.FS.mount(mujoco.MEMFS, { root: "." }, "/working");
    } catch {
      // already mounted
    }
  }
  if (!ort) {
    ort = await import(ORT_URL);
    ort.env.wasm.numThreads = 1;
    ort.env.wasm.wasmPaths = ORT_BASE;
  }
}

async function getSession(url) {
  if (!sessions.has(url)) {
    sessions.set(url, ort.InferenceSession.create(url, { executionProviders: ["wasm"] }));
  }
  return sessions.get(url);
}

function findObjId(objType, name) {
  const fn = mujoco.mj_name2id;
  const id = fn.call(mujoco, model, objType.value ?? objType, name);
  return id;
}

function freeModel() {
  if (data) {
    try {
      data.delete();
    } catch {
      // ignore
    }
    data = null;
  }
  if (model) {
    try {
      model.delete();
    } catch {
      // ignore
    }
    model = null;
  }
}

function resolveActor(creatureId, prefix, tpl) {
  const contract = CONTRACTS[creatureId];
  const m = model;
  const joints = contract.morphology.joints;
  const actIds = joints.map((j) => findObjId(mujoco.mjtObj.mjOBJ_ACTUATOR, prefix + j.actuator));
  const jntIds = joints.map((j) => findObjId(mujoco.mjtObj.mjOBJ_JOINT, prefix + j.name));
  const qadr = jntIds.map((j) => m.jnt_qposadr[j]);
  const vadr = jntIds.map((j) => m.jnt_dofadr[j]);
  const rootBodyId = findObjId(mujoco.mjtObj.mjOBJ_BODY, prefix + contract.morphology.root_body);
  const rootJnt = m.body_jntadr[rootBodyId];
  const rootQ = m.jnt_qposadr[rootJnt];
  const rootV = m.jnt_dofadr[rootJnt];
  const defaults = joints.map((j) => Number(j.default || 0));

  const bodyNames = new Set([contract.morphology.root_body]);
  for (const [a, b] of tpl.segments || []) {
    bodyNames.add(a);
    bodyNames.add(b);
  }
  const bodyIds = {};
  for (const bn of bodyNames) {
    bodyIds[bn] = findObjId(mujoco.mjtObj.mjOBJ_BODY, prefix + bn);
  }

  return {
    creature: creatureId,
    prefix,
    contract,
    actIds,
    qadr,
    vadr,
    rootBodyId,
    rootQ,
    rootV,
    defaults,
    bodyIds,
    segments: tpl.segments || [],
    homeHeight: tpl.homeHeight,
    nAction: Number(contract.action.n_action),
    qBuf: new Float32Array(qadr.length),
    dqBuf: new Float32Array(vadr.length),
    obsBuf: new Float32Array(Number(contract.observation?.n_obs || 67)),
    lastAction: new Float32Array(Number(contract.action.n_action)),
    cmd: [0, 0, 0],
    target: [0, 0, 0],
    decisions: 0,
    phase: 0,
    fallenSteps: 0,
    uprightDecisions: 0,
    mode: "loco",
    state: "RACING",
    torqueStress: 0,
    instability: 0,
    footImpulseN: 0,
    meanJointVel: 0,
    resets: 0,
  };
}

function resetActorToSpawn(actor, x, y, z, yaw) {
  const q = data.qpos;
  const v = data.qvel;
  const c = data.ctrl;
  for (let k = 0; k < 6; k++) v[actor.rootV + k] = 0;
  for (const va of actor.vadr) v[va] = 0;
  q[actor.rootQ] = x;
  q[actor.rootQ + 1] = y;
  q[actor.rootQ + 2] = z;
  q[actor.rootQ + 3] = Math.cos(yaw * 0.5);
  q[actor.rootQ + 4] = 0;
  q[actor.rootQ + 5] = 0;
  q[actor.rootQ + 6] = Math.sin(yaw * 0.5);
  for (let i = 0; i < actor.qadr.length; i++) {
    q[actor.qadr[i]] = actor.defaults[i];
    c[actor.actIds[i]] = actor.defaults[i];
  }
  actor.lastAction.fill(0);
  actor.cmd = [0, 0, 0];
  actor.phase = 0;
  actor.decisions = 0;
  actor.fallenSteps = 0;
  actor.uprightDecisions = 0;
  actor.mode = "loco";
  actor.state = "RACING";
}

function upZ(actor) {
  const qx = data.qpos[actor.rootQ + 4];
  const qy = data.qpos[actor.rootQ + 5];
  return 1.0 - 2.0 * (qx * qx + qy * qy);
}

function yawOf(actor) {
  const w = data.qpos[actor.rootQ + 3];
  const x = data.qpos[actor.rootQ + 4];
  const y = data.qpos[actor.rootQ + 5];
  const z = data.qpos[actor.rootQ + 6];
  return Math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z));
}

function fillObs(actor, cmdOverride = null) {
  const c = cmdOverride || actor.cmd;
  const q = actor.qBuf;
  const dq = actor.dqBuf;
  let velSum = 0;
  let errSum = 0;
  for (let i = 0; i < actor.qadr.length; i++) {
    q[i] = data.qpos[actor.qadr[i]];
    dq[i] = data.qvel[actor.vadr[i]];
    velSum += Math.abs(dq[i]);
    errSum += Math.abs(data.ctrl[actor.actIds[i]] - q[i]);
  }
  actor.meanJointVel = actor.qadr.length > 0 ? velSum / actor.qadr.length : 0;
  actor.torqueStress = Math.min(1, actor.qadr.length > 0 ? (errSum / actor.qadr.length) * 1.4 : 0);
  const imuQuat = [
    data.qpos[actor.rootQ + 3],
    data.qpos[actor.rootQ + 4],
    data.qpos[actor.rootQ + 5],
    data.qpos[actor.rootQ + 6],
  ];
  const gyro = [data.qvel[actor.rootV + 3], data.qvel[actor.rootV + 4], data.qvel[actor.rootV + 5]];
  const up = 1.0 - 2.0 * (imuQuat[1] * imuQuat[1] + imuQuat[2] * imuQuat[2]);
  const wMag = Math.hypot(gyro[0], gyro[1]);
  actor.instability = Math.max(Math.min(1, Math.max(0, (0.92 - up) / 0.45)), Math.min(1, (wMag / 3.5) * 0.85));
  return buildRoleObs(actor.contract, { q, dq, imuQuat, gyro }, actor.lastAction, c, actor.decisions * CTRL_DT);
}

function applyAction(actor, raw, offset = 0) {
  for (let i = 0; i < actor.nAction; i++) {
    const val = raw[offset + i];
    if (!Number.isFinite(val)) {
      state.nanInf++;
      actor.lastAction[i] = 0;
    } else {
      actor.lastAction[i] = val;
    }
  }
  const targets = mapRoleAction(actor.contract, actor.lastAction);
  for (let i = 0; i < actor.actIds.length; i++) {
    data.ctrl[actor.actIds[i]] = targets[i];
  }
  actor.decisions++;
}

async function decideBatch(url, items) {
  if (items.length === 0) return 0;
  const session = await getSession(url);
  const obsList = items.map((it) => fillObs(it.actor, it.cmd));
  const B = items.length;
  const nObs = obsList[0].length;
  const t0 = performance.now();
  if (B > 1 && !state.batchDisabled.has(url)) {
    try {
      const key = `${url}:${B}:${nObs}`;
      let packed = state.batchBufs.get(key);
      if (!packed) {
        packed = new Float32Array(B * nObs);
        state.batchBufs.set(key, packed);
      }
      for (let i = 0; i < B; i++) packed.set(obsList[i], i * nObs);
      const out = await session.run({ [session.inputNames[0]]: new ort.Tensor("float32", packed, [B, nObs]) });
      const raw = out[session.outputNames[0]].data;
      const ms = (performance.now() - t0) / B;
      for (let i = 0; i < B; i++) applyAction(items[i].actor, raw, i * items[i].actor.nAction);
      return ms;
    } catch {
      // Model exported with static batch=1; disable batching for this session URL only.
      state.batchDisabled.add(url);
    }
  }
  for (let i = 0; i < B; i++) {
    const out = await session.run({ [session.inputNames[0]]: new ort.Tensor("float32", obsList[i], [1, nObs]) });
    applyAction(items[i].actor, out[session.outputNames[0]].data, 0);
  }
  return (performance.now() - t0) / B;
}

function packBodies(actors) {
  const out = [];
  for (const a of actors) {
    const segs = [];
    for (const [b1, b2] of a.segments) {
      const i1 = a.bodyIds[b1];
      const i2 = a.bodyIds[b2];
      if (i1 < 0 || i2 < 0) continue;
      segs.push([
        data.xpos[i1 * 3],
        data.xpos[i1 * 3 + 1],
        data.xpos[i1 * 3 + 2],
        data.xpos[i2 * 3],
        data.xpos[i2 * 3 + 1],
        data.xpos[i2 * 3 + 2],
      ]);
    }
    const rx = data.qpos[a.rootQ];
    const ry = data.qpos[a.rootQ + 1];
    const rz = data.qpos[a.rootQ + 2];
    out.push({ root: [rx, ry, rz], segs });
  }
  return out;
}

function postSnapshot() {
  if (!state) return;
  const standings = state.entries
    .slice()
    .sort((a, b) => {
      const ka = a.finishTime >= 0 ? 1e6 - a.finishTime : a.distance;
      const kb = b.finishTime >= 0 ? 1e6 - b.finishTime : b.distance;
      return kb - ka;
    })
    .map((e, rank) => ({
      rank: rank + 1,
      slot: e.slot,
      label: e.label,
      color: e.color,
      creature: e.creature,
      brain: e.brain,
      distance: e.distance,
      lap: e.lap,
      finishTime: e.finishTime,
      state: e.actor.state,
      recovering: e.actor.mode === "getup" || e.actor.state === "FALLEN",
      resets: e.actor.resets,
      intent: e.intent || "",
      torqueStress: e.actor.torqueStress || 0,
      instability: e.actor.instability || 0,
      meanJointVel: e.actor.meanJointVel || 0,
      cmd: [e.actor.cmd[0], e.actor.cmd[1], e.actor.cmd[2]],
      yaw: yawOf(e.actor),
      root: [data.qpos[e.actor.rootQ], data.qpos[e.actor.rootQ + 1], data.qpos[e.actor.rootQ + 2]],
    }));

  const pendingEvents = state.events.splice(0, state.events.length);

  const avgInfer = state.inferSamples.length
    ? state.inferSamples.reduce((a, b) => a + b, 0) / state.inferSamples.length
    : 0;

  postMessage({
    type: "snapshot",
    trackId: state.track.id,
    trackName: state.track.displayName,
    totalLength: state.total,
    laps: state.laps,
    seed: state.seed,
    phase: state.phase,
    raceTime: state.raceStart >= 0 ? (state.step - state.raceStart) * DT : 0,
    countdownLeft: Math.max(0, (COUNTDOWN_STEPS - state.step) * DT),
    yellow: state.yellowOut,
    simHz: state.simHz,
    inferMs: avgInfer,
    nanInf: state.nanInf,
    maxPenCm: state.maxPenCm || 0,
    events: pendingEvents,
    standings,
    racerBodies: packBodies(state.entries.map((e) => e.actor)),
    wormBodies: packBodies(state.worms.map((w) => w.actor)),
  });
}

async function startRace(cfg) {
  const token = ++simLoopToken;
  running = false;
  paused = false;
  if (timer) {
    clearTimeout(timer);
    timer = null;
  }

  postMessage({ type: "status", message: "Loading MuJoCo WASM & UNITE ONNX brains…" });
  await ensureRuntimes();
  if (token !== simLoopToken) return;

  const { track, slots, models, packages, laps, handicap, includeAudience, seed } = cfg;
  const pkgByName = new Map(packages.map((p) => [p.name, p]));
  const g = buildTrackGeometry(track);

  // Preload unique ONNX sessions.
  const brainUrls = new Set(slots.map((s) => pkgByName.get(s.brain)?.policyUrl).filter(Boolean));
  for (const s of slots) {
    if (s.getupBrain && pkgByName.has(s.getupBrain)) brainUrls.add(pkgByName.get(s.getupBrain).policyUrl);
  }
  const wormPkg = includeAudience ? packages.find((p) => p.role === "spectator" && p.creature === "audience_worm3") : null;
  const spiderPkg = includeAudience
    ? (packages.find((p) => p.name === "audience_spider8_bob_dance_v2")
      || packages.find((p) => p.role === "spectator" && p.creature === "audience_spider8"))
    : null;
  if (wormPkg) brainUrls.add(wormPkg.policyUrl);
  if (spiderPkg) brainUrls.add(spiderPkg.policyUrl);
  await Promise.all([...brainUrls].map((u) => getSession(u)));
  if (token !== simLoopToken) return;

  freeModel();
  const xml = composeRaceXml(track, slots, models, { includeAudience: Boolean(wormPkg || spiderPkg) });
  mujoco.FS.writeFile("/working/race.xml", xml);
  model = mujoco.MjModel.loadFromXML("/working/race.xml");
  data = new mujoco.MjData(model);
  mujoco.mj_resetData(model, data);

  const rng = createRng(seed);
  // Interactive realism: widen staggered rows (1.5 m -> 2.2 m) and put faster cruise racers up front.
  const rawPoses = gridPoses(track, slots.length).map(([sOff, lane]) => [sOff * (2.2 / 1.5), lane]);
  rawPoses.sort((a, b) => (a[0] !== b[0] ? b[0] - a[0] : b[1] - a[1]));
  const useLaps = g.closed ? Math.min(5, Math.max(1, laps || g.defaultLaps)) : 1;
  const total = g.length * useLaps;

  let fastest = 0;
  const entries = slots.map((s, i) => {
    const tpl = models[s.creature];
    const pkg = pkgByName.get(s.brain);
    const actor = resolveActor(s.creature, `slot${i}_`, tpl);
    const baseCruise = pkg?.vxMax > 0 ? Math.min(tpl.cruise, pkg.vxMax) : tpl.cruise;
    const baseYaw = pkg?.wzMax > 0 ? Math.min(tpl.maxYawRate, pkg.wzMax) : tpl.maxYawRate;
    const speed = baseCruise * (1.0 - SPEED_SPREAD * rng.uniform());
    fastest = Math.max(fastest, speed);
    return {
      slot: i,
      label: s.label,
      color: s.color,
      creature: s.creature,
      brain: s.brain,
      locoUrl: pkg.policyUrl,
      getupUrl: s.getupBrain && pkgByName.has(s.getupBrain) ? pkgByName.get(s.getupBrain).policyUrl : null,
      maxYaw: baseYaw,
      actor,
      sOff: 0,
      lane: 0,
      speed,
      aggression: rng.uniform(),
      width: tpl.width || 0.35,
      offset: 0,
      intent: "",
      passing: -1,
      passes: 0,
      wasDown: false,
      state: "RACING",
      tacticHoldUntil: 0,
      heldLat: 0,
      stalledSteps: 0,
      stuckSteps: 0,
      unstickChain: 0,
      unstickDist: 0,
      backoffSteps: 0,
      postResetSteps: 0,
      headStart: 0,
      spawnS: 0,
      spawnPose: [0, 0, tpl.homeHeight, 0],
      distance: 0,
      lateral: 0,
      segment: 0,
      lap: 0,
      checkpoint: 0,
      finishTime: -1,
    };
  });

  // Assign faster entries to front rows
  const orderBySpeed = entries.slice().sort((a, b) => b.speed - a.speed);
  orderBySpeed.forEach((e, rank) => {
    e.sOff = rawPoses[rank][0];
    e.lane = rawPoses[rank][1];
    e.lateral = e.lane;
    e.heldLat = e.lane;
  });

  for (const e of entries) {
    e.headStart = handicap ? Math.min(0.5 * total, total * (1.0 - e.speed / fastest)) : 0.0;
    e.distance = Math.max(0, e.headStart);
    e.segment = e.headStart <= 0 && e.sOff < 0 ? 0 : Math.floor(e.headStart / Math.max(1e-6, g.length)) % g.n;
    e.lap = g.closed ? Math.floor(e.headStart / g.length) : 0;
    const sSpawn = e.headStart + e.sOff;
    const { p, t } = lanePoint(g, sSpawn, e.lane);
    const yaw = Math.atan2(t[1], t[0]);
    e.spawnS = sSpawn;
    e.spawnPose = [p[0], p[1], e.actor.homeHeight, yaw];
    resetActorToSpawn(e.actor, p[0], p[1], e.actor.homeHeight, yaw);
  }

  const worms = [];
  if (wormPkg) {
    const wormTpl = models.audience_worm3;
    const lat = track.halfWidth + 0.9;
    for (let w = 0; w < 2; w++) {
      const actor = resolveActor("audience_worm3", `worm${w}_`, wormTpl);
      const wx = w === 0 ? 8.0 : 18.0;
      const wy = w === 0 ? lat : -lat;
      resetActorToSpawn(actor, wx, wy, wormTpl.homeHeight, w === 0 ? 0 : Math.PI);
      worms.push({ actor, url: wormPkg.policyUrl, dir: w === 0 ? 1 : -1, centerX: wx });
    }
  }

  const spiders = [];
  if (spiderPkg && models.audience_spider8) {
    const spiderTpl = models.audience_spider8;
    const lat = track.halfWidth + 1.05;
    for (let sp = 0; sp < 2; sp++) {
      const actor = resolveActor("audience_spider8", `spider${sp}_`, spiderTpl);
      const sx = sp === 0 ? 12.0 : 22.0;
      const sy = sp === 0 ? lat : -lat;
      const syaw = sp === 0 ? -Math.PI / 2 : Math.PI / 2;
      resetActorToSpawn(actor, sx, sy, spiderTpl.homeHeight, syaw);
      spiders.push({ actor, url: spiderPkg.policyUrl });
    }
  }

  mujoco.mj_forward(model, data);

  state = {
    track: g,
    laps: useLaps,
    total,
    seed,
    entries,
    worms,
    spiders,
    phase: "Countdown",
    step: 0,
    raceStart: -1,
    finished: 0,
    yellowOut: false,
    yellowSince: -1,
    yellowEnd: -100000,
    nanInf: 0,
    maxPenCm: 0,
    inferSamples: [],
    ahead: new Map(),
    events: [],
    batchDisabled: new Set(),
    batchBufs: new Map(),
    simHz: 0,
    hzSteps: 0,
    hzT0: performance.now(),
    lastPost: 0,
  };

  running = true;
  postMessage({ type: "ready" });
  postSnapshot();
  scheduleLoop(token);
}

function scheduleLoop(token) {
  if (!running || token !== simLoopToken) return;
  timer = setTimeout(async () => {
    if (!running || token !== simLoopToken) return;
    if (paused) {
      scheduleLoop(token);
      return;
    }
    const chunkSteps = 10; // 40 ms of sim time per slice
    try {
      for (let k = 0; k < chunkSteps; k++) {
        await stepOnce();
        if (!running || paused || token !== simLoopToken) break;
      }
      const now = performance.now();
      state.hzSteps += chunkSteps;
      if (now - state.hzT0 >= 400) {
        state.simHz = (state.hzSteps * 1000) / (now - state.hzT0);
        state.hzSteps = 0;
        state.hzT0 = now;
      }
      if (now - state.lastPost >= 33 || state.phase === "Finished") {
        state.lastPost = now;
        postSnapshot();
      }
      if (state.phase === "Finished") {
        running = false;
        return;
      }
    } catch (err) {
      running = false;
      postMessage({ type: "error", message: String(err?.message || err) });
      return;
    }
    scheduleLoop(token);
  }, 0);
}

async function stepOnce() {
  const g = state.track;
  if (state.phase === "Countdown" && state.step >= COUNTDOWN_STEPS) {
    state.phase = "Racing";
    state.raceStart = state.step;
  }
  const rt = state.raceStart >= 0 ? (state.step - state.raceStart) * DT : 0;

  let nDown = 0;
  for (const e of state.entries) {
    const a = e.actor;
    const up = upZ(a);
    const z = data.qpos[a.rootQ + 2];
    const isFallen = up <= 0 || z < FALLEN_HEIGHT_FRAC * a.homeHeight;
    if (isFallen) {
      a.state = "FALLEN";
      if (e.getupUrl && a.mode !== "getup") {
        a.mode = "getup";
        a.uprightDecisions = 0;
        a.cmd = [0, 0, 0];
      }
    } else if (up < STUMBLE_Z) {
      a.state = "STUMBLE";
    } else {
      a.state = "RACING";
    }
    if (a.state === "FALLEN" || a.mode === "getup") a.fallenSteps++;
    else if (a.state === "RACING" && a.mode === "loco") a.fallenSteps = 0;

    const vxBody = data.qvel[a.rootV];
    const vyBody = data.qvel[a.rootV + 1];
    const spd2 = vxBody * vxBody + vyBody * vyBody;
    const wantsMove = Math.abs(a.target[0]) + Math.abs(a.target[1]) + Math.abs(a.target[2]) > 0.1;
    e.stalledSteps = state.phase === "Racing" && e.finishTime < 0 && wantsMove && spd2 < STALL_SPEED * STALL_SPEED ? e.stalledSteps + 1 : 0;

    if (!Number.isFinite(z) || a.fallenSteps > FALLEN_STEPS || e.stalledSteps > STALL_STEPS) {
      if (!Number.isFinite(z)) state.nanInf++;
      const sCp = e.checkpoint * g.checkpointSpacing;
      const clearLane = safeSpawnLane(state.entries, state.entries.indexOf(e), sCp, g.halfWidth);
      const { p, t } = lanePoint(g, sCp, clearLane);
      e.spawnS = sCp;
      e.spawnPose = [p[0], p[1], a.homeHeight, Math.atan2(t[1], t[0])];
      resetActorToSpawn(a, p[0], p[1], a.homeHeight, Math.atan2(t[1], t[0]));
      a.resets++;
      e.stalledSteps = 0;
      e.postResetSteps = 250;
      if (e.spawnS <= 0) {
        e.segment = 0;
        e.lap = 0;
      }
    }
    if (e.finishTime < 0 && (a.state === "FALLEN" || a.mode === "getup")) nDown++;

    if (state.phase !== "Racing" || e.finishTime >= 0) {
      a.target = [0, 0, 0];
      continue;
    }

    const pos = [data.qpos[a.rootQ], data.qpos[a.rootQ + 1]];
    const pr = progress(g, e, pos);
    e.distance = Math.min(pr.distance, state.total);
    e.lateral = pr.lateral;
    if (pr.distance >= state.total) {
      e.finishTime = rt;
      state.finished++;
      a.target = [0, 0, 0];
      continue;
    }
    const cp = Math.floor(pr.distance / g.checkpointSpacing);
    if (cp > e.checkpoint) {
      e.checkpoint = cp;
      const sCp = cp * g.checkpointSpacing;
      const { p, t } = lanePoint(g, sCp, e.lane);
      e.spawnS = sCp;
      e.spawnPose = [p[0], p[1], a.homeHeight, Math.atan2(t[1], t[0])];
    }
    const latErrBase = e.lane + e.offset;
    e.state = a.state;
    const idxE = state.entries.indexOf(e);
    let tgtLat = e.lane;
    if (state.step < e.tacticHoldUntil && e.intent) {
      tgtLat = e.heldLat;
    } else {
      tgtLat = computeTactic(state.entries, idxE, e.lane, g.halfWidth, true);
      if (e.intent) {
        e.heldLat = tgtLat;
        e.tacticHoldUntil = state.step + 150; // 0.6 s commitment hysteresis
      }
    }
    e.offset = stepOffset(e.offset, tgtLat - e.lane);
    const look = lanePoint(g, pr.distance + g.lookAhead, e.lane);
    const lVec = leftOf(look.t);
    const tx = look.p[0] + lVec[0] * e.offset;
    const ty = look.p[1] + lVec[1] * e.offset;
    const err = yawRemainder(Math.atan2(ty - pos[1], tx - pos[0]) - yawOf(a));
    const tiltDamp = Math.min(1.0, Math.max(0.25, (up - 0.55) / 0.3));
    const wz = Math.max(-e.maxYaw, Math.min(e.maxYaw, STEER_GAIN * err)) * tiltDamp;
    let resetScale = 1.0;
    if (e.postResetSteps > 0) {
      e.postResetSteps--;
      resetScale = 0.4 + 0.6 * (1.0 - e.postResetSteps / 250);
    }
    let vx = e.speed * resetScale * (state.yellowOut ? YELLOW_SCALE : 1.0) * Math.max(0.3, Math.cos(err));
    if (!state.yellowOut && e.passing < 0) {
      for (const o of state.entries) {
        if (o === e || o.finishTime >= 0) continue;
        const ds = o.distance - e.distance;
        if (ds > 0.6 && ds < 2.2 && Math.abs(o.lateral - e.lateral) < 0.45) {
          vx = Math.min(e.speed, vx * 1.04);
          if (!e.intent) e.intent = "DRAFT";
          break;
        }
      }
    }
    const latErr = latErrBase - pr.lateral;
    let vy = Math.abs(latErr) > 0.1 && Math.abs(err) < 0.5 ? Math.max(-0.25, Math.min(0.25, latErr)) * tiltDamp : 0;
    // Unstick/backoff recovery matching RaceRules.cpp
    const stuck = a.mode === "loco" && a.cmd[0] > 0.5 && spd2 < STUCK_SPEED * STUCK_SPEED;
    e.stuckSteps = stuck ? e.stuckSteps + 1 : 0;
    if (e.stuckSteps > STUCK_STEPS) {
      a.cmd = [0, 0, 0];
      e.stuckSteps = 0;
      e.unstickChain = pr.distance - e.unstickDist < 0.3 ? e.unstickChain + 1 : 1;
      e.unstickDist = pr.distance;
      if (e.unstickChain >= 6) {
        e.backoffSteps = BACKOFF_STEPS;
        e.unstickChain = 0;
      }
    }
    if (e.backoffSteps > 0) {
      e.backoffSteps--;
      vx = -0.35;
      vy = 0;
    }
    a.target = [vx, vy, wz];
    if (Math.abs(pr.lateral) > g.halfWidth + OFF_TRACK) {
      const sCp = e.checkpoint * g.checkpointSpacing;
      const clearLane = safeSpawnLane(state.entries, idxE, sCp, g.halfWidth);
      const { p, t } = lanePoint(g, sCp, clearLane);
      resetActorToSpawn(a, p[0], p[1], a.homeHeight, Math.atan2(t[1], t[0]));
      a.resets++;
      e.postResetSteps = 250;
      e.segment = sCp <= 0 ? 0 : Math.floor(sCp / Math.max(1e-6, g.length)) % g.n;
      e.lap = g.closed ? Math.floor(sCp / g.length) : 0;
    }
    if (a.state === "FALLEN" && !e.wasDown) {
      e.wasDown = true;
      state.events.push({ type: "fall", time: rt, text: `${e.label} went down!`, actor: e.label });
    } else if (a.state === "RACING" && e.wasDown) {
      e.wasDown = false;
    }
  }

  if (state.phase === "Racing") {
    for (const ev of detectOvertakes(state.entries, state.ahead, rt)) {
      state.events.push(ev);
    }
  }

  // Yellow flag
  const prevYellow = state.yellowOut;
  const wantYellow = state.phase === "Racing" && state.entries.length >= 3 && nDown >= 2;
  if (!state.yellowOut && wantYellow && state.step - state.yellowEnd > YELLOW_COOLDOWN) {
    state.yellowOut = true;
    state.yellowSince = state.step;
  } else if (state.yellowOut && (nDown < 2 || state.step - state.yellowSince > YELLOW_STEPS || state.phase !== "Racing")) {
    state.yellowOut = false;
    state.yellowEnd = state.step;
  }
  if (state.yellowOut !== prevYellow) {
    state.events.push({
      type: state.yellowOut ? "yellow" : "green",
      time: rt,
      text: state.yellowOut ? "Yellow Flag! Field slowed to 80% pace." : "Green Flag — back to racing!",
    });
  }

  // Group 50 Hz brain decisions by policy URL for batched ONNX execution.
  const batches = new Map();
  const pushBatch = (url, actor, cmd = null) => {
    if (!batches.has(url)) batches.set(url, []);
    batches.get(url).push({ actor, cmd });
  };

  for (const e of state.entries) {
    const a = e.actor;
    if (a.phase % DECIMATION === 0) {
      if (a.mode === "getup" && e.getupUrl) {
        pushBatch(e.getupUrl, a, [0, 0, 0]);
        if (upZ(a) > UPRIGHT_RECOVERY_Z && data.qpos[a.rootQ + 2] >= UPRIGHT_RECOVERY_HEIGHT_FRAC * a.homeHeight) {
          a.uprightDecisions++;
          if (a.uprightDecisions >= UPRIGHT_RECOVERY_DECISIONS) {
            a.mode = "loco";
            a.uprightDecisions = 0;
            a.fallenSteps = 0;
            a.cmd = [0, 0, 0];
          }
        } else {
          a.uprightDecisions = 0;
        }
      } else {
        for (let k = 0; k < 3; k++) {
          const d = Math.max(-CMD_SLEW_STEP, Math.min(CMD_SLEW_STEP, a.target[k] - a.cmd[k]));
          a.cmd[k] += d;
        }
        pushBatch(e.locoUrl, a, null);
      }
    }
    a.phase++;
  }

  // Sideline Audience Worm3 spectators patrol back and forth along the rails.
  for (const w of state.worms) {
    const a = w.actor;
    if (a.phase % DECIMATION === 0) {
      const wx = data.qpos[a.rootQ];
      if (wx > w.centerX + 4) w.dir = -1;
      else if (wx < w.centerX - 4) w.dir = 1;
      pushBatch(w.url, a, [0.12 * w.dir, 0, 0]);
    }
    a.phase++;
  }

  // Sideline Audience Spider8 spectators cheer along the rails.
  for (const sp of state.spiders || []) {
    const a = sp.actor;
    if (a.phase % DECIMATION === 0) {
      pushBatch(sp.url, a, [0, 0, 0]);
    }
    a.phase++;
  }

  for (const [url, items] of batches) {
    const ms = await decideBatch(url, items);
    state.inferSamples.push(ms);
    if (state.inferSamples.length > 60) state.inferSamples.shift();
  }

  mujoco.mj_step(model, data);
  // Live ContactAudit max penetration depth (cm) sampled at 25 Hz; free Emscripten vector/element wrappers to prevent WASM heap leak.
  if (state.step % 10 === 0 && data.ncon > 0) {
    const contacts = data.contact;
    if (contacts) {
      try {
        const n = typeof contacts.size === "function" ? contacts.size() : Math.min(data.ncon, contacts.length || 0);
        let deepM = 0;
        for (let ci = 0; ci < n; ci++) {
          const c = typeof contacts.get === "function" ? contacts.get(ci) : contacts[ci];
          const dist = c?.dist ?? 0;
          if (dist < 0 && -dist > deepM) deepM = -dist;
          c?.delete?.();
        }
        state.maxPenCm = Math.max(state.maxPenCm || 0, deepM * 100);
      } finally {
        contacts.delete?.();
      }
    }
  }
  state.step++;
  if (state.phase === "Racing" && state.finished === state.entries.length) {
    state.phase = "Finished";
    const winner = state.entries.find((e) => e.finishTime >= 0);
    if (winner) {
      state.events.push({ type: "finish", time: rt, text: `Checkered flag! ${winner.label} takes P1!` });
    }
  }
}

onmessage = async (ev) => {
  const msg = ev.data;
  if (!msg) return;
  if (msg.type === "start") {
    try {
      await startRace(msg);
    } catch (err) {
      running = false;
      postMessage({ type: "error", message: String(err?.message || err) });
    }
  } else if (msg.type === "pause") {
    paused = Boolean(msg.paused);
  } else if (msg.type === "stop") {
    simLoopToken++;
    running = false;
    paused = false;
    if (timer) {
      clearTimeout(timer);
      timer = null;
    }
    freeModel();
    state = null;
  }
};
