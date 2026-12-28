"""End to end: tactics, yellow flags, and UNITE v4 contract acceptance on PoRace's track."""

import json
import math
from pathlib import Path

import mujoco
import numpy as np
import pytest
from racelib import r1_guest, role_obs
from racelib.track import Track

ROOT = Path(__file__).resolve().parent.parent


def _load_stub_policy(path: Path, n_obs: int, n_action: int):
    class _StubPolicy:
        def __init__(self):
            self.path = path
            self.num_obs = n_obs
            self.num_actions = n_action

        def __call__(self, _obs):
            return np.zeros(n_action, dtype=np.float32)

    return _StubPolicy()


def test_rules_selftest(run_racesim):
    p = run_racesim("selftest.py")
    assert p.returncode == 0, p.stdout[-2000:] + p.stderr[-2000:]
    assert "[SelfTest] all passed" in p.stdout


@pytest.mark.parametrize("track_id", ["planar_sprint", "flat_oval"])
def test_eight_slot_staggered_grid_mixed_field(track_id):
    fp = json.loads((ROOT / "data" / "models" / "tracks" / f"{track_id}_fingerprint.json").read_text(encoding="utf-8"))
    racers = fp["racers"]
    assert len(racers) == 8
    assert [r["prefix"] for r in racers] == [f"slot{i}_" for i in range(8)]
    creatures = {r["creature"] for r in racers}
    assert {"go2", "unitree_r1_a5"} <= creatures

    track = Track.load(track_id)
    poses = track.grid_poses(8)
    assert len(poses) == 8
    world_xy = []
    for s_off, lat in poses:
        assert abs(lat) <= track.half_width - 0.45 + 1e-9
        pt, _ = track.lane_point(s_off, lat)
        world_xy.append(pt)
    for i in range(len(world_xy)):
        for j in range(i + 1, len(world_xy)):
            dist = math.hypot(world_xy[i][0] - world_xy[j][0], world_xy[i][1] - world_xy[j][1])
            assert dist >= 0.55, f"{track_id}: slots {i} and {j} too close ({dist:.3f} m)"

    m = mujoco.MjModel.from_xml_path(str(ROOT / fp["model"]))
    d = mujoco.MjData(m)
    mujoco.mj_resetData(m, d)
    for _ in range(50):
        mujoco.mj_step(m, d)
    assert np.isfinite(d.qpos).all() and np.isfinite(d.qvel).all()


def test_eight_slot_mixed_race_deterministic(run_racesim):
    p1 = run_racesim("race.py", "planar_sprint", "--seed", "1", "--limit", "5")
    p2 = run_racesim("race.py", "planar_sprint", "--seed", "1", "--limit", "5")
    assert p1.returncode == 0, p1.stdout[-2000:] + p1.stderr[-2000:]
    assert p2.returncode == 0, p2.stdout[-2000:] + p2.stderr[-2000:]
    line1 = next(ln for ln in p1.stdout.splitlines() if ln.startswith("[Race] "))
    line2 = next(ln for ln in p2.stdout.splitlines() if ln.startswith("[Race] "))
    assert line1 == line2
    assert "Go2 #" in line1 and "Unitree R1 #" in line1


