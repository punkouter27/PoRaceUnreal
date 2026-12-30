"""Build the static showcase site into web/dist (what the workflow deploys to the Static Web App).

    python web/build.py            # writes web/dist
    python web/build.py --check    # build into a temp dir and validate only (nothing written in the repo)

The policy viewer (/viewer): for each entry of site.json "replays" this script ships the brain's ONNX (dist/policies/)
and a recorded CPU MuJoCo rollout of that brain (docs/parity/*.json: per 50 Hz control step the policy input `obs`, its
output `action`, and the body positions from forward kinematics of the recorded qpos) as dist/data/<name>.json. The page
runs the ONNX in the browser (onnxruntime-web) on each recorded obs and compares the result with the recorded action;
no physics runs in the page. The build checks the same with onnxruntime on CPU (`pyMaxDiff`) and stops above 1e-4.

Version: ONE stamp, computed here once and injected into index.html, diag.html and version.json: "v" + the UTC
yyMMdd of the HEAD commit's committer date (falls back to today, UTC, outside a git checkout). Unreal's Build.cs
uses the same rule, so the game's build stamp and the site's agree for the same commit.
"""

from __future__ import annotations

import argparse
import datetime as dt
import html
import json
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

WEB = Path(__file__).resolve().parent
ROOT = WEB.parent
sys.path.insert(0, str(ROOT / "tools" / "racesim"))
STATIC = [
    "style.css",
    "diag.js",
    "viewer.js",
    "idle.js",
    "app.js",
    "sim_core.js",
    "sim_worker.js",
    "renderer3d.js",
    "audio_engine.js",
    "cloud_ai.js",
    "favicon.svg",
]
GROUPS = ("api", "data", "service")
KINDS = ("files", "version", "none", "inference")
ORT_URL = "https://unpkg.com/onnxruntime-web@1.20.1/dist/ort.wasm.min.mjs"  # the viewer's import (viewer.js)
MAX_POLICY_DIFF = 1e-4
WEB_CREATURES = (
    "go2",
    "unitree_r1_a5",
    "audience_worm3",
    "audience_spider8",
    "racing_cheetah",
    "racing_greyhound",
    "robot_ostrich_racer",
    "armored_racing_crab",
    "racing_beetle_bot",
    "racing_panther",
)
WEB_TRACKS = ("planar_sprint", "flat_oval")


def version_stamp() -> tuple[str, str]:
    """('vYYMMDD', commit sha or '') from the HEAD commit time in UTC."""
    try:
        out = subprocess.run(
            ["git", "log", "-1", "--format=%ct %H"], cwd=ROOT, capture_output=True, text=True, check=True
        ).stdout.split()
        when = dt.datetime.fromtimestamp(int(out[0]), tz=dt.UTC)
        return "v" + when.strftime("%y%m%d"), out[1]
    except (OSError, subprocess.CalledProcessError, IndexError, ValueError):
        return "v" + dt.datetime.now(dt.UTC).strftime("%y%m%d"), ""


def render_content(site: dict, shots: list[dict]) -> str:
    e = html.escape
    # the title is shown once, in the top bar; the page heading is the tagline
    parts = [f"<h1>{e(site['tagline'])}</h1>", '<div class="prose">']
    parts += [f"<p>{e(p)}</p>" for p in site["intro"]]
    parts.append("</div>")
    parts.append('<ul class="facts">')
    parts += [f"<li><b>{e(k)}</b>{e(v)}</li>" for k, v in site["facts"]]
    parts.append("</ul>")
    parts.append(
        "<h2>Watch a brain run</h2><p>The racers&rsquo; trained brains run in your browser on recorded races: "
        '<a class="cta" href="/viewer">Open the policy viewer</a></p>'
    )
    parts.append('<h2 id="screenshots">Screenshots</h2><div class="shots">')
    for s in shots:
        parts.append(
            f'<figure><img src="{e(s["url"])}" width="{s["width"]}" height="{s["height"]}" loading="lazy" '
            f'alt="{e(s["caption"])}"><figcaption>{e(s["caption"])}</figcaption></figure>'
        )
    parts.append("</div>")
    parts.append(
        f'<h2>Source</h2><p><a class="cta" href="{e(site["repo"])}" rel="noopener">View the repository</a></p>'
    )
    return "\n".join(parts)


