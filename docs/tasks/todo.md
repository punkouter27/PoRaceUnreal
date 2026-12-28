# PoRaceUnreal — Todo

Mark `[x]` when done. Active plan: [`docs/tasks/plan.md`](plan.md). Product requirements: [`docs/PRD.md`](PRD.md). Technical spec: [`docs/spec.md`](spec.md). Roadmap: [`docs/ROADMAP.md`](../ROADMAP.md).

> Legacy pre-UNITE Slices 0–5 (2026-11-10) are archived in `docs/20261110/`.

## Completed Baseline (2026-12-27)
- [x] B.1 Remove all non-UNITE models, assets, cards, and legacy scripts (`g1`, `grandma`, `matt`, `stroller`, legacy `data/assets/go2/`, `data/models/unity_flat/`)
- [x] B.2 Update `contracts.lock.json`, `world.json`, `agents/registry.json`, and regenerate stale `Source/PoRaceUnreal/Unite/go2.gen.h`
- [x] B.3 Wire Python Go2 runtime, `contract.py`, `build_track_model.py`, and C++ `RacerGo2` / `RacerController` to UNITE v4 (`unite/models/go2/` + `unite/brains/go2_walk_v1/`)
- [x] B.4 Add `test_only_unite_trained_models_present()` guard in `tests/test_models.py` (38/38 targeted tests pass)
- [x] B.5 Draft & approve 8-player PRD (`docs/PRD.md`), updated spec (`docs/spec.md`), plan (`docs/tasks/plan.md`), and roadmap (`docs/ROADMAP.md`)

## Slice U1 — Dynamic UNITE Roster Discovery & Multi-Creature Runtime
- [x] U1.1 Add `tools/racesim/racelib/roster.py` (scan `unite/brains/`, `agents/registry.json`, `contracts.lock.json`, `unite/models/`; classify `racer` / `getup` / `spectator` / `other`; refuse tampered/non-ready packages)
- [x] U1.2 Add distinct-first 8-slot **Quick Start** lineup builder (0 racers -> refuse; 1..7 -> duplicate round-robin with `#1`..`#8` labels & color-blind-safe palette)
- [x] U1.3 Update `Source/PoRaceUnreal/RaceRegistry.{h,cpp}` to perform the same dynamic UNITE package discovery
- [x] U1.4 Add `tests/test_roster.py` and verify `ruff` + `pytest`

## Slice U2 — 8-Player Staggered Grid, Duplicate Slots & Fall-Recovery (`getup`) Hook
- [x] U2.1 Update `build_track_model.py` and `racelib/track.py` / `RaceTrack.cpp` for staggered 8-slot grid (`slot0_`..`slot7_`) fitting `planar_sprint` and `flat_oval`
- [x] U2.2 Support duplicate creature instances (`slot0_`..`slot7_`) and mixed `go2` + `unitree_r1_a5` fields in `race.py`, `RacerController.cpp`, and track XML/fingerprints (`RacerHumanoid.{h,cpp}` added; compiled and verified in UE 5.9)
- [x] U2.3 Add optional verified UNITE v4 `getup` brain slot and `Running <-> Recovering` state machine hook in `UniteRacer` / `Go2Racer` / `FGo2Racer` / `FHumanoidRacer` (5 s checkpoint reset fallback when absent)
- [x] U2.4 Expand live standings & results data structures/UI from 6 rows to 8 rows (`RaceHUDUi.cpp`)
- [x] U2.5 Run 8-slot mixed `planar_sprint` and `flat_oval` tests + forced-flip fallback & `getup` transition tests

## Slice U3 — Easy 8-Slot Main Menu, Quick Start & 8-Place Results (Unreal)
- [x] U3.1 Redesign `RaceHUDUi.cpp` Main Menu with 8 selectable racer slots (duplicates allowed), map picker, lap stepper, **START**, and one-tap **Quick Start**
- [x] U3.2 Disable **START** and **Quick Start** with clear explanation when 0 eligible racers exist
- [x] U3.3 Update live race HUD (1st–8th standings, `RECOVERING` status, lap/time, `CAM` mode toggle, pause) and 8-place results card (`Rematch`, `Next Track`, `Main Menu`)
- [x] U3.4 Update `-RaceUiTest` checks for 8-slot picker, duplicates, Quick Start, 0-racer gate, landscape (`1280×720`) and portrait (`540×1170`) layout (both passed in UE 5.9 with 0 check failures)

## Slice U4 — 30-Second Attract Mode (Unreal)
- [x] U4.1 Trigger **Quick Start** 8-player race (`?Attract=1`) after 30 s idle on Main Menu in `URaceShowcaseSubsystem` / `ARaceHUD`
- [x] U4.2 Auto-cycle next Quick Start race after 6 s on results card when `Attract=1`; exit to Main Menu on any input
- [x] U4.3 Add automation test `PoRace.Showcase.AttractMode` verifying idle trigger, 6 s dwell cycle, and input cancellation (passed in UE 5.9)

