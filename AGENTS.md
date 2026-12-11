# Agent guide — PoRaceUnreal

PoRaceUnreal is an Unreal Engine 5.8 / MuJoCo 4.1.0 RL racing simulation with a static web showcase (`/`, `/viewer`, `/diag`). MuJoCo is the sole physics authority; Unreal renders and presents the simulation (Chaos never simulates racers or track elements).

## Core rules

- **No training in this repo.** Every UNITE model and brain is trained in `../PoPunkouterSoftware/docs/unite` (owner rule 2026-12-03). This repo only consumes finished brains (packaged in `unite/brains/<brain>/` per `unite.app.json`) and never trains, edits, or promotes policies.
- **UNITE rules:** Follow `../PoPunkouterSoftware/docs/unite/RULES.md` and `../PoPunkouterSoftware/docs/unite/docs/AGENTS-SECTION.md`. Deployed UNITE models and brains are physically copied into this repo (`unite/models/<id>/`, `unite/brains/<brain>/`, by PoPunkouterSoftware Step 6 only) and run from those copies, never from `../PoPunkouterSoftware` (UNITE R26/R27, owner 2026-12-08); never hand-edit the copies or import UNITE code. If a creature has no contract, stop and report it (R28).
- **Shipped brains:** All ONNX policies live in `unite/brains/<brain>/` as verified UNITE v3.2 4-file packages, indexed in `agents/registry.json`, with `unitree_r1_a5` locked in `contracts.lock.json` and `Source/PoRaceUnreal/Unite/unitree_r1_a5.gen.h`, and `world.json` inside the training envelope.
- **Contracts:** Regenerate `Source/PoRaceUnreal/RaceContract.gen.h` and fingerprints via `tools/racesim/contract.py` (`--check` must pass); never hand-edit generated files.
- **Git & concurrency:** Work on `master`; do not commit, push, or deploy unless asked. Run one UnrealEditor or headless browser at a time; stage only touched files.
- **Agent rules:** Only run tests related to recently changed functionality — never run ALL tests. Always ask 3 follow-up questions on the work just done. Any answer over 100 words must include a simple TL;DR of 20 words or less.

## Quick verify & reference

- `ruff check .`, `ruff format --check .`, `python -m pytest <changed>`, `python web/build.py --check`, `powershell -File Scripts\verify_all.ps1 -Unreal`.
- Full reference: `docs/AGENTS_REFERENCE.md`, `docs/spec.md`, `docs/PRD.md`, `docs/tasks/plan.md`.