def png_size(path: Path) -> tuple[int, int]:
    head = path.read_bytes()[:24]
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"{path}: not a PNG")
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


def expand_checks(spec: dict, dist: Path, shot_urls: list[str], policy_urls: list[str]) -> dict:
    out = []
    names = set()
    for c in spec["checks"]:
        for key in ("name", "group", "kind", "label", "purpose"):
            if not c.get(key):
                raise SystemExit(f"diag_checks.json: check {c} has no {key}")
        if c["group"] not in GROUPS or c["kind"] not in KINDS:
            raise SystemExit(f"diag_checks.json: {c['name']}: group must be {GROUPS}, kind {KINDS}")
        if c["name"] in names:
            raise SystemExit(f"diag_checks.json: duplicate check {c['name']}")
        names.add(c["name"])
        item = {k: c[k] for k in ("name", "group", "kind", "label", "purpose")}
        if c["kind"] == "files":
            lists = {"@screenshots": shot_urls, "@policies": policy_urls}
            paths = lists[c["files"]] if isinstance(c["files"], str) else c["files"]
            files = []
            for p in paths:
                f = dist / p.lstrip("/")
                if not f.is_file():
                    raise SystemExit(f"diag_checks.json: {c['name']}: {p} is not in the build")
                kind = "image" if f.suffix.lower() in (".png", ".jpg", ".jpeg", ".webp") else "file"
                files.append({"path": "/" + p.lstrip("/"), "bytes": f.stat().st_size, "type": kind})
            item["files"] = files
        elif c["kind"] == "inference":
            # load onnxruntime-web from the CDN the viewer uses, run the first replay's policy on its first recorded
            # observation and compare with the recorded action
            if c["url"] != ORT_URL or ORT_URL not in (WEB / "viewer.js").read_text(encoding="utf-8"):
                raise SystemExit(f"diag_checks.json: {c['name']}: {c['url']} is not what viewer.js imports ({ORT_URL})")
            first = json.loads((dist / "data" / "replays.json").read_text(encoding="utf-8"))[0]
            item.update(url=c["url"], policy="/" + first["policy"], data=f"/data/{first['name']}.json")
        elif c["kind"] == "version":
            if not (dist / c["path"].lstrip("/")).is_file():
                raise SystemExit(f"diag_checks.json: {c['path']} is not in the build")
            item["path"] = c["path"]
        else:
            item["detail"] = c["detail"]
        out.append(item)
    groups = {c["group"] for c in out}
    if groups != set(GROUPS):
        raise SystemExit(f"diag_checks.json: every section needs a check, missing {set(GROUPS) - groups}")
    return {"checks": out}


