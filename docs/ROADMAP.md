# PoRaceUnreal — Roadmap

Updated: 2026-12-27. Requirements: [`docs/PRD.md`](PRD.md). Technical spec: [`docs/spec.md`](spec.md). Active plan: [`docs/tasks/plan.md`](tasks/plan.md).

---

## 1. Current Verified Baseline (UNITE v4 Only)

Every non-UNITE model, card, asset, and legacy script (`g1`, `grandma`, `matt`, `stroller`, legacy `data/assets/go2/`, `data/models/unity_flat/`) has been removed. `tests/test_models.py::test_only_unite_trained_models_present` enforces this invariant.

| Creature | Contract | Deployed Model Copy | Verified UNITE v4 Brains | Roster Role Today |
|---|---|---|---|---|
| `go2` | v4 (`67 -> 12`, 4 ms × 5 = 50 Hz) | `unite/models/go2/` | `go2_walk_v1` (portable, ready) | **Eligible Racer** (needs `go2_getup` for stand-up) |
| `unitree_r1_a5` | v4 (`131 -> 28`, 5 ms × 4 = 50 Hz, hardware) | `unite/models/unitree_r1_a5/` (40 files, deployed) | `r1_walk_v12_portable`, `unitree_r1_a5_walk_slow_v1`, `r1_stand_v5_portable` (portable, ready) | **Eligible Racer** (Python/Web/`RacerHumanoid.{h,cpp}`); `r1_getup` pending |
| `audience_worm3` | v4 (`67 -> 12`, 5 ms × 4 = 50 Hz) | `unite/models/audience_worm3/` | `audience_worm3_crawl_patrol_v1` (portable, ready) | **Sideline Spectator** (excluded from racing slots) |

**Verified checks passing today:**
- `adopt_creature.py --check --out-dir Source\PoRaceUnreal\Unite` -> PASS (`contracts.lock.json`, `unitree_r1_a5.gen.h`, `go2.gen.h`)
- `check_training.py world world.json` -> `WORLD INSIDE ENVELOPE`
- `uv run python tools/racesim/contract.py --check` -> PASS
- `uv run pytest` (targeted UNITE suite) -> 38/38 PASS
- `uv run python web/build.py --check` -> PASS

---

## 2. External UNITE Dependencies (`PoPunkouterSoftware/unite`)

Per owner rule (2026-12-03) and UNITE `RULES.md` C4/R25–R27/R52, **no training happens inside `PoRaceUnreal`**. The items below must be completed in `PoPunkouterSoftware/unite` and delivered via Step 6 ("Export to repo"):

1. **Train & publish UNITE v4 stand-up / recovery (`getup`) brains**
   - `go2_getup` (`go2`, `67 -> 12`, `scope: "portable"`, `ready: true`)
   - `r1_getup` (`unitree_r1_a5`, `131 -> 28`, `scope: "portable"`, `ready: true`)
   - Must follow `training-envelope.json` v6:
     - 10–30 s episodes, timeout truncation, fall rule (`height < 0.55 * home` or `|g_z| < 0.3`), standard reset noise, 4–10 s command resampling.
     - Log all 10 core reward terms (`r_<term>`) with fixed signs; prefix recovery task extras as `task_*`.
     - Verify every `.onnx` export with:
       ```powershell
       python tools/verify_policy.py <onnx> --creature <id> --check --write --require-card
       ```
     - For `unitree_r1_a5`, physical robot deployment still requires the separate `R43` deploy gate (`calibrate_sim.py`, `sim_real_diff` < 5°, staged bring-up) in `PoRobotTrain`.
2. **Deploy `unite/models/unitree_r1_a5/` into `PoRaceUnreal`**
   - Run Step 6 `Export to repo` or `python tools/brains.py deploy-model unitree_r1_a5 --repo PoRaceUnreal` so `unitree_r1_a5` runs from a self-contained deployed copy (R26/R27).
3. **Optional future racers**
   - Any additional bipedal/quadruped racer trained and published as UNITE v4 portable locomotion (+ optional `getup`) will automatically appear in `PoRaceUnreal`'s 8-slot roster once deployed via Step 6 (after Slice U1).

---

## 3. Delivery Milestones (Slices U1–U7)

