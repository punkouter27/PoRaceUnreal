"""Sideline UNITE v4 audience_worm3 on PoRaceUnreal's race tracks.

    cd tools/racesim
    python -m racelib.audience_worm --track flat_oval --seconds 10
    python -m racelib.audience_worm --track flat_oval --seconds 6 --record ../../docs/parity/audience_worm3_crawl_patrol_v1.json
    python -m racelib.audience_worm --track flat_oval --viewer

Mounts the self-contained ``unite/models/audience_worm3/creature.xml`` outside the left rail of
``data/assets/tracks/<track>.xml`` (stripping the legacy racers and track ``<option>``) with the
worm's exact UNITE v4 contract physics (R15/R19: 0.005 s, decimation 4, implicitfast, Newton).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import pathlib
import tempfile
import time
import xml.etree.ElementTree as ET

import mujoco
import numpy as np

from racelib import role_obs
from racelib.track import Track, left

ROOT = pathlib.Path(__file__).resolve().parents[3]
CREATURE = "audience_worm3"
DEFAULT_POLICY = ROOT / "unite" / "brains" / "audience_worm3_crawl_patrol_v1" / "policy.onnx"
LOCK_FILE = ROOT / "contracts.lock.json"
HOME_Z = 0.045
TRACK_STRIP = ("compiler", "option", "size", "default", "asset", "contact", "actuator", "sensor", "keyframe")
INTEGRATORS = {0: "Euler", 1: "RK4", 2: "implicit", 3: "implicitfast"}
CONES = {0: "pyramidal", 1: "elliptic"}
SOLVERS = {0: "PGS", 1: "CG", 2: "Newton"}
JACOBIANS = {0: "dense", 1: "sparse", 2: "auto"}
RAIL_CLEARANCE_M = 0.65
PATROL_HALF_SPAN_M = 1.5
PATROL_SPEED_MPS = 0.13
GAIT_PERIOD_S = 0.8


def creature_dir() -> pathlib.Path:
    cdir = role_obs.creature_dir(CREATURE)
    if cdir is None:
        raise SystemExit(f"no UNITE contract for {CREATURE}; stop and report (R28)")
    return cdir


def load_contract() -> dict:
    return role_obs.contract_for(CREATURE)


def verify_lock(contract: dict) -> None:
    if not LOCK_FILE.is_file():
        raise role_obs.ContractMismatch(f"missing {LOCK_FILE}")
    lock = json.loads(LOCK_FILE.read_text(encoding="utf-8"))
    for entry in lock.get("creatures", []):
        if entry.get("id") != CREATURE:
            continue
        if int(entry.get("contract_version", 0)) != int(contract["contract_version"]):
            raise role_obs.ContractMismatch(f"{CREATURE}: lock contract_version mismatch")
        if entry.get("mujoco") != contract["physics"]["mujoco"]:
            raise role_obs.ContractMismatch(f"{CREATURE}: lock mujoco version mismatch")
        for key in ("interface_sha256", "morphology_sha256", "physics_sha256"):
            if entry["hashes"].get(key) != contract["hashes"][key]:
                raise role_obs.ContractMismatch(f"{CREATURE}: lock {key} mismatch")
        return
    raise role_obs.ContractMismatch(f"{CREATURE}: missing from contracts.lock.json")


def sideline_spawns(track_id: str) -> list[tuple[float, float, float, float, float, float]]:
    """Return 4 (x, y, yaw_rad, s, lateral, initial_dir) sideline spectator slots beside the track."""
    track = Track.load(track_id)
    L = track.length
    clearance = track.half_width + RAIL_CLEARANCE_M
    slots = (
        (
            (min(6.0, L * 0.12), 1.0, 1.0),
            (min(14.0, L * 0.22), -1.0, -1.0),
            (L * 0.56, 1.0, 1.0),
            (L * 0.64, -1.0, -1.0),
        )
        if track.closed
        else (
            (min(6.0, L * 0.10), 1.0, 1.0),
            (min(14.0, L * 0.20), -1.0, -1.0),
            (L * 0.45, 1.0, 1.0),
            (L * 0.75, -1.0, -1.0),
        )
    )
    out = []
    for s, side, init_dir in slots:
        pt, tan = track.point_at(s)
        lft = left(tan)
        lateral = side * clearance
        x = pt[0] + lft[0] * lateral
        y = pt[1] + lft[1] * lateral
        yaw = math.atan2(tan[1], tan[0])
        out.append((float(x), float(y), float(yaw), float(s), float(lateral), float(init_dir)))
    return out


def sideline_spawn(track_id: str, slot: int = 0) -> tuple[float, float, float, float, float]:
    """Return (x, y, yaw_rad, s, lateral) for one sideline spectator slot (0..3)."""
    x, y, yaw, s, lateral, _ = sideline_spawns(track_id)[slot]
    return x, y, yaw, s, lateral


def guest_track(track_id: str, tmp: pathlib.Path) -> pathlib.Path:
    """Strip legacy racers and track <option> from data/assets/tracks/<track>.xml; keep floor + rails."""
    track_xml = ROOT / "data" / "assets" / "tracks" / f"{track_id}.xml"
    if not track_xml.is_file():
        raise SystemExit(f"missing track XML: {track_xml}")
    root = ET.parse(track_xml).getroot()
    for tag in TRACK_STRIP:
        for el in root.findall(tag):
            root.remove(el)
    world = root.find("worldbody")
    if world is None:
        raise SystemExit(f"track XML {track_xml} has no <worldbody>")
    for el in list(world):
        if el.tag in ("body", "frame"):
            world.remove(el)
    for g in world.iter("geom"):
        if g.get("material") or g.get("mesh") or g.get("class"):
            raise SystemExit(f"track geom {g.get('name')} needs a stripped asset/default; update guest_track")
    out = tmp / f"{track_id}_audience_guest.xml"
    ET.ElementTree(root).write(out, encoding="unicode")
    return out


def host_xml(contract: dict, track_id: str, track_path: pathlib.Path, slot: int = 0) -> str:
    o = contract["physics"]["option"]
    sx, sy, yaw, _, _ = sideline_spawn(track_id, slot=slot)
    cxml = (creature_dir() / "creature.xml").as_posix()
    qw, qz = math.cos(yaw * 0.5), math.sin(yaw * 0.5)
    key = [sx, sy, HOME_Z, qw, 0.0, 0.0, qz, 0.0, 0.0, 0.0, 0.0]
    gravity = " ".join(f"{g:g}" for g in o["gravity"])
    return f"""<mujoco model="{track_id}_with_{CREATURE}">
  <compiler angle="radian" autolimits="true"/>
  <include file="{track_path.as_posix()}"/>
  <include file="{cxml}"/>
  <option timestep="{o["timestep"]:g}" integrator="{INTEGRATORS[int(o["integrator"])]}"
    cone="{CONES[int(o["cone"])]}" solver="{SOLVERS[int(o["solver"])]}" jacobian="{JACOBIANS[int(o["jacobian"])]}"
    iterations="{int(o["iterations"])}" ls_iterations="{int(o["ls_iterations"])}" impratio="{o["impratio"]:g}"
    tolerance="{o["tolerance"]:g}" gravity="{gravity}"/>
  <keyframe><key name="home" qpos="{" ".join(f"{v:.9g}" for v in key)}"/></keyframe>
