# Agent guide — PoRaceUnreal

PoRaceUnreal is an Unreal Engine 5.9 / MuJoCo 4.2.0 watch-only 8-player RL racing sim with a static web showcase (`/`, `/viewer`, `/diag`). MuJoCo is the sole physics authority; Chaos never simulates racers or track elements.

## Fast Rules
- **No training here.** UNITE v4 models/brains (`unitree_r1_a5`, `go2`, `audience_worm3`) are authored only in `PoPunkouterSoftware` and exported to `unite/brains/`. Never hand-edit `contracts.lock.json`, `RaceContract.gen.h`, or `Source/PoRaceUnreal/Unite/*.gen.h`.
- **100% RL control:** No canned locomotion animations. Attract mode activates after 30 s idle.
- **Git:** Work on `master` only. Do not commit, push, or deploy unless asked. Run one `UnrealEditor` instance at a time.
- **Fast loop:** Skip running test suites and formatters after code edits unless requested. Reply with a **TL;DR (≤20 words)** when over 100 words, plus **3 follow-up questions**.

## Fast Build & Restart
- **Compile UE 5.9:** `& "C:\Users\punko\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" PoRaceUnrealEditor Win64 Development -Project="$PWD\PoRaceUnreal.uproject" -WaitMutex -NoHotReloadFromIDE`
- **Restart UE scene:** `UnrealEditor.exe PoRaceUnreal.uproject -game -windowed -ResX=1280 -ResY=720 -AutoStart=1`
- **Rebuild web showcase:** `uv run python web/build.py`
- **Regen contracts:** `uv run --no-project --python 3.12 --with mujoco==4.2.0 --with numpy python tools/racesim/contract.py`
- **Refs:** `docs/PRD.md`, `docs/spec.md`, `docs/AGENTS_REFERENCE.md`.
