# PoRaceUnreal — Agent Reference

Detailed technical reference moved from `AGENTS.md` to keep the root guide concise.

For UNITE model and brain rules, see `../PoPunkouterSoftware/docs/unite/RULES.md` and `../PoPunkouterSoftware/docs/unite/docs/AGENTS-SECTION.md`.

## All training starts and ends in PoPunkouterSoftware (owner rule 2026-12-03)

- Every training run, for every creature and app, starts and ends in `PoPunkouterSoftware`. Start it from the site's training wizard (`/global/training`, Step 3) or from `PoPunkouterSoftware`'s own tools, which register the run with the site. A run the site does not list does not count.
- The `PoPunkouterSoftware` site is the single place to review every model and trained behaviour: training status (Step 4), finished behaviours and their evaluation (Step 5), export (Step 6).
- This repo never trains. It only receives finished brains (the brain store, or Step 6 export to `unite/brains/<brain>/`) and loads them; it never retrains, edits, or promotes one.

## Repo map

| Path | What |
|---|---|
| `Source/PoRaceUnreal/` | Game module (C++): race director, racers, HUD (`RaceHUD*.cpp`), theme tokens (`UiTheme.h`) |
| `Plugins/UnrealRoboticsLab/` | URLab (MuJoCo in Unreal): NOT tracked (git-ignored, owner decision `ca8af3d`); `scripts/setup_urlab.ps1` clones upstream at a pinned commit, applies `Plugins/urlab_porace.patch` (13 commits; MuJoCo 4.1.0, `mjVERSION_HEADER` 4001000) and builds its third-party libs |
| `data/` | Runtime data the game, tests, web and tools read: `tracks/`, `characters/` (cards), `models/` (`brains/*.onnx`, `*_fingerprint.json`, `tracks/*_fingerprint.json`, `unity_flat/`), `assets/` (creature and track MJCF, meshes), `reward_config.json` (task trainer retired 2026-12-02) |
| `tools/racesim/` | Python reference race the C++ mirrors (`race.py`, `racelib/`, `go2/`), `contract.py` (writes `RaceContract.gen.h` + fingerprints), `build_track_model.py`, `selftest.py`, `parity_check.py`, brain checks (`version_check.py`, `human_check.py`, `stroller_ladder.py`) |
| `tests/` | pytest suite (`pytest` from the repo root) |
| `Scripts/` | Unreal editor Python (`build_track.py`, ...), `regress.ps1`, `verify_all.ps1`, `setup_urlab.ps1` |
| `tools/` | `racesim/`, Blender / Android helpers, `salvage_check.py` |
| `web/` | Static showcase site, `/viewer` (brains run in the browser with `onnxruntime-web` on recorded races, Tab overlay, 30 s demo mode in `idle.js`) and `/diag`, built by `web/build.py`, deployed to `swa-poraceunreal` |
| `docs/` | Spec, PRD, plan / todo (`docs/tasks/`), slice reports, proposals |
| `Content/Project/` | Unreal assets (`/Game/Project/...`): `Agents/Racers`, `Environments/{Levels,Tracks,MuJoCoImports}`, `RL_Policies/Brains`, `DataAssets` (`DA_RaceRewardConfig`, `DA_RaceShowcaseConfig`). No `Core`/`UI` assets: the HUD and overlay are C++ Slate. `Content/Art/` holds raw source files (fbx/png/blend), not assets |

## Project contracts

- Keep the Python reference race, Unreal runtime, and browser runtime aligned. `tools/racesim/contract.py` is the source for generated contract files; regenerate and run `--check` instead of editing `RaceContract.gen.h` by hand.
- Preserve frozen physics, observation, action, joint-order, and checkpoint contracts. Changes require the parity and race gates in `docs/tasks/plan.md`.
- **Cross-app agent interface (UNITE):** `tools/racesim/racelib/role_obs.py` builds the portable UNITE v3 (`CONTRACT_MAJOR = 3`, MuJoCo 4.1.0; R46) observation and action map for any body with a contract under `PoPunkouterSoftware/docs/unite/creatures`, reproducing `golden_role_obs.npz` to `1e-5` (`tests/test_role_obs.py`). It does **not** replace the legacy racing layout in `racelib/human.py` / `go2racer.py` (`Source/PoRaceUnreal/RacerHuman.cpp` mirrors it line for line). Bodies without a UNITE contract (stroller, matt, go2) are reported gaps (R28), never invented.
- Chaos must not simulate racers, track elements, or props (verified by `ARaceDirector::CheckChaos`).
- Reward penalty weights and curriculum thresholds live in `data/reward_config.json` and are mirrored in Unreal DataAssets (`tests/test_unreal_reward_mirror.py`). Shipped brains predate this file.
- Seeds: `-Seed=<n>` CLI parameter / `?Seed=<n>` URL option seeds `FRaceRules::Seed`.

## Workflow & CI/CD

