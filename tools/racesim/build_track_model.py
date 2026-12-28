"""A track's MuJoCo model: floor, rails and every racer of the roster, in one file Unreal imports through URLab.

    uv run --no-project --python 3.12 --with mujoco==4.1.0 --with numpy python build_track_model.py planar_sprint [--racers go2]

Writes
  data/assets/tracks/<track>.xml              the model (meshes are read from the creatures' own asset folders)
  data/models/tracks/<track>_fingerprint.json options, the world geoms' exact numbers, the racer roster

Rails: one box per centre-line segment and side, 0.3 m tall and 0.1 m thick, at the half width (mitred at corners, 6 m
past the ends of an open track): Unity's TrackBuilder, as MuJoCo geoms. The floor and options are the Go2 training
scene's. Banked surfaces and obstacles arrive in Slice 6.
Racers are attached with a name prefix ("blue_"), so one model holds them all; their numbers come from the
creature fingerprint (tools/racesim/contract.py).
"""

import argparse
import json
import math
import os
import sys
from pathlib import Path

import mujoco

sys.path.insert(0, str(Path(__file__).parent))
from contract import OPT_SCALARS, OPT_VECTORS, floats, option  # noqa: E402
from go2 import constants as G  # noqa: E402
from racelib.roster import SLOT_COLORS, discover_roster, quick_start_lineup  # noqa: E402
from racelib.track import Track, left  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT / "data" / "assets" / "tracks"
MODELS = ROOT / "data" / "models" / "tracks"
RAIL_HALF_HEIGHT, RAIL_HALF_THICK, RAIL_OVERLAP, OPEN_END = 0.15, 0.05, 0.06, 8.0


def card(name):
    return json.loads((ROOT / "data" / "characters" / f"{name}.json").read_text(encoding="utf-8"))


def rails(track: Track):
    """(name, centre x, y, half length, yaw) per rail box, from the mitred offset polylines."""
    n, w = track.n, track.half_width
    verts = n if track.closed else n + 1
    centre, lft, rgt = [], [], []
    for i in range(verts):
        p = track.P(i)

        def unit(a, b):
            dx, dy = b[0] - a[0], b[1] - a[1]
            ln = math.hypot(dx, dy)
            return (dx / ln, dy / ln)

        d_prev = unit(track.P(i - 1), p) if (track.closed or i > 0) else unit(p, track.P(i + 1))
        d_next = unit(p, track.P(i + 1)) if (track.closed or i < n) else d_prev
        lp, ln_ = left(d_prev), left(d_next)
        nx, ny = lp[0] + ln_[0], lp[1] + ln_[1]
        nl = math.hypot(nx, ny)
        nrm = (nx / nl, ny / nl)
        k = 1.0 / max(0.5, nrm[0] * ln_[0] + nrm[1] * ln_[1])  # mitre length
        if not track.closed and i == 0:
            p = (p[0] - d_next[0] * OPEN_END, p[1] - d_next[1] * OPEN_END)
        elif not track.closed and i == n:
            p = (p[0] + d_prev[0] * OPEN_END, p[1] + d_prev[1] * OPEN_END)
        centre.append(p)
        lft.append((p[0] + nrm[0] * w * k, p[1] + nrm[1] * w * k))
        rgt.append((p[0] - nrm[0] * w * k, p[1] - nrm[1] * w * k))
    out = []
    for i in range(n):
        j = (i + 1) % verts
        for side, pts in (("L", lft), ("R", rgt)):
            a, b = pts[i], pts[j]
            dx, dy = b[0] - a[0], b[1] - a[1]
            out.append(
                (
                    f"rail_{side}{i}",
                    0.5 * (a[0] + b[0]),
                    0.5 * (a[1] + b[1]),
                    0.5 * math.hypot(dx, dy) + RAIL_OVERLAP,
                    math.atan2(dy, dx),
                )
            )
    return out


def _rewrite_child_meshes(child: mujoco.MjSpec, child_xml: Path) -> None:
    """Resolve child mesh paths relative to ASSETS so mixed creatures never collide on meshdir."""
    mesh_base = (child_xml.parent / (child.meshdir or "")).resolve()
    child.meshdir = ""
    for mesh in child.meshes:
        if mesh.file:
            mesh_abs = (mesh_base / mesh.file).resolve()
            mesh.file = os.path.relpath(mesh_abs, ASSETS).replace("\\", "/")


