"""A guest creature on this app's track: the Unitree R1 driven by an UNCHANGED portable UNITE brain.

    cd tools/racesim
    python -m racelib.r1_guest --policy <...>/policy.onnx [--seconds 30] [--replay trace.npz] [--json out.json]

What is this app's, and what is the brain's:

* **This app's:** the track (``data/assets/tracks/flat_oval.xml``: floor + rails), the role-interface builder
  (``racelib/role_obs.py`` RoleObs / RoleActionMap / for_policy -- the same creature-generic code the Go2 / Matt /
  Grandma / G1 goldens are checked against in ``tests/test_role_obs.py``), and the MuJoCo loop.
* **The brain's:** the ``.onnx`` + sidecar, read in place (never copied, never re-exported), and the R1 creature +
  contract read from ``PoPunkouterSoftware/docs/unite`` (R26/R27: read, never vendored).

The track file also carries this app's racers (Go2 ``blue_*``, Matt ``matt_*``, stroller ``stroller_*``) with their
defaults, meshes, contact excludes, actuators, sensors and keyframes, all naming bodies the R1 does not have. Those
are stripped, as is the track's ``<option>``; the floor and rails stay exactly as written. The contract's physics
option is applied instead and asserted after compile (R15). The R1 spawns mid-way along the start straight
(x 5..30 m, rails at y = +-2 m), clear of every rail.

Scenario: stand ``--seconds`` at command 0 with a base velocity kick every 5 s. Fall = pelvis below 0.55 x home or
|g_z| < 0.3. A sidecar that does not match the current contract is refused (R14): the brain is not run.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

import mujoco
import numpy as np

from racelib import role_obs

ROOT = pathlib.Path(__file__).resolve().parents[3]
TRACK = ROOT / "data" / "assets" / "tracks" / "flat_oval.xml"
CREATURE = "unitree_r1_a5"
CREATURE_DIR = role_obs.CREATURES / CREATURE
VERIFY = role_obs.UNITE / "tools" / "verify_policy.py"
PUSHES = ((0.0, 0.5), (0.5, 0.0), (0.0, -0.5), (-0.5, 0.0))
SPAWN_XY = (17.5, 0.0)  # middle of the flat_oval start straight, 2 m from either rail
TRACK_STRIP = ("compiler", "option", "size", "default", "asset", "contact", "actuator", "sensor", "keyframe")
INTEGRATORS = {0: "Euler", 1: "RK4", 2: "implicit", 3: "implicitfast"}
CONES = {0: "pyramidal", 1: "elliptic"}
SOLVERS = {0: "PGS", 1: "CG", 2: "Newton"}
JACOBIANS = {0: "dense", 1: "sparse", 2: "auto"}


def load_r1_contract() -> dict:
    p = CREATURE_DIR / "contract.json"
    if not p.is_file():
        raise SystemExit(f"no UNITE contract for {CREATURE} at {p}; stop and report (R28)")
    return json.loads(p.read_text(encoding="utf-8"))


def guest_track(tmp: pathlib.Path) -> pathlib.Path:
    """This app's track minus its racers (bodies, and everything naming them) and its own <option>."""
    root = ET.parse(TRACK).getroot()
    for tag in TRACK_STRIP:
        for el in root.findall(tag):
            root.remove(el)
    world = root.find("worldbody")
    for el in list(world):
        if el.tag in ("body", "frame"):
            world.remove(el)
    for g in world.iter("geom"):
        if g.get("material") or g.get("mesh") or g.get("class"):
            raise SystemExit(f"track geom {g.get('name')} needs a stripped asset/default; update guest_track")
    out = tmp / "track_guest.xml"
    ET.ElementTree(root).write(out, encoding="unicode")
    return out