def build_replays(site: dict, dist: Path) -> list[dict]:
    """dist/policies/<brain>.onnx + dist/data/<name>.json per replay, and the list the viewer loads (data/replays.json)."""
    import numpy as np
    import onnxruntime as ort

    (dist / "data").mkdir(parents=True, exist_ok=True)
    (dist / "policies").mkdir(exist_ok=True)
    index = []
    for rp in site["replays"]:
        rec = json.loads((ROOT / rp["recording"]).read_text(encoding="utf-8"))
        char = (
            json.loads((ROOT / "data" / "characters" / f"{rp['character']}.json").read_text(encoding="utf-8"))
            if "character" in rp
            else None
        )
        brain_dir = ROOT / "unite" / "brains" / rp["brain"]
        onnx = brain_dir / "policy.onnx"
        sidecar_path = brain_dir / "policy.json"
        sidecar = json.loads(sidecar_path.read_text(encoding="utf-8")) if sidecar_path.is_file() else {}
        frames = rec["frames"]
        obs = np.array([f["obs"] for f in frames], np.float32)
        act = np.array([f["action"] for f in frames], np.float32)
        sess = ort.InferenceSession(str(onnx), providers=["CPUExecutionProvider"])
        inp = sess.get_inputs()[0]
        if inp.shape[1] != obs.shape[1]:
            raise SystemExit(f"{rp['name']}: {onnx.name} takes {inp.shape[1]} obs, the recording has {obs.shape[1]}")
        out = np.concatenate([sess.run(None, {inp.name: o[None]})[0] for o in obs])
        diff = float(np.abs(out - act).max())
        if diff > MAX_POLICY_DIFF:
            raise SystemExit(f"{rp['name']}: {onnx.name} does not reproduce {rp['recording']} (max diff {diff:.2e})")
        if "segments" in rec and frames and "points" in frames[0]:
            segs = rec["segments"]
            pts = [f["points"] for f in frames]
        else:
            import mujoco

            m = mujoco.MjModel.from_xml_path(str(ROOT / rp["model"]))
            d = mujoco.MjData(m)
            root = m.body(char["rootBody"]).id
            bodies = [b for b in range(1, m.nbody) if m.body_rootid[b] == m.body_rootid[root]]
            # stick figure: each body to its parent, and each leaf body to its farthest geom (foot, hand, wheel)
            segs, tips = [], []
            for b in bodies:
                if b != root and m.body_parentid[b] in bodies:
                    segs.append([bodies.index(b), bodies.index(m.body_parentid[b])])
                geoms = [g for g in range(m.ngeom) if m.geom_bodyid[g] == b]
                if geoms and b not in m.body_parentid[bodies]:
                    far = max(geoms, key=lambda g: float(np.linalg.norm(m.geom_pos[g])))
                    tips.append(far)
                    segs.append([len(bodies) + len(tips) - 1, bodies.index(b)])
            pts = []
            for f in frames:
                q = np.asarray(f["qpos"], np.float64)
                if q.size != m.nq:
                    raise SystemExit(f"{rp['name']}: qpos has {q.size} values, {rp['model']} needs {m.nq}")
                d.qpos[:] = q
                mujoco.mj_kinematics(m, d)
                xyz = np.vstack([d.xpos[bodies], d.geom_xpos[tips]]) if tips else d.xpos[bodies]
                if not np.isfinite(xyz).all():
                    raise SystemExit(f"{rp['name']}: non-finite body positions")
                pts.append([round(float(v), 3) for v in xyz.ravel()])
        name = rp["name"]
        policy_file = f"{rp['brain']}.onnx"
        data = {
            "segments": segs,
            "frames": pts,
            "obs": [[round(float(v), 6) for v in o] for o in obs],
            "action": [[round(float(v), 6) for v in a] for a in act],
        }
        (dist / "data" / f"{name}.json").write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        shutil.copyfile(onnx, dist / "policies" / policy_file)
        if sidecar.get("tier") and sidecar.get("skill"):
            stage_label = f"{sidecar['tier']} / {sidecar['skill']} ({rp['brain']})"
        else:
            stage = next((s["stage"] for s in reversed(STAGES) if s["stage"] in rp["brain"]), None)
            stage_label = f"{stage} ({rp['brain']})" if stage else f"{rp['brain']} (no curriculum stage in its name)"
        index.append(
            {
                "name": name,
                "label": rp["label"],
                "racer": rp["racer"] if "racer" in rp else char["racerName"],
                "color": rp["color"] if "color" in rp else char["racerColor"],
                "policy": f"policies/{policy_file}",
                "brain": rp["brain"],
                "stage": stage_label,
                "command": rec.get("command"),
                "frameTime": float(rec["ctrl_dt"]),
                "frames": len(pts),
                "obsDim": int(obs.shape[1]),
                "actionDim": int(act.shape[1]),
                "pyMaxDiff": diff,
            }
        )
    (dist / "data" / "replays.json").write_text(json.dumps(index, indent=1) + "\n", encoding="utf-8")
    return index


STAGES = json.loads((ROOT / "data" / "reward_config.json").read_text(encoding="utf-8"))["curriculum"]


def _is_visual_mesh_geom(el: ET.Element) -> bool:
    if el.tag != "geom":
        return False
    cls = el.attrib.get("class", "")
    return el.attrib.get("type") == "mesh" or "mesh" in el.attrib or cls == "visual" or cls.endswith("_visual")