def _resolve_slots(racer_cards: list[str] | None, slot_specs: list[str] | None, num_slots: int = 8) -> list[dict]:
    """Return normalized slot dicts from explicit --slots, --racers, or default Quick Start lineup."""
    if racer_cards:
        out = []
        for i, cname in enumerate(racer_cards):
            c = card(cname)
            out.append(
                {
                    "slot": i,
                    "label": f"{c['displayName']} #{i + 1}",
                    "color": list(SLOT_COLORS[i % len(SLOT_COLORS)]),
                    "card": cname,
                    "creature": c["id"],
                    "brain": None,
                    "getupBrain": "",
                }
            )
        return out

    if slot_specs:
        roster = discover_roster(ROOT)
        by_brain = {p.name: p for p in roster}
        out = []
        for i, token in enumerate(slot_specs):
            if token in by_brain:
                pkg = by_brain[token]
                cname = pkg.creature
                c = card(cname)
                brain_name = pkg.name
                getup_name = pkg.getup_brain or ""
            else:
                cname = token
                c = card(cname)
                brain_name = None
                getup_name = ""
            out.append(
                {
                    "slot": i,
                    "label": f"{c['displayName']} #{i + 1}",
                    "color": list(SLOT_COLORS[i % len(SLOT_COLORS)]),
                    "card": cname,
                    "creature": c["id"],
                    "brain": brain_name,
                    "getupBrain": getup_name,
                }
            )
        return out

    lineup = quick_start_lineup(discover_roster(ROOT), num_slots=num_slots)
    return [
        {
            "slot": s.slot,
            "label": s.label,
            "color": list(s.color),
            "card": s.creature,
            "creature": s.creature,
            "brain": s.brain,
            "getupBrain": s.getup_brain or "",
        }
        for s in lineup
    ]


def _brain_command_limits(brain_name: str) -> tuple[float | None, float | None]:
    """Read (vx_max, wz_max) from unite/brains/<brain>/policy.training.json if present."""
    if not brain_name:
        return None, None
    card_path = ROOT / "unite" / "brains" / brain_name / "policy.training.json"
    if not card_path.is_file():
        return None, None
    try:
        data = json.loads(card_path.read_text(encoding="utf-8"))
        ranges = data.get("skill", {}).get("command_ranges", {})
        vx = ranges.get("vx")
        wz = ranges.get("wz")
        vx_max = float(vx[1]) if isinstance(vx, list) and len(vx) >= 2 else None
        wz_max = float(wz[1]) if isinstance(wz, list) and len(wz) >= 2 else None
        return vx_max, wz_max
    except (OSError, ValueError, TypeError, json.JSONDecodeError):
        return None, None