def host_xml(contract: dict, track: pathlib.Path) -> str:
    o = contract["physics"]["option"]
    joints = {j["name"]: j for j in contract["morphology"]["joints"]}
    root_z = float(contract["morphology"]["bodies"][contract["morphology"]["root_body"]]["pos"][2])
    key = []
    for n in contract["morphology"]["qpos_names"]:
        if n.endswith("[0]"):
            key.append(SPAWN_XY[0])
        elif n.endswith("[1]"):
            key.append(SPAWN_XY[1])
        elif n.endswith("[2]"):
            key.append(root_z)
        elif n.endswith("[3]"):
            key.append(1.0)
        elif n[-3:] in ("[4]", "[5]", "[6]"):
            key.append(0.0)
        else:
            key.append(float(joints[n].get("default") or 0.0))
    gravity = " ".join(f"{g:g}" for g in o["gravity"])
    return f"""<mujoco model="flat_oval_with_{CREATURE}">
  <compiler angle="radian" autolimits="true"/>
  <include file="{track.as_posix()}"/>
  <include file="{(CREATURE_DIR / "creature.xml").as_posix()}"/>
  <option timestep="{o["timestep"]:g}" integrator="{INTEGRATORS[int(o["integrator"])]}"
    cone="{CONES[int(o["cone"])]}" solver="{SOLVERS[int(o["solver"])]}" jacobian="{JACOBIANS[int(o["jacobian"])]}"
    iterations="{int(o["iterations"])}" ls_iterations="{int(o["ls_iterations"])}" impratio="{o["impratio"]:g}"
    tolerance="{o["tolerance"]:g}" gravity="{gravity}"/>
  <keyframe><key name="home" qpos="{" ".join(f"{v:.9g}" for v in key)}"/></keyframe>
</mujoco>
"""


def assert_physics(m, contract):
    """R15: the contract's solver settings survived the include (and the track's own option is gone)."""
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


def build_model(contract: dict):
    with tempfile.TemporaryDirectory() as td:
        xml = pathlib.Path(td) / "host.xml"
        xml.write_text(host_xml(contract, guest_track(pathlib.Path(td))), encoding="utf-8")
        m = mujoco.MjModel.from_xml_path(str(xml))
    assert_physics(m, contract)
    return m


class Onnx:
    def __init__(self, path: pathlib.Path):
        import onnxruntime as ort

        self.path = path
        self.session = ort.InferenceSession(str(path), providers=["CPUExecutionProvider"])
        self.input_name = self.session.get_inputs()[0].name
        self.num_obs = int(self.session.get_inputs()[0].shape[-1])
        self.num_actions = int(self.session.get_outputs()[0].shape[-1])

    def act(self, obs):
        out = self.session.run(None, {self.input_name: np.asarray(obs, np.float32).reshape(1, -1)})[0]
        return np.asarray(out, np.float32).reshape(-1)


def state_of(d, qadr, vadr, rq, rv) -> role_obs.RoleState:
    return role_obs.RoleState(
        q=d.qpos[qadr].copy(), dq=d.qvel[vadr].copy(), imu_quat=d.qpos[rq + 3 : rq + 7].copy(),
        gyro=d.qvel[rv + 3 : rv + 6].copy(),
    )  # fmt: skip


def floor_block(m) -> dict:
    """R18: the world contact block actually used."""
    f = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_GEOM, "floor")
    return {
        "friction": [float(x) for x in m.geom_friction[f]],
        "condim": int(m.geom_condim[f]),
        "priority": int(m.geom_priority[f]),
        "solref": [float(x) for x in m.geom_solref[f]],
        "solimp": [float(x) for x in m.geom_solimp[f]],
        "cone": CONES[int(m.opt.cone)],
    }


def scene(contract: dict) -> dict:
    m = build_model(contract)
    names = {mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_BODY, b) for b in range(1, m.nbody)}
    racers = sorted(n for n in names if n and n.split("_")[0] in ("blue", "matt", "stroller"))
    if racers:
        raise SystemExit(f"racer bodies survived the strip: {racers[:4]}")
    return {
        "track": "data/assets/tracks/flat_oval.xml (racers, their assets/defaults/excludes/actuators/sensors/"
        "keyframes and the track <option> stripped; floor + rails kept) + UNITE unitree_r1_a5 creature.xml",
        "spawn_xy": list(SPAWN_XY),
        "nbody": int(m.nbody),
        "njnt": int(m.njnt),
        "nu": int(m.nu),
        "physics_option_asserted": True,
        "floor": floor_block(m),
    }