</mujoco>
"""


def assert_physics(m: mujoco.MjModel, contract: dict) -> None:
    """R15/R19: verify the contract's solver settings survived the include."""
    o = contract["physics"]["option"]
    got = {
        "timestep": m.opt.timestep,
        "integrator": int(m.opt.integrator),
        "cone": int(m.opt.cone),
        "solver": int(m.opt.solver),
        "jacobian": int(m.opt.jacobian),
        "iterations": int(m.opt.iterations),
        "ls_iterations": int(m.opt.ls_iterations),
        "impratio": m.opt.impratio,
        "tolerance": m.opt.tolerance,
        "gravity": list(m.opt.gravity),
    }
    for k, v in got.items():
        want = o[k]
        bad = (list(v) != list(want)) if isinstance(v, list) else abs(float(v) - float(want)) > 1e-12
        if bad:
            raise SystemExit(f"R15: model {k} = {v}, contract says {want}")
    dt, dec = float(contract["physics"]["control_dt"]), int(contract["physics"]["decimation"])
    if abs(m.opt.timestep * dec - dt) > 1e-12:
        raise SystemExit(f"R19: timestep {m.opt.timestep} x decimation {dec} != control_dt {dt}")


def build_model(track_id: str, contract: dict, slot: int = 0) -> mujoco.MjModel:
    with tempfile.TemporaryDirectory() as td:
        tmp = pathlib.Path(td)
        xml = tmp / "host.xml"
        xml.write_text(host_xml(contract, track_id, guest_track(track_id, tmp), slot=slot), encoding="utf-8")
        m = mujoco.MjModel.from_xml_path(str(xml))
    assert_physics(m, contract)
    return m


