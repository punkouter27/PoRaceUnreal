# PoRaceUnreal — Technical Specification

Status: Proposed for Approval, 2026-12-27. Product requirements: [`docs/PRD.md`](PRD.md). Build order: [`docs/tasks/plan.md`](tasks/plan.md). External UNITE dependencies & milestones: [`docs/ROADMAP.md`](ROADMAP.md).

One invariant governs every runtime: **MuJoCo 4.1.0 is the sole physics authority; Unreal and Web only render and present.** Chaos never simulates racers, rails, floors, or spectators.

---

## 1. Technical Assumptions & UNITE v4 Rules

| Area | Decision | Authority / Notes |
|---|---|---|
| Engine | Unreal Engine 5.8, C++ module `PoRaceUnreal` | Desktop (Win64) and Portrait Mobile (Android arm64, min SDK 28) |
| Physics Plugin | URLab (`Plugins/UnrealRoboticsLab`, git-ignored, patched via `Plugins/urlab_porace.patch`) | MuJoCo **4.1.0** (`mjVERSION_HEADER == 4001000`); `scripts/setup_urlab.ps1` clones & builds |
| UNITE Source of Truth | `../PoPunkouterSoftware/unite/` (`RULES.md` R1–R53, `training-envelope.json` v6, `docs/UNREAL-HUMANOID.md`, `creatures/INDEX.md`, `creatures/unitree_r1_a5/README.md`) | `PoPunkouterSoftware/docs/unite/` was moved to `PoPunkouterSoftware/unite/`. UNITE v4 rules override conflicting legacy text |
| Training Rule | **No training in `PoRaceUnreal`.** All training runs centrally via `PoPunkouterSoftware/unite/tools/unite_train.py` | Owner rule 2026-12-03 & UNITE C4/R25–R27/R52. `PoRaceUnreal` consumes finished Step 6 deployments only |
| Brain Format & Guard | Plain-MLP ONNX (no in-graph normalization, R9), opset 17, verified with sidecar `policy.json`, card `policy.training.json`, `train_log.csv` | `contract_version == 4`, `scope == "portable"`, `ready == true`, SHA-256 hash match (`R10`/`R14`/`R41`/`R46`). Windows: NNE ORT CPU (`NNERuntimeORTCpu`); Android: NNE Basic CPU / zero-alloc MLP; Web: `onnxruntime-web` (WASM) |
| Landscape Web Runtime | **MuJoCo WASM + `onnxruntime-web`** (Option A, approved 2026-12-27) | Fully static client-side app deployed to Azure Static Web App `swa-poraceunreal`; zero backend required. Runs the same 8-player menu, Quick Start, live physics, standings, camera, pause, results, and 30 s attract mode as portrait mobile |
| Dynamic Roster Discovery | Scan `agents/registry.json` + `unite/brains/*/policy.json` + `contracts.lock.json` + `unite/models/<creature>/` at startup | No hardcoded single-creature list. Automatically classifies skills into racing locomotion, fall recovery (`getup`), and sideline spectators |
| Fall Recovery (`getup`) | Per-creature UNITE v4 recovery-brain slot with automatic `Running <-> Recovering` switching | Falls back safely to the 5 s checkpoint reset until `go2_getup` / `r1_getup` are trained in `PoPunkouterSoftware/unite` and deployed via Step 6 (Option A, approved 2026-12-27) |
| 8-Player Staggered Grid | 8 slots (`slot0_`..`slot7_`), allowing duplicate creature instances with color-blind-safe 8-color palette & unique labels | Staggered multi-row grid (e.g., 2×4 or 4×2) fits inside `planar_sprint` (`halfWidth = 1.65 m`) and `flat_oval` (`halfWidth = 2.0 m`) without overlap |
| Render Pipeline (Humanoids) | UNITE R29–R34 (`docs/UNREAL-HUMANOID.md`): `SK_<id>_Proxy` -> runtime IK Retargeter -> display mesh | Zero Chaos, query-only Physics Asset, zero per-tick allocations in policy/observation path |
| Simulation Rate | Fixed physics step per contract (`go2`: 4 ms / 250 Hz, decimation 5 -> 50 Hz; `unitree_r1_a5` & `audience_worm3`: 5 ms / 200 Hz, decimation 4 -> 50 Hz) | `timestep * decimation == control_dt` (0.02 s, R19). Earth gravity `[0, 0, -9.81]`, SI units |

### 1.1 Skill Classification Rules (Dynamic Roster)

When a valid UNITE v4 package (`unite/brains/<brain>/policy.onnx` + `policy.json` + `policy.training.json` + `train_log.csv`) passes `contracts.lock.json` hash verification, `policy_sha256` verification, `contract_version == 4`, `scope == "portable"`, and `ready == true`:

| Skill Category | Matching `skill` Values (case-insensitive) | Runtime Role |
|---|---|---|
| **Racing Locomotion** | `walk`, `run`, `sprint`, `walk_slow`, `loco`, `jog`, `trot` | Eligible for the **8 racing slots** on the Main Menu and Quick Start. Requires a deployed creature model under `unite/models/<creature>/`. |
| **Fall Recovery** | `getup`, `stand_up`, `recover` | Paired with the matching `creature` as its automatic `Recovering` behavior. Never appears as a standalone racing slot. |
| **Sideline Spectator** | `crawl_patrol`, or creature prefix `audience_*` | Excluded from the 8 racing slots. Spawned outside the track rails as dedicated sideline spectators. |
| **Non-Racing / Refused** | `stand` (stationary balance only), `posture`, `app` (wrong app), failed hash / `ready != true` | Listed with a clear status reason (or refused cleanly) and prevented from entering racing slots. |

> **Current baseline (2026-12-27):** `go2_walk_v1` is **eligible for racing** (has `unite/models/go2/`); `audience_worm3_crawl_patrol_v1` is **sideline spectator** (has `unite/models/audience_worm3/`); `r1_walk_v12_portable` and `r1_stand_v5_portable` pass contract checks but await `unite/models/unitree_r1_a5/` deployment via Step 6; **no `getup` brain exists yet** in `PoPunkouterSoftware/unite/brains.json` (tracked in [`docs/ROADMAP.md`](ROADMAP.md)).

### 1.2 Standard UNITE Training & Verification Policy (External — `PoPunkouterSoftware/unite`)

Every new racing or `getup` brain trained for `PoRaceUnreal` in `PoPunkouterSoftware/unite` follows `training-envelope.json` v6:
- Episode length 10–30 s; timeout is **truncation**, not termination; commands resampled every 4–10 s.
- Standard fall rule: base height `< 0.55 * home` or `|projected_gravity.z| < 0.3`.
- Reset noise: full yaw, roll/pitch `<= 0.1 rad`, joint std `<= 0.05 rad`, base pos std `<= 0.02 m`.
- All 10 core reward terms logged as `r_<term>` with fixed signs (`alive +`, `track_lin_vel_xy +`, `track_ang_vel_z +`, `upright +`, `ang_vel_xy -`, `action_l2 -`, `action_rate -`, `torque_l2 -`, `joint_limit -`, `fall -`); skill extras prefixed `task_*`.
- Every `.onnx` export runs:
  ```powershell
  python tools/verify_policy.py <onnx> --creature <id> --check --write --require-card
  ```
- Physical-robot creature (`unitree_r1_a5`) additionally requires the strict 10-corner real-Earth gate (`R40`) and PoRobotTrain's `R43` deploy gate before hardware use.

---

## 2. Architecture & Module Boundaries

### 2.1 Three Runtimes, One Contract

| Runtime | Path | Role |
|---|---|---|
| **Python Reference** | `tools/racesim/` | Reference 8-player MuJoCo 4.1.0 race, roster scanner, contract generator (`contract.py`), parity & regression checks |
| **Unreal (Desktop + Portrait Mobile)** | `Source/PoRaceUnreal/` | UE 5.8 + URLab (MuJoCo 4.1.0) + NNE CPU + Slate HUD (`ARaceHUD`, `RaceHUDUi.cpp`) |
| **Landscape Web** | `web/` | Static site deployed to `swa-poraceunreal`; live **MuJoCo WASM + `onnxruntime-web`** 8-player race using generated `web/contract.gen.js` and `web/roster.gen.json` |

### 2.2 Repository Layout (Target)