def run(policy: pathlib.Path, seconds: float, nn: Onnx, iface) -> dict:
    c = iface.contract
    m = build_model(c)
    d = mujoco.MjData(m)
    mujoco.mj_resetDataKeyframe(m, d, 0)
    mujoco.mj_forward(m, d)
    names = [j["name"] for j in c["morphology"]["joints"]]
    jid = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, n) for n in names]
    qadr, vadr = np.array(m.jnt_qposadr[jid]), np.array(m.jnt_dofadr[jid])
    fj = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, "floating_base_joint")
    rq, rv = int(m.jnt_qposadr[fj]), int(m.jnt_dofadr[fj])
    act_ids = np.array(
        [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_ACTUATOR, j["actuator"]) for j in c["morphology"]["joints"]]
    )
    if (act_ids < 0).any():
        raise SystemExit("an R1 actuator named in the contract is missing from the compiled host model")
    dec, dt = int(c["physics"]["decimation"]), float(c["physics"]["control_dt"])
    home_z = float(d.qpos[rq + 2])
    xy0 = d.qpos[rq : rq + 2].copy()
    prev = np.zeros(iface.n_action, np.float32)
    cmd = (0.0, 0.0, 0.0)
    falls, fallen, worst_tilt = 0, False, 0.0
    steps, every = int(round(seconds / dt)), int(round(5.0 / dt))
    for k in range(steps):
        if k > 0 and k % every == 0:
            dv = PUSHES[(k // every - 1) % len(PUSHES)]
            d.qvel[rv] += dv[0]
            d.qvel[rv + 1] += dv[1]
        a = nn.act(iface.build(state_of(d, qadr, vadr, rq, rv), prev, cmd, k * dt))
        d.ctrl[act_ids] = iface.targets(a)
        for _ in range(dec):
            mujoco.mj_step(m, d)
        prev = a  # raw policy output, no clip (contract prev_action rule)
        g = role_obs.projected_gravity(d.qpos[rq + 3 : rq + 7])
        worst_tilt = max(worst_tilt, float(np.degrees(np.arccos(np.clip(-g[2], -1, 1)))))
        down = d.qpos[rq + 2] < 0.55 * home_z or abs(g[2]) < 0.3
        if down and not fallen:
            falls += 1
        fallen = bool(down)
    return {
        "seconds": seconds,
        "pushes_mps": [list(p) for p in PUSHES],
        "falls": falls,
        "standing_at_end": not fallen,
        "height_start_end": [round(home_z, 3), round(float(d.qpos[rq + 2]), 3)],
        "worst_tilt_deg": round(worst_tilt, 2),
        "drift_m": round(float(np.linalg.norm(d.qpos[rq : rq + 2] - xy0)), 3),
    }


def replay(trace: pathlib.Path, contract: dict, nn: Onnx | None) -> dict:
    """Same sensor stream -> same 131 floats (this app's builder) -> same 28 actions (only if the brain was loaded)."""
    z = np.load(trace)
    names = [str(n) for n in z["joint_names"]]
    iface = role_obs.RoleInterface(contract, names)
    obs_err, act_err = 0.0, (0.0 if nn is not None else None)
    for i in range(z["obs"].shape[0]):
        s = role_obs.RoleState(q=z["q"][i], dq=z["dq"][i], imu_quat=z["quat"][i], gyro=z["gyro"][i])
        obs = iface.build(s, z["prev"][i], (0.0, 0.0, 0.0), float(z["t"][i])).copy()
        obs_err = max(obs_err, float(np.abs(obs - z["obs"][i]).max()))
        if nn is not None:
            act_err = max(act_err, float(np.abs(nn.act(obs) - z["act"][i]).max()))
    ok = obs_err <= 1e-5 and (act_err is not None and act_err <= 1e-5)
    return {
        "trace": str(trace),
        "replayed_steps": int(z["obs"].shape[0]),
        "max_obs_diff": obs_err,
        "max_action_diff": act_err,
        "identical_to_1e-5": bool(ok),
    }


def golden(contract: dict) -> dict:
    """The R1's golden_role_obs.npz through this app's builder (same check as tests/test_role_obs.py)."""
    p = CREATURE_DIR / "golden_role_obs.npz"
    if not p.is_file():
        return {"present": False}
    names = [j["name"] for j in contract["morphology"]["joints"]]
    index = {n: i for i, n in enumerate(names)}
    iface = role_obs.RoleInterface(contract, names)
    z = np.load(p)
    worst = 0.0
    for i in range(z["obs"].shape[0]):
        s = role_obs.RoleState(q=np.zeros(len(names)), dq=np.zeros(len(names)), imu_quat=z["pelvis_quat"][i],
                               gyro=z["pelvis_angvel"][i])  # fmt: skip
        for n, v in json.loads(z["joint_pos_json"][i]).items():
            s.q[index[n]] = v
        for n, v in json.loads(z["joint_vel_json"][i]).items():
            s.dq[index[n]] = v
        got = iface.build(
            s, z["prev_action"][i], z["command"][i], float(z["gait_phase"][i]) * role_obs.DEFAULT_GAIT_PERIOD_S
        )
        worst = max(worst, float(np.abs(got - z["obs"][i]).max()))
    return {"present": True, "rows": int(z["obs"].shape[0]), "max_diff": worst, "within_1e-5": worst <= 1e-5}


def verify_portable(policy: pathlib.Path) -> dict:
    cmd = [sys.executable, str(VERIFY), str(policy), "--creature", CREATURE, "--verify-sidecar", "--require-portable"]
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    lines = [ln[:400] for ln in (r.stdout + r.stderr).strip().splitlines()]
    return {"exit": r.returncode, "output": lines[-6:]}


def sidecar_hashes(policy: pathlib.Path, contract: dict) -> dict:
    sc_path = policy.with_suffix(".json")
    sc = json.loads(sc_path.read_text(encoding="utf-8")) if sc_path.is_file() else {}
    keys = ("interface_sha256", "morphology_sha256", "physics_sha256")
    return {k: {"sidecar": sc.get(k), "contract": contract["hashes"][k]} for k in keys}


def main() -> int:
    ap = argparse.ArgumentParser(description="Drive the UNITE R1 on this app's track with an unchanged brain")
    ap.add_argument("--policy", required=True, type=pathlib.Path)
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--replay", type=pathlib.Path, help="trace.npz recorded by another app")
    ap.add_argument("--json", type=pathlib.Path)
    a = ap.parse_args()
    c = load_r1_contract()
    res = {
        "app": "PoRaceUnreal",
        "runtime": "tools/racesim/racelib/role_obs.py (RoleObs, RoleActionMap, for_policy) + mujoco "
        + mujoco.__version__,
        "contract": f"PoPunkouterSoftware/docs/unite/creatures/{CREATURE}/contract.json",
        "scene": scene(c),
        "golden_role_obs": golden(c),
        "policy": str(a.policy),
        "policy_sha256": hashlib.sha256(a.policy.read_bytes()).hexdigest(),
    }
    nn = Onnx(a.policy)
    names = [j["name"] for j in c["morphology"]["joints"]]
    try:
        iface = role_obs.for_policy(nn, names, c)  # R14: refuses on any sidecar mismatch
    except role_obs.ContractMismatch as exc:
        iface = None
        res.update(refused=str(exc), hashes=sidecar_hashes(a.policy, c), falls=None)
        print(f"REFUSED (R14), policy incompatible: {exc}")
        for k, v in res["hashes"].items():
            print(f"  {k}: sidecar {str(v['sidecar'])[:16]}  contract {v['contract'][:16]}")
    if iface is not None:
        res.update(refused=None, trained_for=iface.trained_for, foreign=iface.foreign)
        res.update(run(a.policy, a.seconds, nn, iface))
    if a.replay:
        res["replay"] = replay(a.replay, c, nn if iface is not None else None)
    res["verify_portable"] = verify_portable(a.policy)
    text = json.dumps(res, indent=2)
    print(text)
    if a.json:
        a.json.parent.mkdir(parents=True, exist_ok=True)
        a.json.write_text(text + "\n", encoding="utf-8")
    ok = iface is not None and res["falls"] == 0 and res.get("replay", {}).get("identical_to_1e-5", True)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