- Work on `master`; preserve existing local work. Do not commit, push, or deploy unless explicitly requested.
- `.github/workflows/deploy.yml` (the only workflow): on push to `master` runs `ruff check .`, `ruff format --check .`, `pytest`, builds `web/build.py`, deploys to Azure Static Web App `swa-poraceunreal` (RG `PoRaceUnreal`, Free tier, secret `AZURE_STATIC_WEB_APPS_API_TOKEN`), and checks `/`, `/viewer`, `/diag`, `version.json`, and `X-Commit` live. Never run test suites against the live site.
- Unreal is built and tested locally (GitHub runners have no UE). Run `Scripts/setup_urlab.ps1` once per fresh clone.
- Concurrent work: run only one `UnrealEditor` / `UnrealEditor-Cmd` or headless browser at a time; close the editor before `Build.bat`. Stage only files you changed; never `git add -A`.

## Coding standard

- **C++ (`Source/PoRaceUnreal/`):** Unreal conventions (tabs, `F`/`U`/`A` prefixes, `UPROPERTY` for tunables, 0 warnings). Tunables go in DataAssets / `UDeveloperSettings`. Chaos never simulates racers or track elements.
- **Python:** `ruff check` + `ruff format` clean (`pyproject.toml`, line length 120, py311). Tests live under `tests/` and never write into tracked files.
- **Assets:** Live under `/Game/Project/...`; move/rename only through the Unreal editor (AssetTools + fix up redirectors). Move URLab imports from `/Game/MuJoCoImports` to `/Game/Project/Environments/MuJoCoImports`.
- **Web (`web/`):** Plain HTML/CSS/JS, Po dark tokens (`#0b0f17`, `#121826`, `#e6e9f2`, `#9aa3b5`, `#6366f1`), text contrast >= 4.5:1, single `vYYMMDD` version stamp from `web/build.py`.

## Deliberate deviations

| Deviation | Why | Commit / date | How to undo |
|---|---|---|---|
| URLab is git-ignored and rebuilt by `Scripts/setup_urlab.ps1` (pinned commit + `Plugins/urlab_porace.patch`) | owner decision (2.3 GB clone) | `ca8af3d` 2026-11-21 | track the plugin again |
| Web `/diag` footer sticky above 600 px; static after content on phones | fixed stamp covered content on phones | `fda29fc` 2026-11-22 | revert `fda29fc` stamp change |
| `/diag` switched-off services show neutral **Off**, not counted | not a fault | `fda29fc` 2026-11-22 | — |
| Gaze is render-only | racers' MJCF has no neck joint; frozen contracts | `fda29fc` 2026-11-22 | owner decision |
| Shipped brains (`data/models/brains/*.onnx`) are **legacy** (no UNITE sidecar, baked norm, racing layouts, trained on MuJoCo 3.x/4.0.0) | MuJoCo 4.1.0 / UNITE v3 upgrade (R46); no retraining here | 2026-12-02 | replace with UNITE v3 brains from `PoPunkouterSoftware` |
| Shipped brains predate torque² / vel² / action-rate / foot-slip penalties | not retrained (owner decision) | — | retrain through gates |
| `Content/Art/` holds raw source files; no `Core`/`UI` assets (HUD is C++ Slate) | raw files, not cooked assets | `ffa6927` 2026-11-22 | — |
| Unreal built and tested locally; CI covers Python + showcase site | no UE on GitHub runners | — | — |

## Verify (exact commands)

```powershell
# Python + web checks
ruff check .
ruff format --check .
python -m pytest
python web/build.py --check

# Unreal (Windows, UE 5.8; close editor first; never -nullrhi for rendered tests)
powershell -File Scripts\setup_urlab.ps1
& "C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" PoRaceUnrealEditor Win64 Development `
    -Project="$PWD\PoRaceUnreal.uproject" -WaitMutex -NoHotReloadFromIDE
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "$PWD\PoRaceUnreal.uproject" -game -windowed `
    -ResX=1280 -ResY=720 -ForceRes -unattended -nosplash -nosound -RaceUiTest -AutoStart=1 -RaceLimit=4 -stdout -FullStdOutLogOutput
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "$PWD\PoRaceUnreal.uproject" `
    -ExecCmds="Automation RunTests PoRace;Quit" -TestExit="Automation Test Queue Empty" -unattended -nosplash -nosound -windowed -ResX=1280 -ResY=720
powershell -File Scripts\verify_all.ps1 -Unreal
```

UI before/after evidence under `SCREENSHOTS/`:

```powershell
powershell -ExecutionPolicy Bypass -File Scripts\screenshots.ps1 -Feature <name> [-Before <ref> | -BeforeDir <dir>] [-Notes "..."]
```

## Po Game Standard summary

- Independent repo (no cross-repo shared code; third-party plugins pinned/vendored locally; shared Azure resources via `PoShared` if needed).
- Web page chrome drawn once outside canvas (44 px top bar, 20 px footer), full-viewport canvas, `/diag` live-probing all dependencies from `web/diag_checks.json`, `Tab`/touch diagnostics overlay (C12), 30 s idle demo mode (C13), editor-first DataAsset config (C9/C10).
- Models and behaviours come from UNITE in `PoPunkouterSoftware` (`docs/unite/RULES.md`). Deployed models and brains are copied into this repo (`unite/models/<id>/`, `unite/brains/<brain>/`) by Step 6 and run from there, never from `../PoPunkouterSoftware` (R26/R27, 2026-12-08); never invent a missing creature contract.
