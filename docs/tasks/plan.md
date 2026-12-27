# PoRaceUnreal — Vertical-Slice Plan (UNITE v4, 8-Player Parity)

Status: Proposed for Approval, 2026-12-27. Requirements: [`docs/PRD.md`](../PRD.md). Technical design: [`docs/spec.md`](../spec.md). Checklist: [`docs/tasks/todo.md`](todo.md).

> **Archive note:** Legacy Slices 0–5 (2026-11-10, pre-UNITE-only cleanup) are archived in `docs/20261110/` (`slice1.md`–`slice5.md`, `stroller.md`). Slices U1–U7 below replace the remaining pre-UNITE plan to deliver the approved 8-player UNITE v4 PRD across **portrait mobile (UE 5.8)** and **landscape web (MuJoCo WASM + onnxruntime-web)**.

---

## Slice U1 — Dynamic UNITE Roster Discovery & Multi-Creature Runtime

**Goal:** Automatically discover every deployed UNITE v4 package in `unite/brains/` and `unite/models/`, classify skills (`racer`, `getup`, `spectator`, `other`), verify hashes, and expose a single Quick Start lineup builder shared across Python, Unreal C++, and Web.

- **Acceptance Criteria:**
  - Dropping a valid UNITE v4 locomotion package (plus its `unite/models/<id>/`) makes it eligible for racing with zero hardcoded creature edits.
  - Sideline packages (`audience_worm3_crawl_patrol_v1`) are classified as `spectator` and excluded from racing slots.
  - Corrupted/tampered sidecars, wrong `contract_version`, or `ready != true` packages are rejected with a clear status reason.
  - Quick Start helper fills all 8 slots distinct-first (duplicating round-robin as needed) and refuses when 0 eligible racers exist.
- **Test Assertions:**
  - `tests/test_roster.py` verifies classification of `go2_walk_v1` (`racer`), `audience_worm3_crawl_patrol_v1` (`spectator`), `r1_stand_v5_portable` (`other` until locomotion + model deployed), missing-model exclusion, tampered-hash refusal, and 8-slot distinct-first Quick Start with 0, 1, 2, 3, 8, and 10 mock racers.
  - `RaceRegistry` unit/automation test mirrors the same classification and Quick Start logic in C++.
- **Verification Steps:**
  - `uv run pytest tests/test_roster.py tests/test_models.py`
  - `uv run ruff check .` and `uv run ruff format --check .`
- **Blast Radius:** `Source/PoRaceUnreal/RaceRegistry.{h,cpp}`, `tools/racesim/racelib/roster.py`, `tests/test_roster.py`, `web/build.py` (manifest generation only). Existing single-Go2 race remains runnable.

---

## Slice U2 — 8-Player Staggered Grid, Duplicate Slots & Fall-Recovery (`getup`) Hook

**Goal:** Support 8 simultaneous racers on `planar_sprint` and `flat_oval` (including duplicate creature instances `slot0_`..`slot7_` with color-blind-safe 8-color palette and labels) plus the automatic `Running <-> Recovering` state machine hook for UNITE `getup` brains (with 5 s checkpoint reset fallback until `getup` brains arrive in Slice U6).

- **Acceptance Criteria:**
  - `build_track_model.py` and `race.py` support 8 staggered racing slots with zero spawn interpenetration and unique `slot0_`..`slot7_` prefixes.
  - `FGo2Racer` / `Go2Racer` accept an optional verified UNITE v4 `getup` brain; when fallen (`up_z <= 0`), they enter `Recovering` and call the `getup` brain if present, returning to `Running` after 25 consecutive upright decisions (`up_z > 0.9`). Without a `getup` brain, the existing 5 s checkpoint reset executes cleanly.
  - `FRaceRules` / `racelib/race.py` and `ARaceHUD` handle 8 racers in live standings and post-race results (removing the old 6-row cap in `RaceHUDUi.cpp`).
- **Test Assertions:**
  - 8-Go2 staggered `planar_sprint` and `flat_oval` runs complete 10 s with 0 NaNs, 0 spawn overlaps (`dist >= 0.55 m` between adjacent slot centers), and identical finish order/distances for the same seed.
  - Forced flip test verifies transition `Running -> Recovering -> Running` with a stub `getup` brain, and `Running -> Fallen -> Checkpoint Reset -> Running` at 5 s when no `getup` brain is present.
- **Verification Steps:**
  - `uv run pytest tests/test_race.py tests/test_physics_rules.py tests/test_contract.py`
  - `uv run python tools/racesim/race.py planar_sprint --slots go2_walk_v1,go2_walk_v1,go2_walk_v1,go2_walk_v1,go2_walk_v1,go2_walk_v1,go2_walk_v1,go2_walk_v1 --seed 1 --limit 10`
- **Blast Radius:** `tools/racesim/build_track_model.py`, `tools/racesim/race.py`, `tools/racesim/racelib/{race,go2racer,track}.py`, `Source/PoRaceUnreal/{Racer,RacerGo2,RacerController,RaceRules,RaceTrack}.{h,cpp}`, `data/assets/tracks/*.xml`, `data/models/tracks/*_fingerprint.json`. Re-run `contract.py --check` and single-racer smoke tests.

