"""The generated contract files (fingerprints, RaceContract.gen.h) match the reference constants and models (tools/racesim/contract.py)."""

import mujoco


def test_mujoco_is_the_contract_version():
    import contract

    assert mujoco.__version__ == contract.MUJOCO_VERSION == "4.0.0"


def test_generated_contract_is_current(run_racesim):
    p = run_racesim("contract.py", "--check")
    assert p.returncode == 0, p.stdout + p.stderr
    assert "STALE" not in p.stdout
