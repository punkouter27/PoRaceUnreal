# PoRace — Product Requirements Document

Status: Approved, 2026-12-27. This document describes product requirements only and excludes implementation details. Technical design lives in `docs/spec.md`; delivery order lives in `docs/tasks/plan.md`.

## 1. Executive Summary & Vision

**Problem.** Conventional racing games rely on scripted animation rather than genuine physical skill, while standalone robotics locomotion demonstrations lack competition, stakes, and an accessible broadcast format.

**Vision.** PoRace is a **watch-only, 8-player physical racing show** powered exclusively by verified, pre-trained agent packages deployed from a shared creature-and-behavior catalog. Every racer moves solely through its own learned locomotion and fall-recovery behaviors under real-Earth physics—never steered by a player and never animated. Viewers open the app on **landscape web** or **portrait mobile**, quickly assemble an 8-racer lineup (or press **Quick Start**), and watch a live 8-player race from start to finish.

**Core Value Propositions.**
- **Drop-in roster growth:** Deploying a new verified agent package automatically makes that agent available in the race roster without manual menu rework.
- **Instant 8-player spectacle:** A clean picker lets viewers fill 8 racing slots and choose a track in seconds—or launch immediately with one-tap **Quick Start** (automatically duplicating available racing agents when fewer than 8 distinct agents exist).
- **Authentic physical drama:** Racers run, jostle, stumble, **stand themselves back up when they fall**, and battle for 1st–8th place purely through learned control.
- **Same experience everywhere:** Landscape web and portrait mobile deliver the exact same pick-and-watch 8-player racing loop, including unattended attract mode.

## 2. User Personas & Target Segments

| Persona | Profile | Core Goals | Key Frustrations |
|---|---|---|---|
| **The Spectator** | Casual viewer on a phone (portrait) or browser (landscape) | Pick 8 racers and a track—or tap Quick Start—and watch an exciting race right away | Cluttered menus, slow setup, unreadable standings, broken or stuck racers |
| **The Agent Curator (Owner)** | Deploys newly trained creature packages into the app | Drop a finished package into the app and immediately see it eligible to race, knowing non-racing or invalid packages are safely kept off the grid | Manual wiring for every new creature, untrained or non-running agents sneaking onto the grid |
| **The Unattended Screen** | Kiosk, stream, or second monitor running hands-free | Automatically run continuous 8-player races whenever nobody interacts for 30 seconds | Menus that sit idle forever, races that never finish when a racer falls |

## 3. Epics & Prioritized User Stories

Priority: **P0** = required for the core verified release; **P1** = immediate polish on top of the core loop.

### Epic 1 — Automatic Roster & Package Eligibility

- **US-1.1 (P0):** *As an Agent Curator, I want newly deployed agent packages to appear automatically in the app's roster, so that adding a new creature requires no manual menu rework.*
  - **Acceptance Criteria:**
    - Every valid deployed package is discovered at launch.
    - Packages carrying a verified running or walking locomotion behavior appear as eligible racing agents.
    - Packages carrying only non-racing behaviors (such as sideline patrol) are excluded from the 8 racing slots and placed as sideline spectators where applicable.
    - Invalid or mismatched packages are rejected with a clear status reason and never enter a race.

- **US-1.2 (P0):** *As a Spectator, I want the app to require at least one running-capable agent before racing, so that a race never starts with immobile bodies.*
  - **Acceptance Criteria:**
    - If zero eligible running agents exist, both **Start** and **Quick Start** are disabled with a clear explanation.
    - If 1–7 distinct eligible running agents exist, the app allows duplicating them across the 8 slots with distinct display colors and labels (such as numbered or color-coded entries).

### Epic 2 — Fast 8-Slot Main Menu & Quick Start

- **US-2.1 (P0):** *As a Spectator, I want an easy main menu where I can choose the racers in all 8 slots and select the map, so that I can build custom matchups quickly.*
  - **Acceptance Criteria:**
    - Main menu displays **8 selectable racer slots** (each assignable to any eligible running agent, duplicates allowed), a **map/track selector**, and **lap count** (1–5 on closed-loop tracks).
    - Each of the 8 slots displays its assigned agent name and distinct color.
    - Layout adapts cleanly to **landscape** (web) and **portrait** (mobile) with no page-level scrolling and touch-friendly controls.