---

## Slice U3 — Easy 8-Slot Main Menu, Quick Start & 8-Place Results (Unreal Desktop + Portrait Mobile)

**Goal:** Deliver the redesigned Slate main menu with 8 selectable racer slots, map selector, lap count (1–5 on closed tracks), one-tap **Quick Start**, live 1st–8th standings, camera mode toggle, pause sheet, and full 8-place results card (`Rematch`, `Next Track`, `Main Menu`) sized for both landscape desktop and portrait mobile with zero page scrolling.

- **Acceptance Criteria:**
  - Main menu renders 8 slot chips (distinct color + `#1`–`#8` label + agent dropdown/cycle), track selector, lap stepper, **START**, and **Quick Start** buttons; all touch targets `>= 48` Slate units.
  - Both **START** and **Quick Start** are disabled with a clear reason if 0 eligible racing agents exist.
  - Live race HUD shows 1st–8th standings with status (`running`, `recovering`, `finished`, `DNF`), lap/time readout, pause, and camera toggle.
  - Results card renders all 8 rows with finish times or DNF distances plus **Rematch**, **Next Track**, and **Main Menu**.
  - Version/date stamp remains visible in bottom-right corner on all viewports.
- **Test Assertions:**
  - `-RaceUiTest` verifies 8-slot state, duplicate selection, Quick Start fill-8, 0-racer disabled gate, and zero overlapping/clipped layout groups at both `1280×720` (landscape) and `540×1170` (portrait).
- **Verification Steps:**
  - Verified statically on non-UE host; executed visually via `UnrealEditor.exe ... -RaceUiTest -AutoStart=1 -RaceLimit=4` and `scripts/screenshots.ps1` in Slice U7 on a UE 5.8 machine.
- **Blast Radius:** `Source/PoRaceUnreal/{RaceHUD,RaceHUDUi,RaceGameInstance}.{h,cpp}`. Physics outcomes must remain unchanged.

---

## Slice U4 — 30-Second Attract Mode (Unreal Menu -> Continuous Quick Start Loop)

**Goal:** Wire the existing 30-second idle clock in `URaceShowcaseSubsystem` so an unattended menu automatically triggers **Quick Start** 8-player races, cycles races after a brief results dwell, and exits cleanly to the Main Menu on any input.

- **Acceptance Criteria:**
  - Sitting idle on the Main Menu for 30 s (ignoring stalled frames `> 0.25 s`) launches a Quick Start 8-player race with `?Attract=1`.
  - After the results card displays for 6 s during attract mode, a new Quick Start race begins automatically.
  - Any tap, click, or key press exits attract mode and returns control to the viewer.
- **Test Assertions:**
  - `PoRace.Showcase.IdleClock` automation test passes, plus an attract-transition test verifying 30 s idle -> Quick Start and input -> cancel.
- **Verification Steps:**
  - UE 5.8 automation test `Automation RunTests PoRace.Showcase;Quit` and live `-ShowcaseIdle=5` smoke test (Slice U7).
- **Blast Radius:** `Source/PoRaceUnreal/{RaceShowcase,RaceHUD,RaceGameInstance}.{h,cpp}`.

---

## Slice U5 — Landscape Web App Parity (MuJoCo WASM + ONNX Runtime Web 8-Player Racing)

**Goal:** Replace the pre-recorded stick-figure replay viewer with a **live, client-side 8-player MuJoCo WASM + `onnxruntime-web` racing app** matching every core PRD feature of the portrait mobile app, deployed statically to Azure Static Web App `swa-poraceunreal`.

- **Acceptance Criteria:**
  - `web/build.py` emits `web/dist/data/roster.gen.json`, `web/dist/contract.gen.js`, deployed UNITE model XML/meshes, and verified `.onnx` binaries under `web/dist/policies/`.
  - Landscape web app (`web/index.html`, `web/app.js`, `web/sim_worker.js`) runs:
    - Dynamic roster discovery & ineligible-package messages
    - 8-slot Main Menu (duplicates allowed, distinct 8-color palette & `#1`–`#8` labels), track picker, lap count, and **Quick Start**
    - Live **MuJoCo WASM** 8-player simulation at fixed 250 Hz physics / 50 Hz `onnxruntime-web` inference inside a Web Worker (with sideline `audience_worm3` spectator toggle)
    - Live 1st–8th standings, clock/lap HUD, camera selector (auto-chase/follow/orbit/overview), pause/resume
    - 8-place results card (`Rematch`, `Next Track`, `Main Menu`)
    - 30-second idle **Attract Mode** cycling Quick Start races (`web/idle.js`)
    - Bottom-right `vYYMMDD` version stamp, Tab/touch diagnostics overlay (`C12`), and live `/diag` checks