def build(track_id, racer_cards=None, slot_specs=None, num_slots=8):
    track = Track.load(track_id)
    if track.terrain != "flat":
        raise SystemExit(f"{track_id}: {track.terrain} terrain is built in Slice 6 (banked surface, obstacles)")
    slots = _resolve_slots(racer_cards, slot_specs, num_slots=num_slots)
    scene = mujoco.MjModel.from_xml_path(str(G.SCENE_XML))  # base options and floor

    spec = mujoco.MjSpec()
    spec.modelname = f"porace_{track_id}"
    spec.compiler.degree = False
    spec.meshdir = ""
    o = spec.option
    for k in OPT_SCALARS:
        setattr(o, k, getattr(scene.opt, k))
    for k in OPT_VECTORS:
        getattr(o, k)[:] = getattr(scene.opt, k)
    if any(s["creature"] == "unitree_r1_a5" for s in slots):
        # Shared implicitfast solver verified stable for BOTH go2 and unitree_r1_a5 at 4 ms / 50 Hz.
        o.timestep = 0.004
        o.integrator = 3  # mjINT_IMPLICITFAST
        o.solver = 2  # mjSOL_NEWTON
        o.iterations = 10
        o.ls_iterations = 20
        o.impratio = 1.0

    wb = spec.worldbody
    fi = mujoco.mj_name2id(scene, mujoco.mjtObj.mjOBJ_GEOM, "floor")
    floor = wb.add_geom(name="floor", type=mujoco.mjtGeom.mjGEOM_PLANE, size=[0, 0, 0.01])
    floor.friction = scene.geom_friction[fi]
    floor.condim = int(scene.geom_condim[fi])
    floor.priority = int(scene.geom_priority[fi])
    floor.contype = int(scene.geom_contype[fi])
    floor.conaffinity = int(scene.geom_conaffinity[fi])
    floor.rgba = [0.22, 0.24, 0.27, 1]
    for name, x, y, half, yaw in rails(track):
        g = wb.add_geom(
            name=name,
            type=mujoco.mjtGeom.mjGEOM_BOX,
            size=[half, RAIL_HALF_THICK, RAIL_HALF_HEIGHT],
            pos=[x, y, RAIL_HALF_HEIGHT],
            quat=[math.cos(yaw / 2), 0, 0, math.sin(yaw / 2)],
        )
        g.rgba = [0.85, 0.25, 0.15, 1]

    roster = []
    for i, slot in enumerate(slots):
        cname = slot["card"]
        c = card(cname)
        if track.terrain not in c["terrains"]:
            print(f"{slot['label']} sits out {track.name} ({track.terrain})")
            continue
        prefix = f"slot{i}_"
        child_xml = ROOT / c["model"]
        child = mujoco.MjSpec.from_file(str(child_xml))
        _rewrite_child_meshes(child, child_xml)
        frame = wb.add_frame(
            pos=[-40.0, -40.0 + 3.0 * i, c["homeHeight"] + 5.0]
        )  # placeholder (parking) pose: the race places every racer itself
        frame.attach_body(child.body(c["rootBody"]), prefix, "")
        brain_name = slot["brain"] or c["brains"][track.terrain]
        vx_max, wz_max = _brain_command_limits(brain_name)
        cruise = float(c["cruise"])
        max_yaw = float(c["maxYawRate"])
        if vx_max is not None and vx_max > 0.0:
            cruise = min(cruise, vx_max)
        if wz_max is not None and wz_max > 0.0:
            max_yaw = min(max_yaw, wz_max)
        roster.append(
            {
                "slot": i,
                "name": slot["label"],
                "card": cname,
                "prefix": prefix,
                "creature": c["id"],
                "fingerprint": c["fingerprint"],
                "color": slot["color"],
                "cruise": cruise,
                "maxYawRate": max_yaw,
                "homeHeight": c["homeHeight"],
                "usesUnstick": c["usesUnstick"],
                "holdsHeadingAtRest": c.get("holdsHeadingAtRest", False),
                "impratio": 1.0 if any(s["creature"] == "unitree_r1_a5" for s in slots) else c.get("impratio", 100.0),
                "kind": c["kind"],
                "brain": brain_name,
                "getupBrain": slot["getupBrain"] or c["brains"].get("getup", ""),
            }
        )

    m = spec.compile()
    ASSETS.mkdir(parents=True, exist_ok=True)
    MODELS.mkdir(parents=True, exist_ok=True)
    xml_path = ASSETS / f"{track_id}.xml"
    xml_path.write_text(spec.to_xml(), encoding="utf-8", newline="\n")
    m2 = mujoco.MjModel.from_xml_path(str(xml_path))  # the file must reload to the same model
    assert (m2.nq, m2.nu, m2.ngeom) == (m.nq, m.nu, m.ngeom)

    T = mujoco.mjtObj
    geoms = []
    for g in range(m2.ngeom):
        if m2.geom_bodyid[g] != 0:
            continue
        geoms.append(
            {
                "name": mujoco.mj_id2name(m2, T.mjOBJ_GEOM, g),
                "type": int(m2.geom_type[g]),
                "pos": floats(m2.geom_pos[g]),
                "quat": floats(m2.geom_quat[g]),
                "size": floats(m2.geom_size[g]),
                "friction": floats(m2.geom_friction[g]),
                "margin": float(m2.geom_margin[g]),
                "gap": float(m2.geom_gap[g]),
                "solref": floats(m2.geom_solref[g]),
                "solimp": floats(m2.geom_solimp[g]),
            }
        )
    fp = {
        "track": track_id,
        "model": f"data/assets/tracks/{track_id}.xml",
        "option": option(m2),
        "world": {"geoms": geoms},
        "racers": roster,
    }
    fp_path = MODELS / f"{track_id}_fingerprint.json"
    fp_path.write_text(json.dumps(fp, indent=1) + "\n", encoding="utf-8", newline="\n")
    print(
        f"{track.name}: {len(geoms)} world geoms ({len(geoms) - 1} rails), {len(roster)} racers, nq {m2.nq} nu {m2.nu}"
        f"\n  wrote {xml_path.relative_to(ROOT)}\n  wrote {fp_path.relative_to(ROOT)}"
    )
    return m2, fp


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("track")
    ap.add_argument("--racers", nargs="+", default=None, help="explicit character cards to put on the grid")
    ap.add_argument("--slots", nargs="+", default=None, help="explicit UNITE brain or creature ids per slot")
    ap.add_argument("--num-slots", type=int, default=8, help="slot count for default Quick Start lineup")
    a = ap.parse_args()
    build(a.track, racer_cards=a.racers, slot_specs=a.slots, num_slots=a.num_slots)
