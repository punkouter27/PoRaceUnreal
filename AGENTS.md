# Agent guide — PoRaceUnreal

PoRaceUnreal is an Unreal Engine 5.8 / MuJoCo 4.1.0 RL racing simulation with a static web showcase (`/`, `/viewer`, `/diag`). MuJoCo is the sole physics authority; Unreal renders and presents the simulation (Chaos never simulates racers or track elements).

## Core rules

- **No training in this repo.** Every UNITE model and brain is trained **strictly through the PoPunkouterSoftware UNITE web UI (`/global/home`, `/global/factory`)** — never via raw CLI `unite_train.py` and never in this repo (owner rule 2026-12-03, reinforced 2026-12-28). This repo only consumes finished brains (packaged in `unite/brains/<brain>/` via Step 6 "Export to repo" per `unite.app.json`) and never trains, edits, or promotes policies.
- **UNITE rules:** Follow `../PoPunkouterSoftware/unite/RULES.md` and `../PoPunkouterSoftware/unite/docs/AGENTS-SECTION.md`. Deployed UNITE models and brains are physically copied into this repo by PoPunkouterSoftware Step 6 only; never hand-edit copies or import UNITE code. If a creature has no contract, stop and report it (R28).
- **Shipped brains:** Only UNITE v4 trained models and verified portable release brains are present in this repo: `unitree_r1_a5`, `go2`, and `audience_worm3`, locked in `contracts.lock.json`, generated under `Source/PoRaceUnreal/Unite/`, and packaged in `unite/brains/`. All non-UNITE models (`g1`, `grandma`, `matt`, `stroller`, legacy `data/assets/go2/`, and `data/models/unity_flat/`) have been removed.
- **Contracts:** Regenerate `Source/PoRaceUnreal/RaceContract.gen.h` and fingerprints via `tools/racesim/contract.py` (`--check` must pass); never hand-edit generated files.
- **Git & concurrency:** Work on `master`; do not commit, push, or deploy unless asked. Run one UnrealEditor or headless browser at a time; stage only touched files.
- **Agent rules:** Only run tests related to recently changed functionality — never run ALL tests. Always ask 3 follow-up questions on the work just done. Any answer over 100 words must include a simple TL;DR of 20 words or less.

## Quick verify & reference

- `ruff check .`, `ruff format --check .`, `python -m pytest <changed>`, `python web/build.py --check`, `powershell -File Scripts\verify_all.ps1 -Unreal`.
- Full reference: `docs/AGENTS_REFERENCE.md`, `docs/spec.md`, `docs/PRD.md`, `docs/tasks/plan.md`.
