"""Slice U6 forced-flip fall-recovery gate for UNITE v4 ``getup`` brains.

Tests a verified ``(loco, getup)`` brain pair on a creature's standalone UNITE v4 model across N seeded
fallen poses (supine, prone, side-lying). Passes when at least ``--min-passes`` (default: ceil(0.9 * trials),
i.e. 9/10) recover cleanly back to ``loco`` mode within 5 s without resetting or producing NaNs.

Usage:
    uv run python tools/racesim/check_getup.py --creature go2 --loco go2_walk_v2 --getup go2_getup_v2 --trials 10
    uv run python tools/racesim/check_getup.py --creature unitree_r1_a5 --loco r1_walk_v12_portable --getup r1_getup_v1 --trials 10
    uv run python tools/racesim/check_getup.py --selftest
"""

from __future__ import annotations

import argparse
import math
import random
import sys
from pathlib import Path

import mujoco
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from go2.sim import brain  # noqa: E402
from racelib.unite_racer import FALLEN_STEPS, GETUP, LOCO, UPRIGHT_RECOVERY_DECISIONS, UniteRacer  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


def _quat_from_rpy(roll: float, pitch: float, yaw: float) -> list[float]:
    cr, sr = math.cos(roll * 0.5), math.sin(roll * 0.5)
    cp, sp = math.cos(pitch * 0.5), math.sin(pitch * 0.5)
    cy, sy = math.cos(yaw * 0.5), math.sin(yaw * 0.5)
    return [
        cr * cp * cy + sr * sp * sy,
        sr * cp * cy - cr * sp * sy,
        cr * sp * cy + sr * cp * sy,
        cr * cp * sy - sr * sp * cy,
    ]


def _apply_fallen_pose(racer: UniteRacer, rng: random.Random, home_height: float, mode: str) -> None:
    is_quad = home_height < 0.45
    yaw = rng.uniform(-math.pi, math.pi)
    if mode == "supine":
        if is_quad:
            roll, pitch, z = math.pi + rng.uniform(-0.25, 0.25), rng.uniform(-0.2, 0.2), max(0.18, 0.65 * home_height)
        else:
            roll, pitch, z = (
                rng.uniform(-0.2, 0.2),
                -0.5 * math.pi + rng.uniform(-0.2, 0.2),
                max(0.16, 0.30 * home_height),
            )
    elif mode == "prone":
        if is_quad:
            roll, pitch, z = rng.uniform(-0.3, 0.3), rng.uniform(-0.3, 0.3), max(0.32, 1.15 * home_height)
        else:
            roll, pitch, z = (
                rng.uniform(-0.2, 0.2),
                0.5 * math.pi + rng.uniform(-0.2, 0.2),
                max(0.16, 0.30 * home_height),
            )
    else:  # side-lying
        side = 1.0 if rng.random() < 0.5 else -1.0
        roll, pitch, z = (
            side * 0.5 * math.pi + rng.uniform(-0.2, 0.2),
            rng.uniform(-0.2, 0.2),
            max(0.28, 1.00 * home_height) if is_quad else max(0.24, 0.35 * home_height),
        )

    d = racer.d
    d.qpos[racer.root_q : racer.root_q + 3] = [0.0, 0.0, z]
    d.qpos[racer.root_q + 3 : racer.root_q + 7] = _quat_from_rpy(roll, pitch, yaw)
    d.qvel[racer.root_v : racer.root_v + 6] = 0.0
    d.qvel[racer.vadr] = 0.0
    mujoco.mj_forward(racer.m, d)