## Slice U5 — Landscape Web App Parity (MuJoCo WASM + ONNX Runtime Web)
- [x] U5.1 Emit `web/dist/contract.gen.js`, `web/dist/data/roster.gen.json`, and lightweight physics-faithful UNITE model templates (`models/{go2,unitree_r1_a5,audience_worm3}.xml`) from `web/build.py`
- [x] U5.2 Build MuJoCo WASM + `onnxruntime-web` simulation worker (`web/sim_core.js`, `web/sim_worker.js`) supporting 8 dynamic slots, staggered grid, `Running <-> Recovering`, and sideline `audience_worm3`
- [x] U5.3 Build landscape 8-slot Main Menu, **Quick Start**, live 8-player view, 1st–8th standings, camera modes, pause, 8-place results, and bottom-right `vYYMMDD` stamp
- [x] U5.4 Connect `web/idle.js` 30 s idle clock to auto Quick Start attract loop (6 s results dwell)
- [x] U5.5 Add `web/race.test.mjs` and MuJoCo 4.1.0 XML compile check in `tests/test_web_build.py`; pass `web/build.py --check`, `node --test web/idle.test.mjs`, `node --test web/race.test.mjs`, and `pytest tests/test_web_build.py tests/test_web_idle.py`

## Slice U6 — UNITE Stand-Up (`getup`) Brains & R1 Model Deployment Integration
- [~] U6.1 *(External in `PoPunkouterSoftware/unite`)* `go2_getup_v2` (`PORTABLE`, `ready=True`, `sha a0325b7d81bf`), `r1_run_v2` (`10/10` `PORTABLE`), and `go2_walk_v2` (`5/5 + 5/5` `PORTABLE`) trained, verified (`verify_policy.py --check --require-card`), and published; `PoPunkouterSoftware` commit `67894137` pushed to `origin/master` with staged biped `getup` resets & R1 `getup` reward scaling — pending Google Cloud launch/completion via Azure UNITE UI (`/global/home`)
- [~] U6.2 `unite/models/unitree_r1_a5/` deployed (40 files); `go2_get_up_v1` and `go2_walk_v1` trimmed (migrated everywhere to `go2_walk_v2` + `go2_getup_v2`); `go2_hop_in_place_v1` (1st place) & `go2_hold_centre_v1` (finished non-winners) wired into Go2 victory/hold showcase; `web/dist/` rebuilt (`v261228`, 9 verified UNITE v4 brains); pending `r1_getup`
- [x] U6.3 Add `Source/PoRaceUnreal/RacerHumanoid.{h,cpp}` (`unitree_r1_a5`, 131→28, zero Chaos, compiled and verified in UE 5.9)
- [~] U6.4 `go2` forced-flip gate **PASSED (`10/10`**, `go2_walk_v2 + go2_getup_v2`, `0` resets, `0` NaNs, `1.10–4.72 s`); `unitree_r1_a5` pending `PORTABLE` `r1_getup`

## Slice U7 — UE 5.9 Cooked Levels, Portrait Android Build & E2E Verification
- [x] U7.1 Compile `PoRaceUnrealEditor Win64 Development` on UE 5.9 (`Result: Succeeded`, `EXIT=0`)
- [x] U7.2 Run `scripts/build_track.py` (`OPEN_END = 8.0`) to rebuild `L_PlanarSprint`, `L_FlatOval`, and `BP_*_Track` in UE 5.9 (URLab nested-default geom type fix + 64 KiB SHM stride; `0 names missing`, `0` Chaos-simulating components)
- [x] U7.3 UE 5.9 parity & regression verified: `contract.py --check`, `pytest` (`35/35` targeted + `50/50` full), `web/build.py --check`, `selftest.py`, `parity_check.py run` (`PARITY PASS`, `go2_walk_v2`, `2.659 cm`, `0.00e+00 mm` hold/replay, `0.00e+00` ONNX diff, `139` arrays `0` differ), `-RaceUiTest` (`1280×720` & `540×1170`, `0` check failures), `PoRace.OnnxMlp.Parity` / `PoRace.Roster.QuickStart` / `PoRace.Showcase.VictoryBrains` all PASS, Planar Sprint `5/5` within `0.05–0.10%` (`0 FAIL`; photo-finish rank-swap tolerance fixed in `regress.ps1`)
- [x] U7.4 Android portrait APK (`PoRaceUnreal-arm64.apk`, `209.48 MB`) verified live on Pixel `48241FDAP0011R`: URLab Android VFS mesh fix (`Plugins/urlab_porace.patch`, `0` mesh compile errors, `0 names missing`), `FRaceOnnxMlp` pure-C++ fallback (`< 1e-5` parity vs ORT across all brains, all 8 racers + 4 `AudienceWorm3` live), `MobileSkyDome` (`IsSky`, red mobile `SkyAtmosphere` banner gone), `24–25 fps · 150–155 Hz`, `0` of `1187` Chaos primitives, `NaN/Inf: 0`
