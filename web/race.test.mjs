// node --test web/race.test.mjs  (run by tests/test_web_build.py locally and in CI)
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { SLOT_COLORS, buildTrackGeometry, composeRaceXml, gridPoses, lanePoint, quickStartLineup } from "./sim_core.js";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

test("quickStartLineup refuses 0 eligible racers and fills 8 distinct-first", () => {
  assert.throws(() => quickStartLineup([], 8), /no eligible/);
  const two = [
    { name: "go2_walk_v1", creature: "go2", skill: "walk", eligibleForRace: true, getupBrain: null },
    { name: "r1_walk_v12_portable", creature: "unitree_r1_a5", skill: "walk", eligibleForRace: true, getupBrain: null },
    { name: "audience_worm3_crawl_patrol_v1", creature: "audience_worm3", skill: "crawl_patrol", eligibleForRace: false },
  ];
  const slots = quickStartLineup(two, 8);
  assert.equal(slots.length, 8);
  assert.equal(slots[0].brain, "go2_walk_v1");
  assert.equal(slots[1].brain, "r1_walk_v12_portable");
  assert.equal(slots[2].brain, "go2_walk_v1");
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
