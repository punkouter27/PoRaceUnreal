"""The reference race: one race on CPU MuJoCo with the real brains, printing the same result line Unreal prints.

    uv run --no-project --python 3.12 --with mujoco==4.1.0 --with onnxruntime --with numpy python race.py planar_sprint --seed 1
      [--racers blue,matt] [--laps 2] [--flip-at 20 [--flip-count 2]] [--no-tactics] [--handicap] [--yellow-flag]
      [--audit | --contact-gate] [--mjb Saved/PoRace/model_bound_<track>.mjb] [--log race.jsonl]

Exit: 0 all finished, 1 not (unless --limit was given), 4 --contact-gate failed.

--mjb steps the model Unreal ran (saved by the controller) instead of the track XML: then Unreal and Python step the
same numbers, and the finish times should match exactly.
"""

import argparse
import json
import sys
import time
from pathlib import Path

import mujoco

sys.path.insert(0, str(Path(__file__).parent))
from go2.sim import brain  # noqa: E402
from racelib.model import apply_numbers, apply_option  # noqa: E402
from racelib.race import Entry, Race  # noqa: E402
from racelib.track import Track  # noqa: E402
from racelib.unite_racer import UniteRacer  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


def load(track_id, mjb):
    """The track model with the fingerprints' exact numbers, as URacerController::BindRace makes it: the track's options
    and world, then every racer's body (by prefix), then mj_setConst (racelib/model.py)."""
    fp = json.loads((ROOT / "data" / "models" / "tracks" / f"{track_id}_fingerprint.json").read_text())
    m = mujoco.MjModel.from_binary_path(str(mjb)) if mjb else mujoco.MjModel.from_xml_path(str(ROOT / fp["model"]))
    apply_option(m, fp["option"])
    missing = apply_numbers(m, fp["world"])
    for r in fp["racers"]:
        missing += apply_numbers(m, json.loads((ROOT / r["fingerprint"]).read_text())["model"], r["prefix"])
    assert missing == 0, f"{missing} names of the fingerprints are not in the model"
    d = mujoco.MjData(m)
    mujoco.mj_setConst(m, d)
    return m, d, fp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("track")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--laps", type=int, default=0)
    ap.add_argument("--flip-at", type=float, default=-1.0)
    ap.add_argument(
        "--flip-count", type=int, default=1, help="racers knocked over at --flip-at: the leader, then the next"
    )
    ap.add_argument("--no-tactics", action="store_true", help="fixed lanes (Unity -noTactics)")
    ap.add_argument(
        "--predictive-tactics",
        action="store_true",
        help="interactive realism mode: speed-sorted 2.2 m grid, TTC passing, hysteresis, tilt damping, safe respawn",
    )
    ap.add_argument("--handicap", action="store_true", help="head starts that equalise expected finish times")
    ap.add_argument(
        "--yellow-flag", action="store_true", help="the yellow flag (on in interactive races, off in tests)"
    )
    ap.add_argument("--audit", action="store_true", help="log the contact audit")
    ap.add_argument("--contact-gate", action="store_true", help="the contact audit, and fail (exit 4) past its limits")
    ap.add_argument("--intro", type=float, default=0.0, help="seconds of racer intro before the countdown")
    ap.add_argument(
        "--finish-window", type=float, default=0.0, help="call the race this long after the winner (0: off)"
    )
    ap.add_argument("--limit", type=float, default=None, help="call the race this long after the start (default 600 s)")
    ap.add_argument(
        "--racers", help="comma-separated racer names on the grid (default: every racer of the track model)"
    )
    ap.add_argument("--mjb", type=Path)
    ap.add_argument("--log", type=Path, help="JSONL: every racer's distance and state at 10 Hz")
    a = ap.parse_args()

    m, d, fp = load(a.track, a.mjb)
    mujoco.mj_resetData(m, d)  # as FRaceRules::Setup: reset, the draw (each racer reset onto its slot), one forward
    want = [n.strip().lower() for n in a.racers.split(",")] if a.racers else None
    entries, parked = [], []
    for r in fp["racers"]:
        card = json.loads((ROOT / "data" / "characters" / f"{r['card']}.json").read_text())
        if card["kind"] not in ("go2", "humanoid", "quadruped", "arachnid", "free"):
            raise ValueError(f"unsupported non-UNITE racer kind {card['kind']!r} ({r['card']})")
        getup_name = r.get("getupBrain") or ""
        getup_policy = brain(getup_name) if getup_name else None
        cid = r["creature"]

        def _latest_skill_brain(creature: str, skills: tuple[str, ...]) -> str | None:
            import re as _re

            best = None
            broot = ROOT / "unite" / "brains"
            if not broot.is_dir():
                return None
            for d in broot.iterdir():
                sc_p = d / "policy.json"
                if not sc_p.is_file() or not (d / "policy.onnx").is_file():
                    continue
                try:
                    sc = json.loads(sc_p.read_text(encoding="utf-8"))
                except (OSError, json.JSONDecodeError):
                    continue
                if sc.get("creature") != creature:
                    continue
                sk = str(sc.get("skill") or "").lower()
                if sk not in skills:
                    continue
                m_ver = _re.search(r"_v(\d+)(?:_|$)", d.name)
                ver = int(m_ver.group(1)) if m_ver else 1
                key = (-skills.index(sk), ver, d.name)
                if best is None or key > best[0]:
                    best = (key, d.name)
            return best[1] if best else None

        v_name = _latest_skill_brain(
            cid, ("bow_play", "cheer_shake", "bob_dance", "sway_dance", "bounce_cheer", "hop_in_place")
        )
        h_name = _latest_skill_brain(cid, ("stand", "hold_centre"))
        victory_hop = (
            brain(v_name) if v_name and (ROOT / "unite" / "brains" / v_name / "policy.onnx").is_file() else None
        )
        hold_pose = brain(h_name) if h_name and (ROOT / "unite" / "brains" / h_name / "policy.onnx").is_file() else None
        racer = UniteRacer(
            m,
            d,
            r["creature"],
            r["prefix"],
            brain(r["brain"]),
            r["homeHeight"],
            getup=getup_policy,
            victory_hop=victory_hop,
            hold_pose=hold_pose,
        )
        tokens = {r["name"].lower(), r["prefix"].lower(), r["prefix"].rstrip("_").lower()}
        if want is not None and not (tokens & set(want)):
            parked.append(racer)
            continue
        entries.append(
            Entry(
                r["name"],
                racer,
                r["cruise"],
                r["maxYawRate"],
                r["usesUnstick"],
                card.get("holdsHeadingAtRest", False),
                card.get("impratio", 100.0),
                tuple(r["prefix"] + f for f in card.get("footGeoms", [])),
                card.get("pace", 1.0),
                card.get("width", 0.35),
            )
        )
    race = Race(
        Track.load(a.track),
        entries,
        a.seed,
        laps=a.laps,
        flip_at=a.flip_at,
        flip_count=a.flip_count,
        parked=parked,
        tactics=not a.no_tactics,
        predictive_tactics=a.predictive_tactics,
        handicap=a.handicap,
        yellow_flag=a.yellow_flag,
        audit=a.audit or a.contact_gate,
        intro_steps=round(a.intro / 0.004),
        finish_window_steps=round(a.finish_window / 0.004),
        limit_steps=round((a.limit if a.limit is not None else 600.0) / 0.004),
    )
    mujoco.mj_forward(m, d)
    log = a.log.open("w") if a.log else None
    t0 = time.perf_counter()
    while not race.over:
        race.pre_step()
        race.control()
        mujoco.mj_step(m, d)
        if log and race.step % 25 == 0:
            log.write(
                json.dumps(
                    {
                        "step": race.step,
                        "phase": race.phase,
                        "t": round(race.race_time(), 3),
                        "yellow": race.yellow.out,
                        "racers": [
                            [e.name, round(e.distance, 3), e.state, e.racer.mode, round(e.lateral, 3), e.intent]
                            for e in entries
                        ],
                    }
                )
                + "\n"
            )
    print(f"[Race] {race.result_line()}")
    for ev in race.events:
        if ev[1] in ("pass", "yellow", "green"):
            print(f"[Event] {(ev[0] - race.race_start) * 0.004:.2f}s {' '.join(ev[1:])}")
    fails = []
    if race.auditor:
        print(f"[ContactAudit] {race.auditor.line()}")
        fails = race.auditor.failures() if a.contact_gate else []
        for f in fails:
            print(f"[ContactGate] FAIL {f}")
    print(f"[Perf] {race.step} physics steps in {time.perf_counter() - t0:.1f} s on the CPU")
    if fails:
        return 4
    return 0 if race.finished == len(entries) or a.limit is not None else 1


if __name__ == "__main__":
    sys.exit(main())