def build_multi_model(track_id: str, contract: dict) -> tuple[mujoco.MjModel, list[str]]:
    """Build a single MuJoCo scene with all 4 sideline audience_worm3 spectators prefixed w0_..w3_."""
    o = contract["physics"]["option"]
    cxml = creature_dir() / "creature.xml"
    with tempfile.TemporaryDirectory() as td:
        tmp = pathlib.Path(td)
        tpath = guest_track(track_id, tmp)
        spec = mujoco.MjSpec.from_file(str(tpath))
        spec.modelname = f"{track_id}_with_4_{CREATURE}"
        spec.compiler.degree = False
        opt = spec.option
        opt.timestep = float(o["timestep"])
        opt.integrator = int(o["integrator"])
        opt.cone = int(o["cone"])
        opt.solver = int(o["solver"])
        opt.jacobian = int(o["jacobian"])
        opt.iterations = int(o["iterations"])
        opt.ls_iterations = int(o["ls_iterations"])
        opt.impratio = float(o["impratio"])
        opt.tolerance = float(o["tolerance"])
        opt.gravity[:] = o["gravity"]

        prefixes: list[str] = []
        for idx in range(len(sideline_spawns(track_id))):
            prefix = f"w{idx}_"
            child = mujoco.MjSpec.from_file(str(cxml))
            frame = spec.worldbody.add_frame(pos=[0.0, 0.0, 0.0])
            frame.attach_body(child.body("seg0"), prefix, "")
            prefixes.append(prefix)

        m = spec.compile()
    assert_physics(m, contract)
    return m, prefixes


def scene(track_id: str, contract: dict | None = None, slot: int = 0) -> dict:
    c = contract if contract is not None else load_contract()
    m = build_model(track_id, c, slot=slot)
    names = {mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_BODY, b) for b in range(1, m.nbody)}
    racers = sorted(n for n in names if n and n.split("_")[0] in ("blue", "matt", "stroller"))
    if racers:
        raise SystemExit(f"racer bodies survived the strip: {racers[:4]}")
    track = Track.load(track_id)
    sx, sy, yaw, s, lateral = sideline_spawn(track_id, slot=slot)
    return {
        "track": track_id,
        "slot": slot,
        "half_width": float(track.half_width),
        "spawn_xy": [sx, sy],
        "spawn_yaw_rad": yaw,
        "spawn_s": s,
        "spawn_lateral": lateral,
        "nbody": int(m.nbody),
        "njnt": int(m.njnt),
        "nu": int(m.nu),
        "physics_option_asserted": True,
    }