def _rename_classes(el: ET.Element, class_map: dict[str, str]) -> None:
    if "class" in el.attrib and el.attrib["class"] in class_map:
        el.attrib["class"] = class_map[el.attrib["class"]]
    if "childclass" in el.attrib and el.attrib["childclass"] in class_map:
        el.attrib["childclass"] = class_map[el.attrib["childclass"]]
    for child in el:
        _rename_classes(child, class_map)


def _prefix_element(el: ET.Element, token: str = "__P__") -> None:
    for attr in ("name", "joint", "body1", "body2", "site"):
        if attr in el.attrib and el.attrib[attr]:
            el.attrib[attr] = token + el.attrib[attr]
    for child in el:
        _prefix_element(child, token)


def build_web_model_template(creature_id: str, dist: Path) -> dict:
    """Strip visual meshes from a UNITE creature.xml into a lightweight, physics-faithful browser MJCF template."""
    src_xml = ROOT / "unite" / "models" / creature_id / "creature.xml"
    c = json.loads((ROOT / "unite" / "models" / creature_id / "contract.json").read_text(encoding="utf-8"))
    tree_root = ET.parse(src_xml).getroot()
    wrap_cls = f"web_{creature_id}"
    class_map: dict[str, str] = {}
    for d in tree_root.iter("default"):
        if "class" in d.attrib:
            old = d.attrib["class"]
            class_map[old] = f"{wrap_cls}_{old}"

    # Merge top-level <default> blocks under one namespaced wrapper so mixed creatures never collide.
    wrapper_def = ET.Element("default", {"class": wrap_cls})
    for top_def in tree_root.findall("default"):
        for child in list(top_def):
            if child.tag == "default" and "class" in child.attrib:
                _rename_classes(child, class_map)
                wrapper_def.append(child)
            else:
                wrapper_def.append(child)

    worldbody = tree_root.find("worldbody")
    if worldbody is None:
        raise SystemExit(f"{src_xml}: missing <worldbody>")
    root_body_name = c["morphology"]["root_body"]
    root_body = next((b for b in worldbody.findall("body") if b.attrib.get("name") == root_body_name), None)
    if root_body is None:
        raise SystemExit(f"{src_xml}: missing root body {root_body_name!r}")

    # Collect articulated body-to-parent segments before prefixing.
    segments: list[list[str]] = []

    def _walk_body(b: ET.Element, parent_name: str | None) -> None:
        bname = b.attrib.get("name", "")
        if parent_name and bname:
            segments.append([bname, parent_name])
        for child in list(b):
            if _is_visual_mesh_geom(child):
                b.remove(child)
            elif child.tag == "body":
                _walk_body(child, bname)

    _walk_body(root_body, None)
    _rename_classes(root_body, class_map)
    if "childclass" not in root_body.attrib:
        root_body.attrib["childclass"] = wrap_cls
    # Ensure free root joint has a predictable class-free state and explicit prefix.
    _prefix_element(root_body, "__P__")

    actuator_el = tree_root.find("actuator")
    actuator_lines: list[str] = []
    if actuator_el is not None:
        for child in list(actuator_el):
            _rename_classes(child, class_map)
            _prefix_element(child, "__P__")
            actuator_lines.append(ET.tostring(child, encoding="unicode"))

    contact_el = tree_root.find("contact")
    contact_lines: list[str] = []
    if contact_el is not None:
        for child in list(contact_el):
            _prefix_element(child, "__P__")
            contact_lines.append(ET.tostring(child, encoding="unicode"))

    default_xml = ET.tostring(wrapper_def, encoding="unicode")
    body_xml = ET.tostring(root_body, encoding="unicode")
    actuator_xml = "\n".join(actuator_lines)
    contact_xml = "\n".join(contact_lines)

    # Save standalone inspectable model XML for dist/models/<creature>.xml.
    standalone = (
        f'<mujoco model="{creature_id}_web">\n'
        '  <compiler angle="radian" autolimits="true"/>\n'
        '  <option timestep="0.004" integrator="implicitfast" solver="Newton" iterations="10" ls_iterations="20" impratio="1.0" gravity="0 0 -9.81"/>\n'
        f"  <default>\n    {default_xml}\n  </default>\n"
        "  <worldbody>\n"
        '    <geom name="floor" type="plane" size="0 0 0.01" friction="1.0 0.005 0.0001"/>\n'
        f"    {body_xml.replace('__P__', '')}\n"
        "  </worldbody>\n"
        + (f"  <contact>\n    {contact_xml.replace('__P__', '')}\n  </contact>\n" if contact_xml else "")
        + f"  <actuator>\n    {actuator_xml.replace('__P__', '')}\n  </actuator>\n"
        "</mujoco>\n"
    )
    models_dir = dist / "models"
    models_dir.mkdir(parents=True, exist_ok=True)
    (models_dir / f"{creature_id}.xml").write_text(standalone, encoding="utf-8", newline="\n")

    card_path = ROOT / "data" / "characters" / f"{creature_id}.json"
    card = json.loads(card_path.read_text(encoding="utf-8")) if card_path.is_file() else {}
    home_h = float(card.get("homeHeight", float((root_body.attrib.get("pos", "0 0 0.3").split())[2])))

    return {
        "creature": creature_id,
        "rootBody": root_body_name,
        "homeHeight": home_h,
        "cruise": float(card.get("cruise", 1.0 if creature_id == "go2" else 0.75)),
        "maxYawRate": float(card.get("maxYawRate", 1.2 if creature_id == "go2" else 0.6)),
        "width": float(card.get("width", 0.35 if creature_id == "go2" else 0.55)),
        "defaultXml": default_xml,
        "bodyXml": body_xml,
        "actuatorXml": actuator_xml,
        "contactXml": contact_xml,
        "segments": segments,
    }


