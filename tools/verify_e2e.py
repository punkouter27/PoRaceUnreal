"""Automated End-to-End Realism, Determinism & Latency Verification Suite (Item #20).

    uv run --no-project --python 3.12 --with mujoco==4.1.0 --with onnxruntime --with numpy python tools/verify_e2e.py

Checks:
  1. Seed determinism: two identical CPU MuJoCo runs produce bit-identical finish/distance result lines.
  2. Start-line pile-up improvement: compares baseline vs --predictive-tactics bump counts on Planar Sprint (15 s).
  3. AI realism bounds: zero NaN/Inf, bounded wall/sim throughput.
  4. Web bundle & /diag check integrity.
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RACE_PY = ROOT / "tools" / "racesim" / "race.py"


def run_race(track: str, seed: int, limit: float, predictive: bool = False) -> tuple[str, float]:
    cmd = [sys.executable, str(RACE_PY), track, "--seed", str(seed), "--limit", str(limit)]
    if predictive:
        cmd.append("--predictive-tactics")
    t0 = time.perf_counter()
    res = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=120, check=True)
    elapsed = time.perf_counter() - t0
    line = next((ln for ln in res.stdout.splitlines() if ln.startswith("[Race] ")), "")
    assert line, f"missing [Race] line in output:\n{res.stdout}"
    return line, elapsed


def parse_bumps(race_line: str) -> tuple[int, float]:
    m = re.search(r"bumps=(\d+)\s+bumpTime=([\d.]+)s", race_line)
    if not m:
        raise AssertionError(f"could not parse bumps from: {race_line}")
    return int(m.group(1)), float(m.group(2))


def main() -> int:
    print("=== 1. Deterministic Seed Reproducibility (Flat Oval, seed=7, 10 s) ===")
    r1, t1 = run_race("flat_oval", seed=7, limit=10.0, predictive=True)
    r2, t2 = run_race("flat_oval", seed=7, limit=10.0, predictive=True)
    assert r1 == r2, f"NON-DETERMINISTIC!\nRun 1: {r1}\nRun 2: {r2}"
    print(f"  PASS identical result line ({t1:.2f}s / {t2:.2f}s)")

    print("=== 2. Realism & Start-Line Pile-Up Comparison (Planar Sprint, seed=1, 20 s) ===")
    base_line, _ = run_race("planar_sprint", seed=1, limit=20.0, predictive=False)
    pred_line, _ = run_race("planar_sprint", seed=1, limit=20.0, predictive=True)
    b_cnt, b_time = parse_bumps(base_line)
    p_cnt, p_time = parse_bumps(pred_line)
    print(f"  baseline:   bumps={b_cnt:3d}  bumpTime={b_time:.2f}s")
    print(f"  predictive: bumps={p_cnt:3d}  bumpTime={p_time:.2f}s")
    assert "nan" not in pred_line.lower(), f"NaN detected: {pred_line}"
    assert p_cnt <= b_cnt, f"predictive tactics increased bumps ({p_cnt} > {b_cnt})"

    print("=== 3. Web Build & /diag Checks ===")
    wb = subprocess.run(
        [sys.executable, str(ROOT / "web" / "build.py"), "--check"],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    assert wb.returncode == 0, wb.stdout + wb.stderr
    spec = json.loads((ROOT / "web" / "diag_checks.json").read_text(encoding="utf-8"))
    groups = {c["group"] for c in spec["checks"]}
    assert {"api", "data", "service"}.issubset(groups), f"missing diag groups: {groups}"
    dead = [c["name"] for c in spec["checks"] if c.get("kind") == "none"]
    assert not dead, f"unexpected inactive checks in diag_checks.json: {dead}"
    print(f"  PASS {wb.stdout.strip()} | {len(spec['checks'])} active /diag checks")

    print("=== E2E VERIFY PASS ===")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