```text
PoRaceUnreal/
  contracts.lock.json              Pinned UNITE v4 creature hashes & envelope v6
  world.json                       PoRace flat-track real-Earth world declaration (R18/R19/R37)
  agents/registry.json             Inventory of all deployed UNITE v4 brain packages
  unite/
    deployed.json                  Written by PoPunkouterSoftware Step 6 deploy-model
    brains/<brain>/                policy.onnx, policy.json, policy.training.json, train_log.csv
    models/<creature>/             contract.json, creature.xml, scene.xml, meshes/, golden_role_obs.npz
    data/                          postures.json, training-envelope.json
  data/
    characters/                    Optional per-creature presentation metadata (cruise, width, color)
    tracks/                        flat_oval.json, planar_sprint.json (+ deferred banked/steeplechase)
    assets/tracks/                 Generated MuJoCo track XMLs
    models/                        go2_fingerprint.json, tracks/*_fingerprint.json
  Source/PoRaceUnreal/
    Unite/<creature>.gen.h         Generated by adopt_creature.py --lang cpp (zero per-tick alloc)
    RaceContract.gen.h             Generated by tools/racesim/contract.py
    RaceRegistry.{h,cpp}           Dynamic UNITE package discovery & skill classification
    Racer.{h,cpp}                  Base FRacer + FRaceBrain + Running <-> Recovering state hook
    RacerGo2.{h,cpp}               UNITE v4 quadruped racer (67->12, optional getup brain)
    RacerHumanoid.{h,cpp}          (Slice U6) UNITE v4 humanoid racer (131->28, e.g. unitree_r1_a5)
    RaceAudienceWorm.{h,cpp}       Dedicated sideline MuJoCo 4.1.0 spectator simulation
    RacerController.{h,cpp}        Binds 8 dynamic slots (slot0_..slot7_), runs RaceRules at fixed dt
    RaceRules.{h,cpp}              Countdown, staggered 8-grid, tactics, yellow flag, resets, finish window
    RaceHUD.{h,cpp}, RaceHUDUi.cpp 8-slot menu, Quick Start, live 1st-8th standings, 8-place results, Attract trigger
    RaceShowcase.{h,cpp}           30 s idle clock, diagnostics overlay (Tab / touch "i"), demo camera cycle
  tools/racesim/
    contract.py                    Generates RaceContract.gen.h, fingerprints, web/contract.gen.js, web/roster.gen.json
    build_track_model.py           Builds track XML with 8 staggered slot placeholders (slot0_..slot7_)
    race.py, racelib/              Reference 8-player MuJoCo loop, dynamic roster, recovery state machine
  web/
    index.html, style.css          Landscape 8-slot main menu + Quick Start + live race canvas + 8-place results
    app.js, sim_worker.js          MuJoCo WASM physics worker + onnxruntime-web 50 Hz inference loop
    contract.gen.js, roster.gen.json  Generated from UNITE contracts & unite/brains/
    idle.js                        30 s idle clock -> auto Quick Start attract mode
    diag.html, diag.js             Live dependency & WASM/ORT health checks
    build.py                       Builds web/dist/, validates ONNX hashes, contracts, and assets
  docs/
    PRD.md, spec.md, ROADMAP.md
    tasks/plan.md, tasks/todo.md
```

### 2.3 8-Slot Dynamic Grid & Duplicate Handling

- **Slot naming:** Every race always exposes 8 slots indexed `0..7`, with MuJoCo prefixes `slot0_` through `slot7_`.
- **Color-blind-safe palette (BR-3):** Slot colors use an 8-color distinguishable palette paired with explicit text tags (`#1`–`#8`, e.g., `Go2 #1`, `Go2 #2`), so duplicates are never ambiguous by color alone.
- **Staggered starting grid:** On tracks with `halfWidth < 2.5 m`, the 8 slots arrange in staggered rows (e.g., 4 rows × 2 columns at ±0.65 m lateral, 1.4 m row spacing behind the start line for `planar_sprint` and `flat_oval`, or 2×4 where width allows) so no bodies interpenetrate at spawn.
- **Quick Start algorithm:**
  1. Collect all eligible racing locomotion packages discovered from `unite/brains/`.
  2. Fail disabled (with message) if count == 0 (BR-2).
  3. Fill slots `0..7` round-robin across the distinct eligible packages (ensuring every distinct eligible agent appears at least once before repeating).
  4. Randomly pick one built flat track (`planar_sprint` or `flat_oval`) and a fresh seed.
  5. Navigate directly to the race with `?Track=<id>&Slots=<b0,b1,...,b7>&Laps=<n>&Seed=<n>`.

### 2.4 Attract Mode Flow (Unreal & Web Parity)

1. Main menu starts the shared 30-second idle clock (ignoring frames `> 0.25 s` so loads/background tabs never trigger false starts).
2. At `30.0 s` idle, the app executes **Quick Start** (`Attract = 1`).
3. On the 8-place results card during attract mode, after a short dwell (e.g., `6 s`), the app automatically launches the next **Quick Start** race on a fresh seed/track.
4. Any pointer, touch, click, wheel, gamepad, or key event exits attract mode and returns control to the Main Menu (or pauses/reveals UI controls).

---

## 3. Data Model

### 3.1 Generated Web Roster Manifest (`web/roster.gen.json`)