- **Test Assertions:**
  - `uv run python web/build.py --check` validates all sidecars, SHA-256 hashes, roster JSON, and generated contract JS.
  - `node web/idle.test.mjs` passes 30 s idle + attract-cycle tests.
  - Headless browser smoke test loads `/`, verifies 8 slots populated, clicks **Quick Start**, steps live MuJoCo WASM + ORT Web frames with finite poses and zero console errors.
- **Verification Steps:**
  - `uv run pytest tests/test_web_build.py tests/test_web_idle.py`
  - `uv run python web/build.py --check`
  - `node web/idle.test.mjs`
- **Blast Radius:** `web/*`, `tools/racesim/contract.py` (add JS/JSON generators), `tests/test_web_build.py`, `.github/workflows/deploy.yml` (check LFS includes). Does not touch Unreal C++ or physics authority.

---

## Slice U6 — UNITE Stand-Up (`getup`) Brains & R1 Model Deployment Integration

**Goal:** Integrate externally trained UNITE v4 `getup` / stand-up recovery brains (`go2_getup`, `r1_getup`) and the Step 6 deployment of `unite/models/unitree_r1_a5/` into `PoRaceUnreal` so both quadruped and humanoid racers run live and stand back up on falls.

- **External Dependency (in `PoPunkouterSoftware/unite` — never trained here):**
  - Train and evaluate `go2_getup` and `r1_getup` across `training-envelope.json` v6 (10–30 s episodes, fall rule, timeout truncation, reset noise, command resampling, 10 core `r_<term>` rewards + `task_*` extras).
  - Run `python tools/verify_policy.py <onnx> --creature <id> --check --write --require-card` on every `.onnx` export.
  - Publish to the shared brain store (`R44`) and deploy via Step 6 (`Export to repo` + `brains.py deploy-model unitree_r1_a5 --repo PoRaceUnreal`).
- **Acceptance Criteria:**
  - `PoRaceUnreal` discovers `go2_getup`, `r1_getup`, and `r1_walk_v12_portable` automatically with zero menu code changes.
  - Forced-flip tests prove fallen `go2` and `unitree_r1_a5` racers switch `Running -> Recovering -> Running` and stand upright within 3–5 s in both Python and Web/Unreal.
  - `RacerHumanoid.{h,cpp}` drives `unitree_r1_a5` (131→28) via `Unite/unitree_r1_a5.gen.h` and follows `docs/UNREAL-HUMANOID.md` (R29–R34: proxy + retargeter, zero Chaos, zero per-tick allocations).
- **Test Assertions:**
  - `adopt_creature.py --check --out-dir Source\PoRaceUnreal\Unite` exits `0`.
  - `tests/test_models.py` verifies all newly deployed `.onnx` and `unite/models/unitree_r1_a5/`.
  - Forced-flip recovery test passes (`>= 9/10` recoveries across seeded poses).
- **Blast Radius:** Adds `unite/models/unitree_r1_a5/`, new `unite/brains/*`, `Source/PoRaceUnreal/RacerHumanoid.{h,cpp}`, and `agents/registry.json` entries.

---

## Slice U7 — UE 5.8 Cooked Levels, Portrait Android Build & End-to-End Verification

**Goal:** Rebuild cooked UE 5.8 levels (`L_PlanarSprint`, `L_FlatOval`, `L_Menu`, `L_Testbed`) on a UE 5.8 workstation, verify C++ compilation, run portrait Android and desktop parity/UI suites, and confirm cross-platform parity against the landscape web app.

- **Acceptance Criteria:**
  - `Build.bat PoRaceUnrealEditor Win64 Development` succeeds with 0 errors and 0 warnings.
  - `scripts/build_track.py` regenerates `BP_PlanarSprint_Track`, `BP_FlatOval_Track`, and `L_*` levels with 8 staggered slots and sideline `AudienceWorm3` spectators (clearing any stale pre-UNITE `MuJoCoImports`).
  - `-RaceUiTest` passes at `1280×720` and `540×1170` with side-by-side screenshots saved to `SCREENSHOTS/`.
  - `Automation RunTests PoRace` passes all tests (`IdleClock`, `Contract` checks for `go2`, `unitree_r1_a5`, `audience_worm3`).
  - Same seed on Desktop, Portrait Android, and Landscape Web produces consistent finish order and finite physics with 0 Chaos simulation.
- **Verification Steps:**
  - `powershell -ExecutionPolicy Bypass -File scripts\verify_all.ps1 -Unreal`
  - `powershell -ExecutionPolicy Bypass -File scripts\screenshots.ps1 -Feature unite_8player`
- **Blast Radius:** Cooked `.umap` / `.uasset` files under `Content/Project/` and Android packaging verification.

---

## Dependency Order

```text
U1 (Dynamic Roster) -> U2 (8-Slot Grid & Getup Hook) -> U3 (Unreal 8-Slot Menu/HUD) -> U4 (Unreal Attract)
                                                     \-> U5 (Web MuJoCo WASM 8-Player + Attract)
External PoPunkouterSoftware/unite (getup brains + R1 model) -> U6 (Getup & R1 Integration)
U3 + U4 + U5 (+ optional U6) -> U7 (UE 5.8 Workstation Cook, Android Build & E2E Parity)
```
