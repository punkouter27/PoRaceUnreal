"""The UNITE R1 mounts on this app's track with the contract physics; the guest loop runs and its fall rule fires.

No brain here: a zero action only PD-holds the default pose, which cannot balance a humanoid, so it must fall.
"""

import types

import numpy as np
import pytest
from racelib import r1_guest, role_obs

pytestmark = pytest.mark.skipif(
    not (r1_guest.CREATURE_DIR / "contract.json").is_file(), reason="PoPunkouterSoftware/docs/unite is not present"
)


def test_scene_strips_the_racers_and_keeps_the_contract_physics():
    s = r1_guest.scene(r1_guest.load_r1_contract())  # raises on an R15 mismatch or a surviving racer body
    assert s["physics_option_asserted"] and s["nu"] == 26


def test_zero_action_r1_falls_and_is_counted_once():
    c = r1_guest.load_r1_contract()
    names = [j["name"] for j in c["morphology"]["joints"]]
    iface = role_obs.RoleInterface(c, names)
    stub = types.SimpleNamespace(act=lambda obs: np.zeros(28, np.float32))
    res = r1_guest.run(r1_guest.TRACK, 3.0, stub, iface)
    assert res["falls"] == 1 and not res["standing_at_end"]
    assert res["height_start_end"][0] > 0.7
