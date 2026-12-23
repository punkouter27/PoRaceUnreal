"""UNITE v4 audience_worm3 mounts beside PoRaceUnreal's race tracks with contract physics and crawl patrol."""

import json
import math
import shutil
from pathlib import Path

import numpy as np
import pytest
from racelib import audience_worm, role_obs
from racelib.track import Track

ROOT = Path(__file__).resolve().parent.parent
POLICY = ROOT / "unite" / "brains" / "audience_worm3_crawl_patrol_v1" / "policy.onnx"


@pytest.mark.parametrize("track_id", ("flat_oval", "planar_sprint"))
def test_scene_mounts_worm_on_tracks_with_contract_physics(track_id):
    s = audience_worm.scene(track_id)
    assert s["physics_option_asserted"] is True
    assert s["nu"] == 4
    assert abs(s["spawn_lateral"]) > s["half_width"] + 0.3


def test_audience_worm_crawl_patrol_runs_in_race_scene():
    pytest.importorskip("onnxruntime")
    res = audience_worm.run("flat_oval", POLICY, 5.0)
    assert res["refused"] is None
    assert res["physics_option_asserted"] is True
    assert res["finite"] is True
    assert res["moved_m"] > 0.05


@pytest.mark.parametrize("track_id", ("flat_oval", "planar_sprint"))
def test_multiple_spectator_slots_surround_track(track_id):
    track = Track.load(track_id)
    spawns = audience_worm.sideline_spawns(track_id)
    assert len(spawns) == 4
    laterals = [s[4] for s in spawns]
    assert any(lat > 0 for lat in laterals) and any(lat < 0 for lat in laterals)
    assert all(abs(lat) > track.half_width + 0.3 for lat in laterals)
    for i in range(len(spawns)):
        for j in range(i + 1, len(spawns)):
            assert math.hypot(spawns[i][0] - spawns[j][0], spawns[i][1] - spawns[j][1]) >= 2.0


def test_audience_worm_reproduces_golden():
    cdir = audience_worm.creature_dir()
    contract = audience_worm.load_contract()
    gold = cdir / "golden_role_obs.npz"
    assert gold.is_file()
    names = [j["name"] for j in contract["morphology"]["joints"]]
    index = {n: i for i, n in enumerate(names)}
    iface = role_obs.RoleInterface(contract, names)
    z = np.load(gold)
    assert str(z["interface_sha256_16"][0]) == contract["hashes"]["interface_sha256_16"]
    worst = 0.0
    for i in range(z["obs"].shape[0]):
        state = role_obs.RoleState(
            q=np.zeros(len(index)),
            dq=np.zeros(len(index)),
            imu_quat=np.asarray(z["pelvis_quat"][i], dtype=np.float64),
            gyro=np.asarray(z["pelvis_angvel"][i], dtype=np.float64),
        )
        for name, value in json.loads(z["joint_pos_json"][i]).items():
            state.q[index[name]] = value
        for name, value in json.loads(z["joint_vel_json"][i]).items():
            state.dq[index[name]] = value
        got = iface.build(
            state,
            np.asarray(z["prev_action"][i], dtype=np.float64),
            np.asarray(z["command"][i], dtype=np.float64),
            t=float(z["gait_phase"][i]) * role_obs.DEFAULT_GAIT_PERIOD_S,
        )
        worst = max(worst, float(np.max(np.abs(got - z["obs"][i]))))
    assert worst <= 1e-5, f"audience_worm3 max deviation {worst:.3g}"


def test_audience_worm_refuses_tampered_sidecar(tmp_path):
    pytest.importorskip("onnxruntime")
    bad_onnx = tmp_path / "policy.onnx"
    shutil.copyfile(POLICY, bad_onnx)
    sc = json.loads(POLICY.with_suffix(".json").read_text(encoding="utf-8"))
    sc["interface_sha256"] = "0" * 64
    bad_onnx.with_suffix(".json").write_text(json.dumps(sc), encoding="utf-8")
    c = audience_worm.load_contract()
    nn = audience_worm.Onnx(bad_onnx)
    names = [j["name"] for j in c["morphology"]["joints"]]
    with pytest.raises(role_obs.ContractMismatch):
        role_obs.for_policy(nn, names, c)