def _load_vx_bounds(policy: pathlib.Path) -> tuple[float, float]:
    card = policy.with_suffix(".training.json")
    if card.is_file():
        data = json.loads(card.read_text(encoding="utf-8"))
        vx = ((data.get("skill") or {}).get("command_ranges") or {}).get("vx")
        if isinstance(vx, list) and len(vx) == 2:
            return float(vx[0]), float(vx[1])
    return -0.15, 0.15


def _worm_points(m: mujoco.MjModel, d: mujoco.MjData, body_ids: list[int]) -> list[float]:
    """5-point spine: nose tip, seg0, seg1, seg2, tail tip (for clear 2D rendering in web /viewer)."""
    b0, b1, b2 = body_ids
    p0, p1, p2 = d.xpos[b0], d.xpos[b1], d.xpos[b2]
    r0 = d.xmat[b0].reshape(3, 3)
    r2 = d.xmat[b2].reshape(3, 3)
    nose = p0 + r0 @ np.array([0.09, 0.0, 0.0])
    tail = p2 + r2 @ np.array([-0.067, 0.0, 0.0])
    pts = np.vstack([nose, p0, p1, p2, tail])
    return [round(float(v), 4) for v in pts.ravel()]


class Onnx:
    def __init__(self, path: pathlib.Path):
        import onnxruntime as ort

        self.path = path
        self.session = ort.InferenceSession(str(path), providers=["CPUExecutionProvider"])
        self.input_name = self.session.get_inputs()[0].name
        self.num_obs = int(self.session.get_inputs()[0].shape[-1])
        self.num_actions = int(self.session.get_outputs()[0].shape[-1])

    def act(self, obs: np.ndarray) -> np.ndarray:
        out = self.session.run(None, {self.input_name: np.asarray(obs, np.float32).reshape(1, -1)})[0]
        return np.asarray(out, np.float32).reshape(-1)