- **US-2.2 (P0):** *As a Spectator, I want a one-tap Quick Start button, so that I can jump straight into an 8-player race without configuring every slot.*
  - **Acceptance Criteria:**
    - Pressing **Quick Start** auto-populates all 8 slots—using every distinct eligible running agent first, then duplicating as needed to fill all 8—selects an eligible map, and starts the race immediately.

### Epic 3 — Live 8-Player Physical Race & Fall Recovery

- **US-3.1 (P0):** *As a Spectator, I want 8 physically simulated racers to start cleanly and race to the finish under real-Earth physics, so that every outcome is earned.*
  - **Acceptance Criteria:**
    - All 8 racers line up cleanly on the starting grid without overlapping or clipping.
    - A 3-second countdown runs before forward movement begins.
    - Each racer runs its own learned locomotion behavior; no racer is steered by the viewer or animated.
    - Every race supports reproducible seeding and fresh variation across rematches.

- **US-3.2 (P0):** *As a Spectator, I want fallen racers to use a trained stand-up behavior to recover on their own, so that falls create dramatic comebacks instead of dead stops.*
  - **Acceptance Criteria:**
    - When a racer tips or falls, it switches automatically from its running behavior to its trained stand-up/recovery behavior.
    - Once upright and stabilized, it transitions back to its running behavior and continues racing.
    - If a racer cannot recover within 5 seconds, stalls for 10 seconds, or leaves track bounds, it safely resets to its last checkpoint so races never deadlock.

- **US-3.3 (P1):** *As a Spectator, I want racers to pass slower or fallen opponents and observe a yellow flag during pile-ups, so that 8-player fields stay competitive.*
  - **Acceptance Criteria:**
    - Racers adjust lanes to overtake slower or downed competitors within track boundaries.
    - When 2 or more racers are down simultaneously, leaders ease pace briefly under a yellow-flag indicator.

### Epic 4 — Live Broadcast View, Post-Race Results & Attract Mode

- **US-4.1 (P0):** *As a Spectator, I want live 1st–8th standings, timing, camera switching, and pause during the race, so that I can follow all 8 racers effortlessly.*
  - **Acceptance Criteria:**
    - Live leaderboard displays all **8 racers (1st–8th)** with distinct colors, positions, and status (running, recovering, finished, or DNF).
    - Race clock and lap counter update continuously.
    - Viewers can switch camera modes (auto-chase, follow, orbit, overview) and pause/resume without altering race outcomes.

- **US-4.2 (P0):** *As a Spectator, I want a clear 8-place results card when the race ends, so that I can see who won and launch another race in one tap.*
  - **Acceptance Criteria:**
    - Once all racers finish (or the post-winner finish window or time cap expires), a full **1st–8th results card** appears showing finish times or DNF distances.
    - One-tap buttons provide **Rematch**, **Next Track**, and **Main Menu**.

- **US-4.3 (P0):** *As an Unattended Screen, I want an automatic attract mode after 30 seconds of menu inactivity, so that the app runs continuous 8-player races on its own.*
  - **Acceptance Criteria:**
    - After **30 seconds** without input on the main menu, the app automatically triggers **Quick Start** (8 racers + eligible track) and cycles cleanly from race to race.
    - Any tap, click, or key press exits attract mode and returns control to the viewer.

### Epic 5 — Landscape Web & Portrait Mobile Parity

- **US-5.1 (P0):** *As a Spectator, I want the landscape web app and the portrait mobile app to offer the same core features, so that I get the full 8-player pick-and-watch experience on either device.*
  - **Acceptance Criteria:**
    - Both landscape web and portrait mobile support: dynamic roster discovery, 8-slot main menu and map picker, Quick Start, live 8-player racing with fall recovery, live 1st–8th standings, camera switching, pause, 8-place results card, and 30-second attract mode.
    - Build date/version stamp is visible in the bottom-right corner on both.

