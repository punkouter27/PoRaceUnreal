"""Dynamic UNITE v4 roster discovery, skill classification, and 8-slot Quick Start lineup tests (Slice U1)."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

import mujoco
import numpy as np
import pytest
from racelib import role_obs, roster

ROOT = Path(__file__).resolve().parent.parent


def _write_fake_repo(tmp_path: Path, *, brains: list[dict], models: list[str], lock_creatures: dict[str, dict]) -> Path:
    lock = {
        "lock_version": 2,
        "creatures": [{"id": cid, "contract_version": 4, "hashes": hashes} for cid, hashes in lock_creatures.items()],
    }
    (tmp_path / "contracts.lock.json").write_text(json.dumps(lock), encoding="utf-8")
    for cid in models:
        mdir = tmp_path / "unite" / "models" / cid
        mdir.mkdir(parents=True, exist_ok=True)
        (mdir / "creature.xml").write_text("<mujoco/>", encoding="utf-8")
        (mdir / "contract.json").write_text(json.dumps({"creature": cid, "contract_version": 4}), encoding="utf-8")
    for spec in brains:
        bdir = tmp_path / "unite" / "brains" / spec["name"]
        bdir.mkdir(parents=True, exist_ok=True)
        onnx_bytes = spec.get("onnx_bytes", b"fake-onnx-" + spec["name"].encode("utf-8"))
        (bdir / "policy.onnx").write_bytes(onnx_bytes)
        (bdir / "policy.training.json").write_text("{}", encoding="utf-8")
        (bdir / "train_log.csv").write_text("iter\n0\n", encoding="utf-8")
        cid = spec["creature"]
        hashes = lock_creatures.get(
            cid, {"interface_sha256": "a" * 64, "morphology_sha256": "b" * 64, "physics_sha256": "c" * 64}
        )
        sc = {
            "creature": cid,
            "skill": spec["skill"],
            "contract_version": spec.get("contract_version", 4),
            "scope": spec.get("scope", "portable"),
            "ready": spec.get("ready", True),
            "portable": spec.get("portable", True),
            "n_obs": spec.get("n_obs", 67),
            "n_action": spec.get("n_action", 12),
            "policy_sha256": spec.get("policy_sha256", hashlib.sha256(onnx_bytes).hexdigest()),
            "interface_sha256": spec.get("interface_sha256", hashes["interface_sha256"]),
            "morphology_sha256": spec.get("morphology_sha256", hashes["morphology_sha256"]),
            "physics_sha256": spec.get("physics_sha256", hashes["physics_sha256"]),
        }
        (bdir / "policy.json").write_text(json.dumps(sc), encoding="utf-8")
    return tmp_path


def test_live_repo_roster_classification():
    found = {p.name: p for p in roster.discover_roster(ROOT)}
    assert found["go2_walk_v2"].role == "racer"
    assert found["go2_walk_v2"].eligible_for_race is True
    assert found["go2_walk_v2"].getup_brain == "go2_getup_v3"
    assert found["go2_trotting_pace_v1"].role == "racer"
    assert found["go2_trotting_pace_v1"].eligible_for_race is True
    assert found["r1_walk_v12_portable"].role == "racer"
    assert found["r1_walk_v12_portable"].eligible_for_race is True
    assert found["unitree_r1_a5_walk_slow_v1"].role == "racer"
    assert found["unitree_r1_a5_walk_slow_v1"].eligible_for_race is True
    assert found["racing_cheetah_race_sprint_v1"].role == "racer"
    assert found["racing_cheetah_race_sprint_v1"].getup_brain == "racing_cheetah_crash_recovery_v1"
    assert found["racing_greyhound_race_sprint_v1"].role == "racer"
    assert found["racing_greyhound_race_sprint_v1"].getup_brain == "racing_greyhound_crash_recovery_v1"
    assert found["robot_ostrich_racer_track_sprint_v1"].role == "racer"
    assert found["robot_ostrich_racer_track_sprint_v1"].getup_brain == "robot_ostrich_racer_crash_recovery_v1"
    assert found["armored_racing_crab_track_sprint_v1"].role == "racer"
    assert found["racing_beetle_bot_track_sprint_v1"].role == "racer"
    assert found["racing_beetle_bot_track_sprint_v1"].getup_brain == "racing_beetle_bot_crash_recovery_v1"
    assert found["audience_worm3_crawl_patrol_v1"].role == "spectator"
    assert found["audience_worm3_crawl_patrol_v1"].eligible_for_race is False
    assert found["r1_stand_v5_portable"].role == "other"
    assert found["r1_stand_v5_portable"].eligible_for_race is False


def test_rejects_invalid_and_missing_model_packages(tmp_path):
    h = {"interface_sha256": "1" * 64, "morphology_sha256": "2" * 64, "physics_sha256": "3" * 64}
    repo = _write_fake_repo(
        tmp_path,
        lock_creatures={"go2": h, "ghost": h},
        models=["go2"],
        brains=[
            {"name": "bad_hash", "creature": "go2", "skill": "walk", "interface_sha256": "0" * 64},
            {"name": "bad_ver", "creature": "go2", "skill": "walk", "contract_version": 3},
            {"name": "not_ready", "creature": "go2", "skill": "walk", "ready": False, "portable": False},
            {"name": "no_model", "creature": "ghost", "skill": "walk"},
            {"name": "good_walk", "creature": "go2", "skill": "walk"},
            {"name": "good_getup", "creature": "go2", "skill": "getup"},
        ],
    )
    found = {p.name: p for p in roster.discover_roster(repo)}
    for bad in ("bad_hash", "bad_ver", "not_ready", "no_model"):
        assert found[bad].eligible_for_race is False, bad
        assert found[bad].reason, bad
    assert found["good_walk"].eligible_for_race is True
    assert found["good_walk"].getup_brain == "good_getup"
    assert found["good_getup"].eligible_for_race is False


@pytest.mark.parametrize("count", [1, 2, 3, 8, 10])
def test_quick_start_lineup_distinct_first_and_labels(tmp_path, count):
    h = {"interface_sha256": "1" * 64, "morphology_sha256": "2" * 64, "physics_sha256": "3" * 64}
    creatures = [f"bot_{i}" for i in range(count)]
    repo = _write_fake_repo(
        tmp_path,
        lock_creatures={c: h for c in creatures},
        models=creatures,
        brains=[{"name": f"{c}_walk", "creature": c, "skill": "walk"} for c in creatures],
    )
    slots = roster.quick_start_lineup(roster.discover_roster(repo), num_slots=8)
    assert len(slots) == 8
    assert len({s.label for s in slots}) == 8
    assert len({s.color for s in slots}) == 8
    first_distinct = min(count, 8)
    assert len({s.brain for s in slots[:first_distinct]}) == first_distinct


def test_quick_start_refuses_zero_racers(tmp_path):
    repo = _write_fake_repo(tmp_path, lock_creatures={}, models=[], brains=[])
    with pytest.raises(ValueError, match="no eligible UNITE locomotion agents"):
        roster.quick_start_lineup(roster.discover_roster(repo), num_slots=8)


def test_r1_walk_v12_walks_upright_on_deployed_model():
    ort = pytest.importorskip("onnxruntime")
    c = role_obs.contract_for("unitree_r1_a5")
    model_xml = ROOT / "unite" / "models" / "unitree_r1_a5" / "scene.xml"
    policy = ROOT / "unite" / "brains" / "r1_walk_v12_portable" / "policy.onnx"
    sess = ort.InferenceSession(str(policy), providers=["CPUExecutionProvider"])
    inp, out = sess.get_inputs()[0], sess.get_outputs()[0]

    class _NN:
        path = policy
        num_obs = int(inp.shape[-1])
        num_actions = int(out.shape[-1])

        @staticmethod
        def act(obs):
            return sess.run(None, {inp.name: obs.reshape(1, -1).astype(np.float32)})[0].reshape(-1)

    names = [j["name"] for j in c["morphology"]["joints"]]
    iface = role_obs.for_policy(_NN, names, c)
    m = mujoco.MjModel.from_xml_path(str(model_xml))
    d = mujoco.MjData(m)
    mujoco.mj_resetDataKeyframe(m, d, 0)
    mujoco.mj_forward(m, d)
    jids = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, n) for n in names]
    qadr, vadr = m.jnt_qposadr[jids], m.jnt_dofadr[jids]
    aids = [mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_ACTUATOR, j["actuator"]) for j in c["morphology"]["joints"]]
    prev = np.zeros(iface.n_action, np.float32)
    x0 = float(d.qpos[0])
    for k in range(150):  # 3 s at 50 Hz
        st = role_obs.RoleState(
            q=d.qpos[qadr].copy(),
            dq=d.qvel[vadr].copy(),
            imu_quat=d.qpos[3:7].copy(),
            gyro=d.qvel[3:6].copy(),
        )
        obs = iface.build(st, prev, (0.6, 0.0, 0.0), k * 0.02)
        a = _NN.act(obs)
        d.ctrl[aids] = iface.targets(a)
        for _ in range(4):
            mujoco.mj_step(m, d)
        prev = a
    g = role_obs.projected_gravity(d.qpos[3:7])
    assert np.isfinite(d.qpos).all() and np.isfinite(d.qvel).all()
    assert abs(g[2]) > 0.85
    assert float(d.qpos[0]) - x0 > 0.5