def _contract_js_module(contracts: dict[str, dict], slot_colors: list[list[float]]) -> str:
    payload = json.dumps(contracts, separators=(",", ":"))
    colors = json.dumps(slot_colors)
    return (
        "// AUTO-GENERATED by web/build.py from unite/models/*/contract.json. Do not hand-edit.\n"
        'export const MUJOCO_VERSION = "4.1.0";\n'
        f"export const SLOT_COLORS = {colors};\n"
        f"export const CONTRACTS = {payload};\n"
        "\n"
        "export function projectedGravity(q) {\n"
        "  const w = q[0], x = q[1], y = q[2], z = q[3];\n"
        "  const n = w * w + x * x + y * y + z * z;\n"
        "  if (n < 1e-12) return [0, 0, -1];\n"
        "  const s = 2.0 / n;\n"
        "  return [\n"
        "    -(s * (x * z - y * w)),\n"
        "    -(s * (y * z + x * w)),\n"
        "    -(1.0 - s * (x * x + y * y)),\n"
        "  ];\n"
        "}\n"
        "\n"
        "export function buildRoleObs(contract, state, prevAction, cmd, t, gaitPeriodS = 0.8) {\n"
        "  const roles = contract.roles.canonical_order;\n"
        "  const mask = contract.roles.mask;\n"
        "  const slots = new Map(contract.observation.slots.map((s) => [s.name, s]));\n"
        "  const obs = new Float32Array(contract.observation.n_obs);\n"
        "  const jointByRole = new Map();\n"
        "  contract.morphology.joints.forEach((j, idx) => {\n"
        "    if (j.role) jointByRole.set(j.role, { idx, def: Number(j.default || 0) });\n"
        "  });\n"
        "  const sPos = slots.get('joint_pos_rel');\n"
        "  const sVel = slots.get('joint_vel');\n"
        "  const sPrev = slots.get('prev_action');\n"
        "  for (let i = 0; i < roles.length; i++) {\n"
        "    if (!mask[i]) continue;\n"
        "    const meta = jointByRole.get(roles[i]);\n"
        "    if (!meta) continue;\n"
        "    obs[sPos.start + i] = (state.q[meta.idx] - meta.def) * sPos.scale;\n"
        "    obs[sVel.start + i] = state.dq[meta.idx] * sVel.scale;\n"
        "    if (prevAction && i < prevAction.length) obs[sPrev.start + i] = prevAction[i] * sPrev.scale;\n"
        "  }\n"
        "  const sAng = slots.get('base_ang_vel');\n"
        "  for (let k = 0; k < 3; k++) obs[sAng.start + k] = state.gyro[k] * sAng.scale;\n"
        "  const g = projectedGravity(state.imuQuat);\n"
        "  const sGrav = slots.get('projected_gravity');\n"
        "  for (let k = 0; k < 3; k++) obs[sGrav.start + k] = g[k] * sGrav.scale;\n"
        "  const c0 = cmd ? cmd[0] : 0, c1 = cmd ? cmd[1] : 0, c2 = cmd ? cmd[2] : 0;\n"
        "  const sCmd = slots.get('velocity_commands');\n"
        "  obs[sCmd.start] = c0 * sCmd.scale;\n"
        "  obs[sCmd.start + 1] = c1 * sCmd.scale;\n"
        "  obs[sCmd.start + 2] = c2 * sCmd.scale;\n"
        "  const sGait = slots.get('gait_phase');\n"
        "  if (Math.hypot(c0, c1, c2) >= 0.1) {\n"
        "    const phase = ((t / gaitPeriodS) % 1 + 1) % 1;\n"
        "    obs[sGait.start] = Math.sin(2 * Math.PI * phase) * sGait.scale;\n"
        "    obs[sGait.start + 1] = Math.cos(2 * Math.PI * phase) * sGait.scale;\n"
        "  }\n"
        "  const sMask = slots.get('role_mask');\n"
        "  for (let i = 0; i < roles.length; i++) obs[sMask.start + i] = mask[i] * sMask.scale;\n"
        "  const sDesc = slots.get('morphology_desc');\n"
        "  const desc = contract.roles.morphology_desc;\n"
        "  for (let i = 0; i < desc.length; i++) obs[sDesc.start + i] = desc[i] * sDesc.scale;\n"
        "  return obs;\n"
        "}\n"
        "\n"
        "export function mapRoleAction(contract, rawAction) {\n"
        "  const roles = contract.roles.canonical_order;\n"
        "  const mask = contract.roles.mask;\n"
        "  const factor = Number(contract.action.soft_limit_factor ?? 0.9);\n"
        "  const joints = contract.morphology.joints;\n"
        "  const targets = new Float32Array(joints.length);\n"
        "  const roleIdx = new Map(roles.map((r, i) => [r, i]));\n"
        "  for (let j = 0; j < joints.length; j++) {\n"
        "    const jm = joints[j];\n"
        "    const def = Number(jm.default || 0);\n"
        "    const lo0 = Number(jm.range[0]), hi0 = Number(jm.range[1]);\n"
        "    const pad = (1 - factor) * 0.5 * (hi0 - lo0);\n"
        "    const lo = lo0 + pad, hi = hi0 - pad;\n"
        "    const ri = roleIdx.get(jm.role);\n"
        "    if (ri === undefined || !mask[ri]) {\n"
        "      targets[j] = def;\n"
        "      continue;\n"
        "    }\n"
        "    const a = Number.isFinite(rawAction[ri]) ? Math.max(-5, Math.min(5, rawAction[ri])) : 0;\n"
        "    targets[j] = Math.max(lo, Math.min(hi, def + a * Number(jm.action_scale || 0)));\n"
        "  }\n"
        "  return targets;\n"
        "}\n"
    )