Emitted by `web/build.py` (never hand-edited) from `contracts.lock.json`, `agents/registry.json`, `unite/brains/*/policy.json`, and `unite/models/*`:
- `creatures[]`: `id`, `contract_version`, `n_obs`, `n_action`, `timestep`, `decimation`, `control_dt`, `hashes`, `model_files[]`, `roles`, `morphology_desc`, `defaults`, `action_scale`, `soft_lo`, `soft_hi`.
- `brains[]`: `name`, `creature`, `skill`, `role` (`"racer"` | `"getup"` | `"spectator"` | `"other"`), `eligible_for_race`, `reason`, `onnx_url`, `policy_sha256`, `interface_sha256`, `ready`, `portable`.
- `tracks[]`: `id`, `displayName`, `terrain`, `closed`, `length`, `halfWidth`, `defaultLaps`, `centerline`, `gridOffsets[]`.

### 3.2 Race Lineup URL / Session Parameters

```text
?Track=<track_id>&Slots=<brain0,brain1,...,brain7>&Laps=<1..5>&Seed=<uint64>&Attract=<0|1>
```

---

## 4. Verification Gates

| Gate | Pass Condition | Command / Tool |
|---|---|---|
| UNITE Contract Lock | `contracts.lock.json` & `Source/PoRaceUnreal/Unite/*.gen.h` current | `python ..\PoPunkouterSoftware\unite\tools\adopt_creature.py --check --out-dir Source\PoRaceUnreal\Unite` |
| Real-Earth World | `world.json` inside `training-envelope.json` v6 | `python ..\PoPunkouterSoftware\unite\tools\check_training.py world world.json` |
| UNITE-Only Guard | Zero non-UNITE `.onnx`/models; every card/brain/lock matches | `uv run pytest tests/test_models.py tests/test_role_obs.py` |
| 8-Player Python Reference | 8 staggered Go2 slots finish/run cleanly with 0 NaN, 0 spawn overlap, deterministic seed | `uv run python tools/racesim/race.py planar_sprint --slots go2_walk_v1,... --seed 1 --limit 10` |
| Dynamic Roster & Quick Start | Discovers racing/getup/spectator roles; refuses invalid sidecars; blocks start at 0 racers; fills all 8 distinct-first | `uv run pytest tests/test_roster.py tests/test_race.py` |
| Code Quality | Zero lint or format errors | `uv run ruff check .` and `uv run ruff format --check .` |
| Landscape Web Build & E2E | `web/dist` builds cleanly; MuJoCo WASM + ORT Web runs an 8-player race & 30 s attract mode check | `uv run python web/build.py --check` + `node web/idle.test.mjs` + headless browser check |
| Unreal Build & UI (UE 5.8 host) | `PoRaceUnrealEditor` builds with 0 errors; `-RaceUiTest` passes 8-slot menu, Quick Start, 8-place results, portrait 540×1170 layout, no Chaos | `Build.bat` + `UnrealEditor.exe ... -RaceUiTest` + `Automation RunTests PoRace` |

---

## 5. Open Risks & Mitigations

| Risk | Impact | Mitigation |
|---|---|---|
| **8 simultaneous MuJoCo creatures in browser WASM** | Lower FPS on weak laptops/phones | Run physics + ORT inference in a dedicated Web Worker with fixed 50 Hz policy / 250 Hz physics accumulator; simplify drawn meshes (low-poly rigid segments / instanced capsules); show live FPS/Hz in `/diag` and Tab overlay. |
| **Missing UNITE v4 `getup` brains** | Fallen racers currently rely on the 5 s checkpoint reset instead of standing up | Build and test the `Running <-> Recovering` brain hook now (Slice U2) with clean fallback; track `go2_getup` & `r1_getup` training in `PoPunkouterSoftware/unite` as Slice U6 / `docs/ROADMAP.md` dependency. |
| **Missing `unite/models/unitree_r1_a5/` copy** | R1 brains are present but cannot mount self-contained in `PoRaceUnreal` yet (R26) | Run `PoPunkouterSoftware` Step 6 `deploy-model unitree_r1_a5` before enabling R1 in the 8-slot roster (Slice U6). |
| **URLab edit-time model import vs. dynamic 8-slot mixed fields** | URLab imports fixed articulated XML at edit time | For UE 5.8 levels, spawn either 8 generic slot articulations per level or separate per-actor MuJoCo worlds / pre-populated slot pool matching available deployed racing creatures. Benchmark 8-Go2 single-world contact & step rate first in Slice U2/U7. |
| **UE 5.8 not installed on this local machine** | Cannot run `Build.bat` or cook `.umap`/`BP_*_Track.uasset` here | Complete and verify Python, UNITE, and Web (MuJoCo WASM) slices locally; run UE 5.8 build/cook/UI tests on a UE 5.8 workstation during Slice U7. |