| Milestone | Scope | Exit Gate |
|---|---|---|
| **U1 — Dynamic Roster** | Auto-discover UNITE v4 packages (`racer`, `getup`, `spectator`, `other`); 8-slot distinct-first Quick Start helper | ✅ `tests/test_roster.py` green |
| **U2 — 8-Player Grid & Recovery Hook** | Staggered 8-slot grid (`slot0_`..`slot7_`), duplicate support, color-blind-safe palette, `Running <-> Recovering` brain hook (5 s reset fallback), 8-row standings | ✅ 8-slot mixed `planar_sprint` & `flat_oval` + flip test green |
| **U3 — Unreal 8-Slot Menu & HUD** | Easy 8-slot Main Menu + map picker + Quick Start + live 1st–8th standings + 8-place results (landscape & portrait) | ✅ Implemented; `-RaceUiTest` visual run in U7 |
| **U4 — Unreal 30 s Attract Mode** | 30 s menu idle -> Quick Start 8-player race loop -> input returns to menu | ✅ Implemented; `PoRace.Showcase.AttractMode` run in U7 |
| **U5 — Landscape Web Parity** | Static **MuJoCo WASM + `onnxruntime-web`** 8-player app matching mobile menu, Quick Start, live race, results, and 30 s attract mode | ✅ CI run `52179667545` green (deployed) |
| **U6 — `getup` Brains & R1 Live** | Integrate Step 6 `go2_getup`, `r1_getup`, and `unite/models/unitree_r1_a5/` + `RacerHumanoid.{h,cpp}` (R29–R34) | Ready for `getup` training (`tools/racesim/check_getup.py` `>= 9/10` gate ready) |
| **U7 — UE 5.8 Cook & Android Verify** | Rebuild UE 5.8 cooked levels/assets on workstation, run full parity/UI/Android checks | `scripts/verify_all.ps1 -Unreal` green; Android portrait verified |

### Slice U6 Deployment & Verification Runbook

Once `go2_getup` and `r1_getup` are trained in `PoPunkouterSoftware/unite` (using the committed `getup` skill & fallen-pose reset curriculum in `65c4365f`):

```powershell
# 0a. Optional fast CPU/GPU dry-run before launching full training
uv run --project unite/tools python unite/tools/unite_train.py --creature go2 --skill getup --smoke --out runs/go2_getup_smoke
uv run --project unite/tools python unite/tools/unite_train.py --creature unitree_r1_a5 --skill getup --smoke --out runs/r1_getup_smoke

# 0b. Train portable getup brains in PoPunkouterSoftware (GPU warp or CPU --backend cpu)
uv run --project unite/tools python unite/tools/unite_train.py --creature go2 --skill getup --backend warp --out runs/go2_getup_v1
uv run --project unite/tools python unite/tools/unite_train.py --creature unitree_r1_a5 --skill getup --backend warp --out runs/r1_getup_v1

# 1. Verify each exported ONNX + card in PoPunkouterSoftware
python unite/tools/verify_policy.py <go2_getup.onnx> --creature go2 --check --write --require-card
python unite/tools/verify_policy.py <r1_getup.onnx> --creature unitree_r1_a5 --check --write --require-card

# 2. Publish to the shared UNITE brain store and fetch into PoRaceUnreal
python unite/tools/brains.py publish <go2_getup_dir>
python unite/tools/brains.py publish <r1_getup_dir>
python ..\PoPunkouterSoftware\unite\tools\brains.py fetch go2_getup_v1 --out unite/brains
python ..\PoPunkouterSoftware\unite\tools\brains.py fetch r1_getup_v1 --out unite/brains

# 3. Rebuild tracks & web bundle (roster.py auto-pairs getup brains per creature)
uv run python tools/racesim/build_track_model.py planar_sprint
uv run python tools/racesim/build_track_model.py flat_oval
uv run python web/build.py

# 4. Run >= 9/10 forced-flip stand-up recovery gate + test suite
uv run python tools/racesim/check_getup.py --creature go2 --loco go2_walk_v1 --getup go2_getup_v1 --trials 10
uv run python tools/racesim/check_getup.py --creature unitree_r1_a5 --loco r1_walk_v12_portable --getup r1_getup_v1 --trials 10
uv run pytest tests/test_roster.py tests/test_models.py tests/test_race.py tests/test_web_build.py
```

---

## 4. Deferred / Post-MVP Backlog

Items explicitly excluded from the current 8-player MVP (`docs/PRD.md` §5):
- **Additional track types:** Banked Oval (`banked_oval`) and Steeplechase (`steeplechase`) once deployed UNITE v4 brains are certified for slopes/obstacles.
- **Competition modes:** 16-slot knockout tournament brackets, multi-race seasons, persistent Elo ratings, track records/ghosts.
- **Broadcast polish:** Commentary captions, picture-in-picture battles, slow-motion instant replays, voiced commentary, Lumen/Niagara/MetaSounds showcase pass.
- **Environmental modifiers:** Real-world weather feeds (friction/wind within the UNITE real-Earth envelope).
- **Never planned (out of scope):** Player steering, audience interference/shoves/drops, training inside `PoRaceUnreal`.
