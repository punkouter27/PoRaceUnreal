"""End to end: the tactics / yellow-flag self-test and UNITE v3 portable brains running on PoRace's track."""

from pathlib import Path

import pytest
from racelib import r1_guest, role_obs

ROOT = Path(__file__).resolve().parent.parent


def test_rules_selftest(run_racesim):
    p = run_racesim("selftest.py")
    assert p.returncode == 0, p.stdout[-2000:] + p.stderr[-2000:]
    assert "[SelfTest] all passed" in p.stdout


@pytest.mark.skipif(
    not (r1_guest.CREATURE_DIR / "contract.json").is_file(),
    reason="PoPunkouterSoftware/docs/unite is not present",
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