def run_trials(
    creature: str, loco_name: str, getup_name: str, trials: int = 10, seed: int = 42, min_passes: int | None = None
) -> int:
    scene = ROOT / "unite" / "models" / creature / "scene.xml"
    if not scene.is_file():
        print(f"ERROR: missing deployed model scene at {scene}", file=sys.stderr)
        return 2
    m = mujoco.MjModel.from_xml_path(str(scene))
    d = mujoco.MjData(m)
    m.opt.timestep = 0.004
    m.opt.integrator = 3  # implicitfast
    home_h = float(m.key_qpos[0, 2]) if m.nkey else 0.7332 if creature == "unitree_r1_a5" else 0.27
    loco_p = brain(loco_name)
    getup_p = brain(getup_name)
    racer = UniteRacer(m, d, creature, "", loco_p, home_height=home_h, getup=getup_p)

    rng = random.Random(seed)
    modes = ("supine", "prone", "side")
    required = min_passes if min_passes is not None else math.ceil(0.9 * trials)
    passed = 0

    for t in range(trials):
        mode = modes[t % len(modes)]
        racer.resets = 0
        racer.reset_to_spawn()
        racer.target[:] = (0.5, 0.0, 0.0)
        for _ in range(50):  # 0.2 s initial walking
            racer.update_state()
            racer.control()
            mujoco.mj_step(m, d)

        _apply_fallen_pose(racer, rng, home_h, mode)
        saw_getup = False
        recovered = False
        nan_hit = False
        elapsed_steps = 0
        for s in range(1, FALLEN_STEPS + 1):
            elapsed_steps = s
            did_reset = racer.update_state()
            if racer.mode == GETUP:
                saw_getup = True
            racer.control()
            mujoco.mj_step(m, d)
            if not (np.isfinite(d.qpos).all() and np.isfinite(d.qvel).all()):
                nan_hit = True
                break
            if did_reset:
                break
            if saw_getup and racer.mode == LOCO:
                recovered = True
                break
        ok = recovered and not nan_hit and racer.resets == 0
        if ok:
            passed += 1
        print(
            f"[Trial {t + 1:2d}/{trials}] mode={mode:6s} {'PASS' if ok else 'FAIL'} "
            f"t={elapsed_steps * 0.004:.2f}s saw_getup={saw_getup} resets={racer.resets} nan={nan_hit} "
            f"up_z={racer.up_z():.3f} z={float(d.qpos[racer.root_q + 2]):.3f}"
        )

    ok_all = passed >= required
    print(
        f"[GetupGate] {'PASS' if ok_all else 'FAIL'} {creature} ({loco_name} + {getup_name}): {passed}/{trials} (need >= {required})"
    )
    return 0 if ok_all else 1


def selftest() -> int:
    """Offline state-machine sanity check (requires no trained getup ONNX)."""
    scene = ROOT / "unite" / "models" / "go2" / "scene.xml"
    m = mujoco.MjModel.from_xml_path(str(scene))
    d = mujoco.MjData(m)
    m.opt.timestep = 0.004
    m.opt.integrator = 3
    go2_onnx = ROOT / "unite" / "brains" / "go2_walk_v2" / "policy.onnx"

    class _Stub:
        path = go2_onnx
        num_obs = 67
        num_actions = 12

        def __call__(self, _obs):
            return np.zeros(12, dtype=np.float32)

    racer = UniteRacer(m, d, "go2", "", _Stub(), home_height=0.27, getup=_Stub())
    racer.reset_to_spawn()
    _apply_fallen_pose(racer, random.Random(0), 0.27, "supine")
    assert not racer.update_state()
    assert racer.mode == GETUP and racer.recovering

    # Place back upright and run UPRIGHT_RECOVERY_DECISIONS decisions -> transitions back to LOCO.
    d.qpos[racer.root_q + 2] = 0.27
    d.qpos[racer.root_q + 3 : racer.root_q + 7] = [1.0, 0.0, 0.0, 0.0]
    mujoco.mj_forward(m, d)
    for _ in range(UPRIGHT_RECOVERY_DECISIONS):
        assert not racer.update_state()
        racer.decide()
    assert racer.mode == LOCO and not racer.recovering and racer.resets == 0
    print("[GetupGate] selftest OK")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify UNITE v4 getup brain >= 9/10 forced-flip recovery gate.")
    ap.add_argument("--selftest", action="store_true", help="Run offline state-machine check without getup ONNX.")
    ap.add_argument("--creature", default="go2", help="UNITE creature id (go2, unitree_r1_a5)")
    ap.add_argument("--loco", default="go2_walk_v2", help="Locomotion brain folder under unite/brains/")
    ap.add_argument("--getup", default="", help="Getup brain folder under unite/brains/")
    ap.add_argument("--trials", type=int, default=10)
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--min-passes", type=int, default=None)
    args = ap.parse_args()
    if args.selftest:
        return selftest()
    if not args.getup:
        ap.error("--getup <brain_id> is required (or pass --selftest)")
    return run_trials(args.creature, args.loco, args.getup, args.trials, args.seed, args.min_passes)


if __name__ == "__main__":
    sys.exit(main())
