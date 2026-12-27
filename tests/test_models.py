"""Racer models step without NaN, and only UNITE v4 trained models and brains remain in PoRaceUnreal."""

import hashlib
import json
from pathlib import Path

import mujoco
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parent.parent
TRACKS = sorted((ROOT / "data" / "models" / "tracks").glob("*_fingerprint.json"))
BRAINS = sorted((ROOT / "unite" / "brains").glob("*/policy.onnx"))
REMOVED_NON_UNITE_PATHS = (
    "data/assets/g1",
    "data/assets/grandma",
    "data/assets/matt",
    "data/assets/stroller",
    "data/assets/go2",
    "data/models/unity_flat",
    "data/models/matt_fingerprint.json",
    "data/models/stroller_fingerprint.json",
    "Content/Project/Agents/Racers/Matt",
    "Content/Project/Agents/Racers/Stroller",
)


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
        assert registry_entry["status"] == "release"
        assert registry_entry["active"] is True
        assert registry_entry["tier"] == "release"
        assert sc["portable"] is True and sc["ready"] is True and sc["contract_version"] == 4
        sha = hashlib.sha256(onnx_path.read_bytes()).hexdigest()
        assert sc["policy_sha256"] == sha
        assert sc["creature"] in locked
        assert registry_entry["policy_sha256"] == sha


def test_only_unite_trained_models_present():
    """Every ONNX, locked creature, generated header, character card, and track racer must be UNITE v4."""
    for rel in REMOVED_NON_UNITE_PATHS:
        assert not (ROOT / rel).exists(), f"non-UNITE path must not exist: {rel}"

    lock = json.loads((ROOT / "contracts.lock.json").read_text(encoding="utf-8"))
    locked = {c["id"]: c for c in lock["creatures"]}
    registry = json.loads((ROOT / "agents" / "registry.json").read_text(encoding="utf-8"))
    by_path = {p["path"]: p for p in registry["policies"]}

    # 1. Every .onnx in the repo (outside web/dist and .venv) must be a verified UNITE v4 brain package.
    found_onnx = sorted(
        p for p in ROOT.rglob("*.onnx") if "web/dist" not in p.relative_to(ROOT).as_posix() and ".venv" not in p.parts
    )
    assert found_onnx == BRAINS, f"non-UNITE ONNX files found: {[p.relative_to(ROOT).as_posix() for p in found_onnx]}"
    brains_by_creature: dict[str, set[str]] = {}
    for onnx_path in found_onnx:
        rel = onnx_path.relative_to(ROOT).as_posix()
        assert onnx_path.parent.parent == ROOT / "unite" / "brains", rel
        sc = json.loads((onnx_path.parent / "policy.json").read_text(encoding="utf-8"))
        assert sc["portable"] is True and sc["ready"] is True and sc["contract_version"] == 4, rel
        sha = hashlib.sha256(onnx_path.read_bytes()).hexdigest()
        assert sc["policy_sha256"] == sha, rel
        assert sc["creature"] in locked, rel
        for key in ("interface_sha256", "morphology_sha256", "physics_sha256"):
            assert sc[key] == locked[sc["creature"]]["hashes"][key], f"{rel}: {key} mismatch"
        assert rel in by_path and by_path[rel]["policy_sha256"] == sha, rel
        brains_by_creature.setdefault(sc["creature"], set()).add(onnx_path.parent.name)

    # 2. Every locked creature and generated C++ UNITE header must have at least one UNITE v4 brain.
    for cid, entry in locked.items():
        assert entry["contract_version"] == 4, cid
        assert brains_by_creature.get(cid), f"locked creature {cid!r} has no UNITE v4 brain in unite/brains/"
    gen_headers = sorted((ROOT / "Source" / "PoRaceUnreal" / "Unite").glob("*.gen.h"))
    gen_ids = {p.name.removesuffix(".gen.h") for p in gen_headers}
    assert gen_ids == set(locked), f"Unite/*.gen.h ({sorted(gen_ids)}) != contracts.lock.json ({sorted(locked)})"

    # 3. Every character card and track racer must reference a locked UNITE v4 creature, model, and brain.
    cards = sorted((ROOT / "data" / "characters").glob("*.json"))
    assert cards, "no character cards found"
    for card_path in cards:
        card = json.loads(card_path.read_text(encoding="utf-8"))
        cid = card["id"]
        assert cid in locked, f"{card_path.name}: {cid!r} is not in contracts.lock.json"
        assert brains_by_creature.get(cid), f"{card_path.name}: {cid!r} has no UNITE v4 brain"
        assert card["model"].startswith("unite/models/"), (
            f"{card_path.name}: model {card['model']!r} not under unite/models/"
        )
        assert (ROOT / card["model"]).is_file(), card["model"]
        for terrain, brain_name in card["brains"].items():
            assert brain_name in brains_by_creature[cid], (
                f"{card_path.name}: {terrain} brain {brain_name!r} not in unite/brains/"
            )

    for fp_path in TRACKS:
        fp = json.loads(fp_path.read_text(encoding="utf-8"))
        for racer in fp["racers"]:
            cid = racer["creature"]
            assert cid in locked, f"{fp_path.name}: racer {cid!r} not in contracts.lock.json"
            assert racer["brain"] in brains_by_creature.get(cid, set()), (
                f"{fp_path.name}: brain {racer['brain']!r} not UNITE"
            )
            getup_brain = racer.get("getupBrain")
            if getup_brain:
                assert getup_brain in brains_by_creature.get(cid, set()), (
                    f"{fp_path.name}: getupBrain {getup_brain!r} not UNITE for {cid!r}"
                )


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
