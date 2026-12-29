// node --test web/race.test.mjs  (run by tests/test_web_build.py locally and in CI)
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import {
  SLOT_COLORS,
  buildTrackGeometry,
  composeRaceXml,
  computeTactic,
  detectOvertakes,
  gridPoses,
  lanePoint,
  quickStartLineup,
  safeSpawnLane,
  createRng,
} from "./sim_core.js";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

test("quickStartLineup refuses 0 eligible racers and fills 8 distinct-first", () => {
  assert.throws(() => quickStartLineup([], 8), /no eligible/);
  const two = [
    { name: "go2_walk_v2", creature: "go2", skill: "walk", eligibleForRace: true, getupBrain: null },
    { name: "r1_walk_v12_portable", creature: "unitree_r1_a5", skill: "walk", eligibleForRace: true, getupBrain: null },
    { name: "audience_worm3_crawl_patrol_v1", creature: "audience_worm3", skill: "crawl_patrol", eligibleForRace: false },
  ];
  const slots = quickStartLineup(two, 8);
  assert.equal(slots.length, 8);
  assert.equal(slots[0].brain, "go2_walk_v2");
  assert.equal(slots[1].brain, "r1_walk_v12_portable");
  assert.equal(slots[2].brain, "go2_walk_v2");
  assert.equal(new Set(slots.map((s) => s.label)).size, 8);
  assert.equal(SLOT_COLORS.length, 8);
});

test("gridPoses gives 8 staggered slots with >= 0.55 m clearance inside rails", () => {
  for (const tid of ["planar_sprint", "flat_oval"]) {
    const raw = JSON.parse(fs.readFileSync(path.join(ROOT, "data", "tracks", `${tid}.json`), "utf-8"));
    const g = buildTrackGeometry(raw);
    const poses = gridPoses(raw, 8);
    assert.equal(poses.length, 8);
    const pts = poses.map(([sOff, lat]) => {
      assert.ok(Math.abs(lat) <= raw.halfWidth - 0.45 + 1e-9);
      return lanePoint(g, sOff, lat).p;
    });
    for (let i = 0; i < pts.length; i++) {
      for (let j = i + 1; j < pts.length; j++) {
        const d = Math.hypot(pts[i][0] - pts[j][0], pts[i][1] - pts[j][1]);
        assert.ok(d >= 0.55, `${tid}: slots ${i} and ${j} only ${d.toFixed(3)} m apart`);
      }
    }
  }
});

test("composeRaceXml stamps 8 slots and 2 sideline audience_worm3 spectators", () => {
  const rosterPath = path.join(ROOT, "web", "dist", "data", "roster.gen.json");
  if (!fs.existsSync(rosterPath)) return; // verified explicitly by pytest tmp_path build
  const roster = JSON.parse(fs.readFileSync(rosterPath, "utf-8"));
  const slots = quickStartLineup(roster.packages, 8);
  const xml = composeRaceXml(roster.tracks[0], slots, roster.models, { includeAudience: true });
  for (let i = 0; i < 8; i++) assert.ok(xml.includes(`slot${i}_`));
  assert.ok(xml.includes("worm0_"));
  assert.ok(xml.includes("worm1_"));
});

test("computeTactic supports pass, avoid, predictive TTC overtake, and detectOvertakes hysteresis", () => {
  const mk = (label, distance, lateral, speed, state = "RACING", aggression = 0.2) => ({
    label,
    distance,
    lateral,
    speed,
    state,
    aggression,
    finishTime: -1,
    offset: 0,
    passing: -1,
    intent: "",
    width: 0.35,
  });
  const passEntries = [mk("A", 10, 0, 1.5), mk("B", 11.5, 0.1, 1.1)];
  const latPass = computeTactic(passEntries, 0, 0, 1.5, false);
  assert.equal(passEntries[0].intent, "PASS R");
  assert.ok(latPass < 0);

  const avoidEntries = [mk("A", 10, 0, 1.5), mk("B", 14, 0.5, 1.6, "FALLEN")];
  computeTactic(avoidEntries, 0, 0, 1.5, false);
  assert.equal(avoidEntries[0].intent, "AVOID");

  const ttcEntries = [mk("A", 10, 0, 2.2), mk("B", 13.2, 0.05, 0.2)]; // TTC = 3.2 / 2.0? No, 3.2 > 2.5, TTC = 1.6; put at 11.7 -> 3.0m? Wait 12.8 -> TTC = 0.8s
  ttcEntries[1].distance = 12.8;
  ttcEntries[0].speed = 3.8; // ds=2.8 (>2.5 baseline), rel=3.6, TTC=0.77s (<0.9)
  computeTactic(ttcEntries, 0, 0, 1.8, true);
  assert.match(ttcEntries[0].intent, /^TTC PASS/);

  const ahead = new Map();
  const ovEntries = [mk("P1", 10, 0, 1.5), mk("P2", 10.5, 0.8, 1.2)];
  assert.equal(detectOvertakes(ovEntries, ahead, 1.0).length, 0);
  ovEntries[0].distance = 11.0;
  const evs = detectOvertakes(ovEntries, ahead, 2.0);
  assert.equal(evs.length, 1);
  assert.equal(evs[0].type, "pass");
});

test("safeSpawnLane avoids occupied track lanes and createRng is deterministic", () => {
  const entries = [
    { lane: 0.0, distance: 10.0, lateral: 0.0, finishTime: -1 },
    { lane: 0.7, distance: 10.2, lateral: 0.05, finishTime: -1 },
    { lane: -0.7, distance: 10.1, lateral: 1.0, finishTime: -1 },
  ];
  const lane = safeSpawnLane(entries, 0, 10.0, 1.65);
  assert.ok(lane < -0.5, `expected clear negative lane, got ${lane}`);

  const a = createRng(42);
  const b = createRng(42);
  assert.deepEqual(
    [a.uniform(), a.uniform(), a.uniform()],
    [b.uniform(), b.uniform(), b.uniform()],
  );
});
