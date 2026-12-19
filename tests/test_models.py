"""Racer models step without NaN, and retired UNITE packages remain internally consistent but inactive."""

import hashlib
import json
from pathlib import Path

import mujoco
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parent.parent
TRACKS = sorted((ROOT / "data" / "models" / "tracks").glob("*_fingerprint.json"))
BRAINS = sorted((ROOT / "unite" / "brains").glob("*/policy.onnx"))


@pytest.mark.parametrize("fp", TRACKS, ids=lambda p: p.stem)
def test_track_model_steps_without_nan(fp):
    model_path = ROOT / json.loads(fp.read_text(encoding="utf-8"))["model"]
    m = mujoco.MjModel.from_xml_path(str(model_path))
    d = mujoco.MjData(m)
    mujoco.mj_resetData(m, d)
    for _ in range(250):  # 1 s at the race's 4 ms step, zero controls: everything falls / settles
        mujoco.mj_step(m, d)
    assert np.isfinite(d.qpos).all() and np.isfinite(d.qvel).all()
    assert m.opt.gravity[2] == pytest.approx(-9.81)


def test_unite_brain_packages_and_registry_are_consistent():
    assert BRAINS, "no UNITE brain packages found under unite/brains/"
    registry = json.loads((ROOT / "agents" / "registry.json").read_text(encoding="utf-8"))
    lock = json.loads((ROOT / "contracts.lock.json").read_text(encoding="utf-8"))
    locked = {c["id"]: c["hashes"] for c in lock["creatures"]}
    by_path = {p["path"]: p for p in registry["policies"]}
    for onnx_path in BRAINS:
        pkg = onnx_path.parent
        for fname in ("policy.onnx", "policy.json", "policy.training.json", "train_log.csv"):
            assert (pkg / fname).is_file(), f"missing {fname} in {pkg}"
        sc = json.loads((pkg / "policy.json").read_text(encoding="utf-8"))
        rel = onnx_path.relative_to(ROOT).as_posix()
        registry_entry = by_path[rel]
        assert registry_entry["status"] == "retired_v3"
        assert registry_entry["active"] is False
        assert registry_entry["tier"] == "legacy"
        assert registry_entry["ready"] is False
        assert sc["portable"] is True and sc["contract_version"] == 3
        sha = hashlib.sha256(onnx_path.read_bytes()).hexdigest()
        assert sc["policy_sha256"] == sha
        assert sc["creature"] in locked
        assert registry_entry["policy_sha256"] == sha


@pytest.mark.parametrize("onnx_path", BRAINS, ids=lambda p: p.parent.name)
def test_brain_loads_and_runs(onnx_path):
    ort = pytest.importorskip("onnxruntime")
    sess = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    feeds = {}
    for inp in sess.get_inputs():
        shape = [d if isinstance(d, int) else 1 for d in inp.shape]
        feeds[inp.name] = np.zeros(shape, np.float32)
    outs = sess.run(None, feeds)
    assert outs and all(np.isfinite(o).all() for o in outs)