def test_unite_racer_getup_hook_and_fallback():
    import sys

    sys.path.insert(0, str(ROOT / "tools" / "racesim"))
    from racelib.unite_racer import (
        FALLEN,
        FALLEN_STEPS,
        GETUP,
        LOCO,
        RACING,
        UPRIGHT_RECOVERY_DECISIONS,
        UniteRacer,
    )

    fp = json.loads(
        (ROOT / "data" / "models" / "tracks" / "planar_sprint_fingerprint.json").read_text(encoding="utf-8")
    )
    m = mujoco.MjModel.from_xml_path(str(ROOT / fp["model"]))
    d = mujoco.MjData(m)
    go2_policy_path = ROOT / "unite" / "brains" / "go2_walk_v2" / "policy.onnx"
    stub_loco = _load_stub_policy(go2_policy_path, 67, 12)
    stub_getup = _load_stub_policy(go2_policy_path, 67, 12)

    # 1. Without getup brain: forced flip -> FALLEN -> checkpoint reset after FALLEN_STEPS.
    r_fallback = UniteRacer(m, d, "go2", "slot0_", stub_loco, home_height=0.27, getup=None)
    r_fallback.reset_to_spawn()
    r_fallback.knock_over()
    reset_happened = False
    for _ in range(FALLEN_STEPS + 2):
        if r_fallback.update_state():
            reset_happened = True
            break
    assert reset_happened and r_fallback.resets == 1 and r_fallback.state == RACING and r_fallback.mode == LOCO

    # 2. With getup brain: forced flip -> GETUP mode -> 25 upright decisions -> LOCO without reset.
    r_getup = UniteRacer(m, d, "go2", "slot0_", stub_loco, home_height=0.27, getup=stub_getup)
    r_getup.reset_to_spawn()
    r_getup.knock_over()
    assert not r_getup.update_state()
    assert r_getup.state == FALLEN and r_getup.mode == GETUP and r_getup.recovering

    # Place back upright and run 25 decisions.
    d.qpos[r_getup.root_q + 2] = 0.27
    d.qpos[r_getup.root_q + 3 : r_getup.root_q + 7] = [1.0, 0.0, 0.0, 0.0]
    mujoco.mj_forward(m, d)
    for _ in range(UPRIGHT_RECOVERY_DECISIONS):
        assert not r_getup.update_state()
        r_getup.decide()
    assert r_getup.mode == LOCO and r_getup.resets == 0 and not r_getup.recovering


def test_unite_racer_victory_and_hold_brains():
    import sys

    sys.path.insert(0, str(ROOT / "tools" / "racesim"))
    from racelib.unite_racer import (
        GETUP,
        POST_FINISH_CELEBRATE,
        POST_FINISH_HOLD,
        POST_FINISH_NONE,
        UniteRacer,
    )

    fp = json.loads(
        (ROOT / "data" / "models" / "tracks" / "planar_sprint_fingerprint.json").read_text(encoding="utf-8")
    )
    m = mujoco.MjModel.from_xml_path(str(ROOT / fp["model"]))
    d = mujoco.MjData(m)
    go2_policy_path = ROOT / "unite" / "brains" / "go2_walk_v2" / "policy.onnx"
    loco = _load_stub_policy(go2_policy_path, 67, 12)
    getup = _load_stub_policy(go2_policy_path, 67, 12)
    hop = _load_stub_policy(go2_policy_path, 67, 12)
    hold = _load_stub_policy(go2_policy_path, 67, 12)

    racer = UniteRacer(m, d, "go2", "slot0_", loco, home_height=0.27, getup=getup, victory_hop=hop, hold_pose=hold)
    racer.reset_to_spawn()

    assert racer.post_finish_mode == POST_FINISH_NONE
    assert racer.select_active_brain()[0] is loco

    racer.post_finish_mode = POST_FINISH_HOLD
    assert racer.select_active_brain()[0] is hold

    racer.post_finish_mode = POST_FINISH_CELEBRATE
    assert racer.select_active_brain()[0] is hop

    racer.target[:] = (0.75, 0.0, 0.25)
    racer.decide()
    assert float(np.abs(racer.cmd).max()) == 0.0

    racer.mode = GETUP
    assert racer.select_active_brain()[0] is getup


@pytest.mark.skipif(
    not (r1_guest.CREATURE_DIR / "contract.json").is_file(),
    reason="PoPunkouterSoftware/unite is not present",
)
def test_unite_r1_stand_survives_track_pushes():
    pytest.importorskip("onnxruntime")
    policy = ROOT / "unite" / "brains" / "r1_stand_v5_portable" / "policy.onnx"
    c = r1_guest.load_r1_contract()
    nn = r1_guest.Onnx(policy)
    names = [j["name"] for j in c["morphology"]["joints"]]
    iface = role_obs.for_policy(nn, names, c)
    res = r1_guest.run(policy, 5.0, nn, iface)
    assert res["falls"] == 0 and res["standing_at_end"]