def run(
    track_id: str,
    policy: pathlib.Path,
    seconds: float,
    *,
    slot: int = 0,
    record_path: pathlib.Path | None = None,
) -> dict:
    contract = load_contract()
    verify_lock(contract)
    sc = json.loads(policy.with_suffix(".json").read_text(encoding="utf-8"))
    if not sc.get("portable"):
        raise role_obs.ContractMismatch("audience_worm3 brain is not portable (R41)")

    nn = Onnx(policy)
    joint_names = [j["name"] for j in contract["morphology"]["joints"]]
    iface = role_obs.for_policy(nn, joint_names, contract)
    m = build_model(track_id, contract, slot=slot)
    d = mujoco.MjData(m)
    mujoco.mj_resetDataKeyframe(m, d, 0)
    mujoco.mj_forward(m, d)

    jids = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, n) for n in joint_names]
    qadr = np.array([m.jnt_qposadr[j] for j in jids], dtype=int)
    vadr = np.array([m.jnt_dofadr[j] for j in jids], dtype=int)
    act_ids = np.array(
        [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_ACTUATOR, j["actuator"]) for j in contract["morphology"]["joints"]],
        dtype=int,
    )
    fj = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, "root")
    rq, rv = int(m.jnt_qposadr[fj]), int(m.jnt_dofadr[fj])
    body_ids = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, n) for n in ("seg0", "seg1", "seg2")]

    sx, sy, yaw, _, _, init_dir = sideline_spawns(track_id)[slot]
    hx, hy = math.cos(yaw), math.sin(yaw)
    vx_lo, vx_hi = _load_vx_bounds(policy)
    dec = int(contract["physics"]["decimation"])
    dt = float(contract["physics"]["control_dt"])
    steps = max(1, int(round(seconds / dt)))

    prev = np.zeros(iface.n_action, dtype=np.float32)
    patrol_dir = init_dir
    pos0 = d.qpos[rq : rq + 2].copy()
    max_disp = 0.0
    finite = True
    frames = []

    for k in range(steps):
        along = float((d.qpos[rq] - sx) * hx + (d.qpos[rq + 1] - sy) * hy)
        if along >= PATROL_HALF_SPAN_M:
            patrol_dir = -1.0
        elif along <= -PATROL_HALF_SPAN_M:
            patrol_dir = 1.0
        cmd_vx = max(vx_lo, min(vx_hi, patrol_dir * PATROL_SPEED_MPS))
        cmd = (cmd_vx, 0.0, 0.0)

        state = role_obs.RoleState(
            q=d.qpos[qadr].copy(),
            dq=d.qvel[vadr].copy(),
            imu_quat=d.qpos[rq + 3 : rq + 7].copy(),
            gyro=d.qvel[rv + 3 : rv + 6].copy(),
        )
        obs = iface.obs.build(state, prev, cmd, t=k * dt, gait_period_s=GAIT_PERIOD_S).copy()
        action = nn.act(obs)
        if not np.isfinite(obs).all() or not np.isfinite(action).all():
            finite = False
        if record_path is not None:
            frames.append(
                {
                    "obs": [round(float(v), 6) for v in obs],
                    "action": [round(float(v), 6) for v in action],
                    "points": _worm_points(m, d, body_ids),
                }
            )
        targets_role = iface.targets(action)
        d.ctrl[act_ids] = targets_role[: len(act_ids)]
        for _ in range(dec):
            mujoco.mj_step(m, d)
        if not np.isfinite(d.qpos).all() or not np.isfinite(d.qvel).all():
            finite = False
        prev = action
        disp = float(np.linalg.norm(d.qpos[rq : rq + 2] - pos0))
        max_disp = max(max_disp, disp)

    if record_path is not None:
        record_path.parent.mkdir(parents=True, exist_ok=True)
        rec = {
            "brain": policy.parent.name,
            "creature": CREATURE,
            "track": track_id,
            "command": [PATROL_SPEED_MPS, 0.0, 0.0],
            "ctrl_dt": dt,
            "segments": [[0, 1], [1, 2], [2, 3], [3, 4]],
            "frames": frames,
        }
        record_path.write_text(json.dumps(rec, separators=(",", ":")) + "\n", encoding="utf-8", newline="\n")

    return {
        "track": track_id,
        "creature": CREATURE,
        "policy": str(policy),
        "policy_sha256": hashlib.sha256(policy.read_bytes()).hexdigest(),
        "seconds": seconds,
        "steps": steps,
        "moved_m": round(max_disp, 4),
        "finite": finite,
        "refused": None,
        "physics_option_asserted": True,
    }