def build_roster_and_contracts(dist: Path, version: str, commit: str) -> list[str]:
    """Emit dist/data/roster.gen.json, dist/contract.gen.js, dist/models/*.xml, and verified ONNX packages."""
    import mujoco
    import numpy as np
    from build_track_model import rails as track_rails
    from racelib.roster import SLOT_COLORS, discover_roster
    from racelib.track import Track

    (dist / "data").mkdir(parents=True, exist_ok=True)
    (dist / "policies").mkdir(parents=True, exist_ok=True)

    roster = discover_roster(ROOT)
    copied_urls: list[str] = []
    packages: list[dict] = []
    for pkg in roster:
        policy_rel = f"policies/{pkg.name}.onnx"
        if pkg.onnx_path.is_file():
            shutil.copyfile(pkg.onnx_path, dist / policy_rel)
            copied_urls.append(policy_rel)
        vx_max, wz_max = None, None
        tcard = pkg.onnx_path.parent / "policy.training.json"
        if tcard.is_file():
            try:
                ranges = json.loads(tcard.read_text(encoding="utf-8")).get("skill", {}).get("command_ranges", {})
                vx = ranges.get("vx")
                wz = ranges.get("wz")
                if isinstance(vx, list) and len(vx) >= 2:
                    vx_max = float(vx[1])
                if isinstance(wz, list) and len(wz) >= 2:
                    wz_max = float(wz[1])
            except (OSError, ValueError, TypeError, json.JSONDecodeError):
                pass
        packages.append(
            {
                "name": pkg.name,
                "creature": pkg.creature,
                "skill": pkg.skill,
                "role": pkg.role,
                "eligibleForRace": pkg.eligible_for_race,
                "reason": pkg.reason,
                "policyUrl": f"/{policy_rel}",
                "nObs": pkg.n_obs,
                "nAction": pkg.n_action,
                "policySha256": pkg.policy_sha256,
                "getupBrain": pkg.getup_brain,
                "vxMax": vx_max,
                "wzMax": wz_max,
            }
        )

    contracts = {
        cid: json.loads((ROOT / "unite" / "models" / cid / "contract.json").read_text(encoding="utf-8"))
        for cid in WEB_CREATURES
    }
    models = {cid: build_web_model_template(cid, dist) for cid in WEB_CREATURES}

    # Build-time validation: compile and step all deployed WEB_CREATURES together.
    smoke_defaults = "\n    ".join(models[cid]["defaultXml"] for cid in WEB_CREATURES)
    smoke_bodies = "\n    ".join(
        models[cid]["bodyXml"].replace("__P__", f"c{idx}_") for idx, cid in enumerate(WEB_CREATURES)
    )
    smoke_contacts = "\n    ".join(
        models[cid]["contactXml"].replace("__P__", f"c{idx}_")
        for idx, cid in enumerate(WEB_CREATURES)
        if models[cid]["contactXml"]
    )
    smoke_actuators = "\n    ".join(
        models[cid]["actuatorXml"].replace("__P__", f"c{idx}_") for idx, cid in enumerate(WEB_CREATURES)
    )
    test_xml = (
        '<mujoco model="web_smoke">\n'
        '  <compiler angle="radian" autolimits="true"/>\n'
        '  <option timestep="0.004" integrator="implicitfast" solver="Newton" iterations="10" ls_iterations="20" impratio="1.0" gravity="0 0 -9.81"/>\n'
        f"  <default>\n    {smoke_defaults}\n  </default>\n"
        "  <worldbody>\n"
        '    <geom name="floor" type="plane" size="0 0 0.01" friction="1.0 0.005 0.0001"/>\n'
        f"    {smoke_bodies}\n"
        "  </worldbody>\n"
        + (f"  <contact>\n    {smoke_contacts}\n  </contact>\n" if smoke_contacts else "")
        + f"  <actuator>\n    {smoke_actuators}\n  </actuator>\n"
        "</mujoco>\n"
    )
    m_test = mujoco.MjModel.from_xml_string(test_xml)
    d_test = mujoco.MjData(m_test)
    mujoco.mj_resetData(m_test, d_test)
    for _ in range(5):
        mujoco.mj_step(m_test, d_test)
    if not (np.isfinite(d_test.qpos).all() and np.isfinite(d_test.qvel).all()):
        raise SystemExit("web model template validation produced non-finite state")

    tracks = []
    for tid in WEB_TRACKS:
        tr = Track.load(tid)
        tracks.append(
            {
                "id": tr.id,
                "displayName": tr.name,
                "terrain": tr.terrain,
                "closed": tr.closed,
                "defaultLaps": tr.default_laps,
                "halfWidth": tr.half_width,
                "gridSlots": tr.grid_slots,
                "laneSpacing": tr.lane_spacing,
                "checkpointSpacing": tr.checkpoint_spacing,
                "lookAhead": tr.look_ahead,
                "length": tr.length,
                "centerline": tr.data["centerline"],
                "rails": [
                    {"name": name, "x": x, "y": y, "half": half, "yaw": yaw}
                    for name, x, y, half, yaw in track_rails(tr)
                ],
            }
        )

    slot_colors = [list(c) for c in SLOT_COLORS]
    (dist / "contract.gen.js").write_text(_contract_js_module(contracts, slot_colors), encoding="utf-8", newline="\n")
    roster_doc = {
        "version": version,
        "commit": commit,
        "slotColors": slot_colors,
        "packages": packages,
        "tracks": tracks,
        "models": models,
    }
    (dist / "data" / "roster.gen.json").write_text(json.dumps(roster_doc, indent=1) + "\n", encoding="utf-8")
    return copied_urls + [f"models/{cid}.xml" for cid in WEB_CREATURES]