## 4. Core Workflows & State Machines

### 4.1 Application Session State Machine

```text
Launch -> Discover Deployed Packages -> Main Menu (8-slot picker, map, Quick Start)
                                            |   ^
                       (30 s idle)          |   | (any input / Main Menu)
                       +--------------------+   |
                       v                        |
                 Attract Mode --(Quick Start)---+--> Pre-Race Intro / 3 s Countdown
                 (cycles races)                 |              |
                                                |              v
                                                |     Live 8-Player Race <--> Paused
                                                |     (Running <--> Yellow Flag)
                                                |              |
                                                |     (All finished or window/cap)
                                                |              v
                                                +--- 8-Place Results Card
                                                       |- Rematch ----> Countdown
                                                       +- Next Track -> Countdown
```

### 4.2 Per-Racer Control State Machine

```text
Gridded -> Running (Locomotion Behavior)
              |   ^
    (fallen)  |   | (upright & stable)
              v   |
           Recovering (Trained Stand-Up Behavior)
              |
    (down > 5 s, stalled > 10 s, or out of bounds)
              v
       Checkpoint Reset -> Running

Running / Recovering -> Finished (crossed final finish line)
Running / Recovering -> DNF      (race called before finishing)
```

## 5. In-Scope vs. Out-of-Scope Boundaries

| In Scope (This Release — MVP) | Out of Scope (Deferred / Future) |
|---|---|
| Watch-only 8-player races using deployed, verified running and stand-up packages | Player steering, manual control, or audience interference (drops, shoves, chat commands) |
| Automatic roster discovery when a new valid package is deployed | Training new agents inside this app (training remains strictly external) |
| Main menu with 8 racer slots (duplicates allowed), map picker, lap count, and one-tap **Quick Start** | Tournaments (16-slot brackets), multi-race seasons, persistent ratings |
| Distinct visual colors and labels for all 8 slots plus sideline non-racing spectators | Commentary captions, picture-in-picture, voiced commentary, instant replays |
| Trained fall-recovery (stand-up) behavior plus 5 s / 10 s safety checkpoint resets | Live real-world weather feeds, rain/wind modifiers |
| Live 1st–8th standings, camera modes, pause, 8-place results card | Network multiplayer, user accounts, sign-in, monetization |
| 30-second idle **Attract Mode** cycling Quick Start races | Banked and steeplechase tracks until deployed agents are certified for them |
| Functional parity across **landscape web** and **portrait mobile** | — |

## 6. Business Rules & Data Invariants

- **BR-1 (Watch-Only Physical Authority):** All racer motion comes exclusively from real-Earth physical simulation driven by deployed learned behaviors; zero animation blending and zero viewer steering.
- **BR-2 (Minimum Locomotion Gate):** A race cannot start unless at least **1** deployed agent has a verified running or walking locomotion behavior.
- **BR-3 (8-Slot Lineup & Duplication):** Every Quick Start race fills all **8** slots—including every distinct eligible racing agent at least once before duplicating agents as needed. Duplicate racers must receive distinct colors and labels so all 8 are visually distinguishable (including for color-blind viewers).
- **BR-4 (Sideline Isolation):** Deployed agents without a racing locomotion behavior (such as sideline crowd patrol) never enter the 8 racing slots and never interfere with the track surface.
- **BR-5 (Fall Recovery & Guaranteed Finish):** Fallen racers attempt trained stand-up recovery first; if still down past 5 s, stalled past 10 s, or out of bounds, they reset to their last checkpoint (never ahead of it). Races end when all 8 finish or when the post-winner finish window or maximum race limit expires.
- **BR-6 (Non-Interfering Controls):** Camera changes, pausing, and display quality adjustments never alter physics or race outcomes.
- **BR-7 (Package Verification):** Every deployed package is verified for integrity and compatibility before loading; corrupted or incompatible packages are refused cleanly with a visible status message.
- **BR-8 (Platform Parity & Responsive Fit):** Landscape web and portrait mobile provide the same 8-player pick-and-watch flow, with no page-level scrolling on the main menu and a visible version/date stamp in the bottom-right corner.
