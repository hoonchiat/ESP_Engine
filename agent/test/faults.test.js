// AirFaults, worked by hand. The recipes with it: faults-*.test.js
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { callEngine } from "../src/catalog.js";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { NAMES } from "./unit.js";

// Both valves closed, 20 % outdoor air of 10 C into 24 C: 21.2 C mixed, 1 K from the fan
const well = { supply: 22.2, mixed: 21.2, ret: 24, outdoor: 10, supplySP: 22, damper: 20 };
const run = (slots, seconds, events = [], scan = 500) => { const r = callEngine("run", { duration: seconds, every: 60, events, watch: [...NAMES, "any", "code"].map(s => [1, s]),
  program: { scan_ms: scan, objects: [{ id: 1, type: "AirFaults", name: "T", slots: { ...well, ...slots } }], links: [] } }); assert.ok(r.ok && !r.eventError, r.error || r.eventError); return r.samples; };
const found = row => NAMES.filter((_, i) => row[i]).join(" ");
const HOUR = 3600;

test("each condition, after 30 minutes of settling and 30 minutes of delay", () => {
  const cases = [["", {}], ["sensors", { mixed: 5, supply: 6, supplySP: 6 }], ["sensors", { mixed: 30, supply: 31, supplySP: 31 }],
    ["coolLeak", { supply: 18.5, supplySP: 18 }], ["heatLeak", { supply: 26, supplySP: 25 }],
    ["noHeat", { heat: 50, supply: 18, supplySP: 20 }], ["noHeat", { heat: 100, supply: 25, supplySP: 30 }], ["", { heat: 100, supply: 29.5, supplySP: 30 }],
    ["noCool", { cool: 50, supply: 26.5, supplySP: 25 }], ["noCool", { cool: 100, supply: 18, supplySP: 13 }], ["", { cool: 100, supply: 13.5, supplySP: 13 }],
    ["noHeat", { heat: 100, follow: 0 }], ["", { heat: 100, supply: 32, follow: 0 }], ["noCool", { cool: 100, follow: 0 }], ["", { cool: 100, supply: 14, follow: 0 }],
    ["both", { heat: 40, cool: 40 }], ["offSetpoint", { cool: 50, supply: 17, supplySP: 13 }], ["", { cool: 50, supply: 17, supplySP: 13, follow: 0 }],
    ["economizer", { mixed: 13, supply: 14, supplySP: 14 }],                                   // 79 % outdoor air at 20 %
    ["economizer", { damper: 80, mixed: 23, supply: 24, supplySP: 24 }], ["", { damper: 60, mixed: 12, supply: 13, supplySP: 13 }],
    ["economizer", { damper: 100, mixed: 21.2 }], ["", { damper: 100, mixed: 11, supply: 12, supplySP: 12 }],
    ["economizer", { damper: 20, cool: 50, supply: 13, supplySP: 13, econOK: true }], ["", { damper: 20, cool: 50, supply: 13, supplySP: 13 }],
    ["", { outdoor: 20, mixed: 20.5, supply: 21.5 }]];                                          // too little difference to judge the damper
  for (const [want, slots] of cases) {
    const s = run(slots, 2 * HOUR), label = JSON.stringify(slots);
    assert.equal(found(s[59]), "", "too early: " + label);
    assert.equal(found(s[62]), want, label); assert.equal(found(s.at(-1)), want, label);
    assert.deepEqual(s.at(-1).slice(8), [want ? 1 : 0, NAMES.indexOf(want) + 1], label);
  }
});
test("in degrees F", () => {
  const f = { supply: 72, mixed: 70.2, ret: 75.2, outdoor: 50, supplySP: 71.6, fanRise: 2, supplyErr: 2, mixedErr: 5, outdoorErr: 2, minDiff: 10, follow: 5 };
  assert.equal(found(run(f, 2 * HOUR).at(-1)), ""); assert.equal(found(run({ ...f, supply: 65, supplySP: 65 }, 2 * HOUR).at(-1)), "coolLeak");
});
test("it waits after a start, a new mode and a failed sensor, holds its alarms meanwhile, and ends them by itself or by a reset", () => {
  const ev = (t, slot, v) => ({ t: t * 60, slot: [1, slot, v] }), bad = { supply: 18.5, supplySP: 18 };
  let s = run(bad, 4 * HOUR, [ev(50, "mode", 2), ev(130, "enable", false), ev(140, "enable", true), ev(180, "supply", 22.2), ev(180, "supplySP", 22)]);
  assert.deepEqual([108, 112, 135, 165, 182, 186].map(m => !!s[m][1]), [false, true, true, true, true, false]);
  s = run(bad, 2 * HOUR, [ev(40, "sensorBad", true), ev(70, "sensorBad", false)]);
  assert.deepEqual([89, 92].map(m => !!s[m][1]), [false, true]);
  s = run(bad, 3 * HOUR, [ev(70, "reset", true), ev(71, "reset", false)]);
  assert.deepEqual([65, 72, 100, 103].map(m => !!s[m][1]), [true, false, false, true]);
});
test("one false reading neither starts nor ends an alarm; faults can be ignored; the delays can be 0", () => {
  const good = { supply: 22.2 }, ev = []; for (let m = 35; m < 120; m += 10) ev.push({ t: m * 60, slot: [1, "supply", good.supply] }, { t: m * 60 + 30, slot: [1, "supply", 18.5] });
  const s = run({ supply: 18.5, supplySP: 18 }, 3 * HOUR, ev); assert.ok(!s[60][1] && s[140][1]);
  const two = { heat: 40, cool: 40, mixed: 5, supply: 22 };
  assert.equal(found(run(two, 2 * HOUR).at(-1)), "sensors both"); assert.equal(found(run({ ...two, ignore: 1 }, 2 * HOUR).at(-1)), "both"); assert.equal(found(run({ ...two, ignore: 61 }, 2 * HOUR).at(-1)), "");
  assert.equal(found(run({ supply: 18.5, supplySP: 18, modeMin: 0, delayMin: 0 }, 120)[1]), "coolLeak");
  for (const scan of [10, 50, 1000, 30000]) { const r = run({ supply: 18.5, supplySP: 18, modeMin: 2, delayMin: 3 }, 480, [], scan); assert.ok(!r[4][1] && r[6][1], scan + " ms"); }
});
test("the checks catch what cannot work", () => {
  const says = set => { const c = checkDraft(applyEdits(emptyDraft(), [{ op: "add", name: "S", type: "UniversalInput", set: { ch: 1 } }, { op: "add", name: "F", type: "AirFaults", set }]).draft); return c.errors.concat(c.warnings).join("\n"); };
  assert.match(says({}), /F: wire supply, mixed, ret, outdoor/); assert.match(says({ supply: "@S" }), /supplySP is not wired/);
  assert.match(says({ delayMin: -1 }), /delayMin and modeMin/);
  for (const ignore of [64, 9, 101, 22, 1.5]) assert.match(says({ ignore }), /it is not a bit mask/, ignore); assert.match(says({ ignore: 28 }), /never reports 2 coolLeak, 8 economizer/); assert.doesNotMatch(says({}), /never reports|bit mask/);
  assert.match(says({}), /nothing uses any/);
});