def build(dist: Path) -> str:
    site = json.loads((WEB / "site.json").read_text(encoding="utf-8"))
    version, commit = version_stamp()
    if dist.exists():
        shutil.rmtree(dist)
    (dist / "screenshots").mkdir(parents=True)
    shots = []
    for s in site["screenshots"]:
        src = ROOT / s["src"]
        if not src.is_file():
            raise SystemExit(f"site.json: screenshot {s['src']} does not exist")
        dst = dist / "screenshots" / src.name
        shutil.copyfile(src, dst)
        w, h = png_size(src)
        shots.append({"url": f"screenshots/{src.name}", "caption": s["caption"], "width": w, "height": h})
    for name in STATIC:
        shutil.copyfile(WEB / name, dist / name)
    replays = build_replays(site, dist)
    web_assets = build_roster_and_contracts(dist, version, commit)
    # Share headless Blender 5.3 stadium GLBs with the web bundle (Phase 1 stadium parity).
    stadium_src = ROOT / "Content" / "Art" / "Exports" / "Stadium"
    if stadium_src.is_dir():
        stadium_dst = dist / "stadium"
        stadium_dst.mkdir(parents=True, exist_ok=True)
        for glb in sorted(stadium_src.glob("*.glb")):
            shutil.copyfile(glb, stadium_dst / glb.name)
            web_assets.append(f"stadium/{glb.name}")
    # X-Commit on every response: the workflow (and anyone) can confirm which commit is live.
    swa = json.loads((WEB / "staticwebapp.config.json").read_text(encoding="utf-8"))
    swa.setdefault("globalHeaders", {})["x-commit"] = commit or "unknown"
    (dist / "staticwebapp.config.json").write_text(json.dumps(swa, indent=1) + "\n", encoding="utf-8")
    for name in site.get("extra_files", []):
        shutil.copyfile(ROOT / name, dist / Path(name).name)
    subs = {
        "%%TITLE%%": html.escape(site["title"]),
        "%%TAGLINE%%": html.escape(site["tagline"]),
        "%%REPO%%": html.escape(site["repo"]),
        "%%VERSION%%": version,
        "%%COMMIT%%": commit,
        "%%CONTENT%%": render_content(site, shots),
    }
    for page in ("index.html", "diag.html", "viewer.html"):
        text = (WEB / page).read_text(encoding="utf-8")
        for k, v in subs.items():
            text = text.replace(k, v)
        if "%%" in text:
            raise SystemExit(f"{page}: unreplaced placeholder")
        (dist / page).write_text(text, encoding="utf-8", newline="\n")
    (dist / "version.json").write_text(json.dumps({"version": version, "commit": commit}) + "\n", encoding="utf-8")
    spec = json.loads((WEB / "diag_checks.json").read_text(encoding="utf-8"))
    policy_urls = sorted({r["policy"] for r in replays} | {f"data/{r['name']}.json" for r in replays} | set(web_assets))
    checks = expand_checks(spec, dist, [s["url"] for s in shots], policy_urls + ["data/replays.json"])
    (dist / "diag_checks.json").write_text(json.dumps(checks, indent=1) + "\n", encoding="utf-8")
    return version


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="build into a temp dir and validate; write nothing")
    a = ap.parse_args()
    if a.check:
        with tempfile.TemporaryDirectory() as tmp:
            v = build(Path(tmp) / "dist")
        print(f"web build OK ({v})")
    else:
        v = build(WEB / "dist")
        print(f"built web/dist ({v})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