def launch_viewer(track_id: str, policy: pathlib.Path, slot: int | None = None) -> int:
    import mujoco.viewer

    contract = load_contract()
    verify_lock(contract)
    nn = Onnx(policy)
    joint_names = [j["name"] for j in contract["morphology"]["joints"]]
    iface = role_obs.for_policy(nn, joint_names, contract)
    vx_lo, vx_hi = _load_vx_bounds(policy)
    dec = int(contract["physics"]["decimation"])
    dt = float(contract["physics"]["control_dt"])
    all_spawns = sideline_spawns(track_id)

    if slot is None:
        m, prefixes = build_multi_model(track_id, contract)
        spawns = all_spawns
    else:
        m = build_model(track_id, contract, slot=slot)
        prefixes = [""]
        spawns = [all_spawns[slot]]

    d = mujoco.MjData(m)
    mujoco.mj_resetData(m, d)

    worms = []
    for prefix, (sx, sy, yaw, _, _, init_dir) in zip(prefixes, spawns, strict=True):
        jids = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, prefix + n) for n in joint_names]
        qadr = np.array([m.jnt_qposadr[j] for j in jids], dtype=int)
        vadr = np.array([m.jnt_dofadr[j] for j in jids], dtype=int)
        act_ids = np.array(
            [
                mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_ACTUATOR, prefix + j["actuator"])
                for j in contract["morphology"]["joints"]
            ],
            dtype=int,
        )
        fj = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, prefix + "root")
        rq, rv = int(m.jnt_qposadr[fj]), int(m.jnt_dofadr[fj])
        qw, qz = math.cos(yaw * 0.5), math.sin(yaw * 0.5)
        d.qpos[rq : rq + 7] = [sx, sy, HOME_Z, qw, 0.0, 0.0, qz]
        worms.append(
            {
                "prefix": prefix,
                "sx": sx,
                "sy": sy,
                "hx": math.cos(yaw),
                "hy": math.sin(yaw),
                "patrol_dir": init_dir,
                "qadr": qadr,
                "vadr": vadr,
                "act_ids": act_ids,
                "rq": rq,
                "rv": rv,
                "prev": np.zeros(iface.n_action, dtype=np.float32),
            }
        )
    mujoco.mj_forward(m, d)

    k = 0
    with mujoco.viewer.launch_passive(m, d) as viewer:
        if slot is None:
            viewer.cam.lookat[:] = [14.0, 0.0, 0.2]
            viewer.cam.distance = 9.5
            viewer.cam.elevation = -28.0
            viewer.cam.azimuth = 115.0
        else:
            viewer.cam.lookat[:] = [worms[0]["sx"], worms[0]["sy"], 0.1]
            viewer.cam.distance = 2.0
            viewer.cam.elevation = -22.0
            viewer.cam.azimuth = 120.0
        while viewer.is_running():
            t0 = time.perf_counter()
            for w in worms:
                along = float((d.qpos[w["rq"]] - w["sx"]) * w["hx"] + (d.qpos[w["rq"] + 1] - w["sy"]) * w["hy"])
                if along >= PATROL_HALF_SPAN_M:
                    w["patrol_dir"] = -1.0
                elif along <= -PATROL_HALF_SPAN_M:
                    w["patrol_dir"] = 1.0
                cmd = (max(vx_lo, min(vx_hi, w["patrol_dir"] * PATROL_SPEED_MPS)), 0.0, 0.0)
                state = role_obs.RoleState(
                    q=d.qpos[w["qadr"]].copy(),
                    dq=d.qvel[w["vadr"]].copy(),
                    imu_quat=d.qpos[w["rq"] + 3 : w["rq"] + 7].copy(),
                    gyro=d.qvel[w["rv"] + 3 : w["rv"] + 6].copy(),
                )
                obs = iface.obs.build(state, w["prev"], cmd, t=k * dt, gait_period_s=GAIT_PERIOD_S)
                action = nn.act(obs)
                d.ctrl[w["act_ids"]] = iface.targets(action)[: len(w["act_ids"])]
                w["prev"] = action
            for _ in range(dec):
                mujoco.mj_step(m, d)
            k += 1
            viewer.sync()
            sleep_s = dt - (time.perf_counter() - t0)
            if sleep_s > 0:
                time.sleep(sleep_s)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Run or view UNITE audience_worm3 beside a PoRaceUnreal track")
    ap.add_argument("--track", choices=("flat_oval", "planar_sprint"), default="flat_oval")
    ap.add_argument("--policy", type=pathlib.Path, default=DEFAULT_POLICY)
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--record", type=pathlib.Path)
    ap.add_argument("--json", type=pathlib.Path)
    ap.add_argument("--slot", type=int, choices=(0, 1, 2, 3), default=None)
    ap.add_argument("--viewer", action="store_true")
    a = ap.parse_args()
    if a.viewer:
        return launch_viewer(a.track, a.policy, slot=a.slot)
    res = run(a.track, a.policy, a.seconds, slot=0 if a.slot is None else a.slot, record_path=a.record)
    text = json.dumps(res, indent=2)
    print(text)
    if a.json:
        a.json.parent.mkdir(parents=True, exist_ok=True)
        a.json.write_text(text + "\n", encoding="utf-8")
    return 0 if res["finite"] and res["moved_m"] > 0.05 else 1


if __name__ == "__main__":
    raise SystemExit(main())
