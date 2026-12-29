"""web/build.py builds the showcase (into a temp dir) and every /diag check points at a file it built."""

import importlib.util
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def test_web_build_check():
    p = subprocess.run(
        [sys.executable, "web/build.py", "--check"], cwd=ROOT, capture_output=True, text=True, timeout=120, check=False
    )
    assert p.returncode == 0, p.stdout + p.stderr
    assert "web build OK (v" in p.stdout


def test_web_build_x_commit_off_and_phone_stamp(tmp_path):
    """Every response carries X-Commit = HEAD; switched-off services show a neutral "Off"; phones get the stamp after
    the content (static footer)."""
    spec = importlib.util.spec_from_file_location("web_build", ROOT / "web" / "build.py")
    web_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(web_build)
    dist = tmp_path / "dist"
    web_build.build(dist)
    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    swa = json.loads((dist / "staticwebapp.config.json").read_text(encoding="utf-8"))
    assert swa["globalHeaders"]["x-commit"] == head.strip()
    js = (dist / "diag.js").read_text(encoding="utf-8")
    assert 'show(li, "Off", null' in js and "Not used" not in js
    css = (dist / "style.css").read_text(encoding="utf-8")
    assert "@media (max-width: 600px)" in css and ".foot { position: static; }" in css


def test_viewer_ships_brains_and_recordings(tmp_path):
    """/viewer: every replay ships its ONNX brain and the recorded obs/action it is checked against (the build already
    ran the brain with onnxruntime on CPU: pyMaxDiff), the page imports the onnxruntime-web build /diag probes, every page
    has the icon (no console 404) and the commit stamp /diag compares, and the title is shown once (top bar only)."""
    spec = importlib.util.spec_from_file_location("web_build", ROOT / "web" / "build.py")
    web_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(web_build)
    dist = tmp_path / "dist"
    web_build.build(dist)
    replays = json.loads((dist / "data" / "replays.json").read_text(encoding="utf-8"))
    assert {r["brain"] for r in replays} >= {
        "go2_walk_v2",
        "r1_stand_v5_portable",
        "r1_walk_v12_portable",
        "audience_worm3_crawl_patrol_v1",
    }
    for r in replays:
        assert (dist / r["policy"]).is_file()
        data = json.loads((dist / "data" / f"{r['name']}.json").read_text(encoding="utf-8"))
        assert len(data["obs"]) == len(data["action"]) == len(data["frames"]) == r["frames"] > 0
        assert len(data["obs"][0]) == r["obsDim"] and len(data["action"][0]) == r["actionDim"]
        assert r["pyMaxDiff"] < web_build.MAX_POLICY_DIFF
    assert web_build.ORT_URL in (dist / "viewer.js").read_text(encoding="utf-8")
    checks = json.loads((dist / "diag_checks.json").read_text(encoding="utf-8"))["checks"]
    assert any(c["kind"] == "inference" and c["url"] == web_build.ORT_URL for c in checks)
    assert (dist / "favicon.svg").is_file()
    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    for page in ("index.html", "diag.html", "viewer.html"):
        text = (dist / page).read_text(encoding="utf-8")
        assert 'rel="icon" href="/favicon.svg"' in text, page
    assert f'name="po-commit" content="{head.strip()}"' in (dist / "diag.html").read_text(encoding="utf-8")
    index = (dist / "index.html").read_text(encoding="utf-8")
    body = index.split("<body>", 1)[1]
    assert "<h1>PoRace</h1>" not in body and body.count(">PoRace<") == 1


def test_web_race_assets_and_mujoco_xml_compile(tmp_path):
    """Slice U5: web/build.py emits live race assets, roster classifications, contract.gen.js, and valid MJCF XML."""
    import shutil

    import mujoco
    import numpy as np

    spec = importlib.util.spec_from_file_location("web_build", ROOT / "web" / "build.py")
    web_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(web_build)
    dist = tmp_path / "dist"
    web_build.build(dist)

    for rel in (
        "app.js",
        "sim_core.js",
        "sim_worker.js",
        "contract.gen.js",
        "data/roster.gen.json",
        "models/go2.xml",
        "models/unitree_r1_a5.xml",
        "models/audience_worm3.xml",
        "models/racing_cheetah.xml",
        "models/racing_greyhound.xml",
        "models/robot_ostrich_racer.xml",
        "models/armored_racing_crab.xml",
        "models/racing_beetle_bot.xml",
    ):
        assert (dist / rel).is_file(), f"missing {rel} in web dist"

    roster = json.loads((dist / "data" / "roster.gen.json").read_text(encoding="utf-8"))
    by_name = {p["name"]: p for p in roster["packages"]}
    assert by_name["go2_walk_v2"]["eligibleForRace"] is True
    assert by_name["go2_trotting_pace_v1"]["eligibleForRace"] is True
    assert by_name["r1_walk_v12_portable"]["eligibleForRace"] is True
    assert by_name["unitree_r1_a5_walk_slow_v1"]["eligibleForRace"] is True
    assert by_name["racing_cheetah_race_sprint_v1"]["eligibleForRace"] is True
    assert by_name["racing_greyhound_race_sprint_v1"]["eligibleForRace"] is True
    assert by_name["robot_ostrich_racer_track_sprint_v1"]["eligibleForRace"] is True
    assert by_name["armored_racing_crab_track_sprint_v1"]["eligibleForRace"] is True
    assert by_name["racing_beetle_bot_track_sprint_v1"]["eligibleForRace"] is True
    assert by_name["audience_worm3_crawl_patrol_v1"]["role"] == "spectator"
    assert by_name["r1_stand_v5_portable"]["eligibleForRace"] is False

    node = shutil.which("node")
    assert node, "Node.js is needed for web/race.test.mjs"
    res = subprocess.run(
        [node, "--test", "--test-reporter=tap", str(ROOT / "web" / "race.test.mjs")],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert res.returncode == 0, res.stdout[-2000:] + res.stderr[-2000:]
    assert "# fail 0" in res.stdout

    # Compose an 8-slot mixed race + 2 sideline worms via sim_core.js and compile/step it in MuJoCo 4.1.0.
    script = (
        f"import fs from 'node:fs';"
        f"import {{ quickStartLineup, composeRaceXml }} from 'file:///{(ROOT / 'web' / 'sim_core.js').as_posix()}';"
        f"const r = JSON.parse(fs.readFileSync('{(dist / 'data' / 'roster.gen.json').as_posix()}', 'utf-8'));"
        f"const slots = quickStartLineup(r.packages, 8);"
        f"process.stdout.write(composeRaceXml(r.tracks[0], slots, r.models, {{ includeAudience: true }}));"
    )
    gen = subprocess.run([node, "--input-type=module", "-e", script], capture_output=True, text=True, check=True)
    m = mujoco.MjModel.from_xml_string(gen.stdout)
    d = mujoco.MjData(m)
    mujoco.mj_resetData(m, d)
    for _ in range(25):
        mujoco.mj_step(m, d)
    assert np.isfinite(d.qpos).all() and np.isfinite(d.qvel).all()
