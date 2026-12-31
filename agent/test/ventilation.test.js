// The Ventilation object, in the engine itself. The rates are round numbers for the test, not those of the standard.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { callEngine } from "../src/catalog.js";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { unitMistakes } from "../src/plan.js";

const OUT = ["flow", "position", "designFlow", "areaFlow", "ready"];
const vent = (slots, events = []) => callEngine("run", { duration: 2, every: 1, events, watch: OUT.map(s => [1, s]),
  program: { scan_ms: 50, objects: [{ id: 1, type: "Ventilation", name: "V", slots }], links: [] } }).samples.at(-1);
const is = (slots, want, what) => vent(slots).forEach((v, i) => assert.ok(Math.abs(v - want[i]) < 0.01, `${what}: ${OUT[i]} is ${v}, want ${want[i]}`));
const room = { area: 100, people: 10, perPerson: 4, perArea: 0.5, ez: 0.8, designPos: 45 };       // (40 + 50) / 0.8 = 112.5, area alone 62.5
const co2 = { ...room, areaPos: 15, co2Low: 600, co2High: 1000 };

test("the airflow of a zone, worked by hand", () => {
  is(room, [112.5, 45, 112.5, 62.5, 0], "metric");
  is({ area: 1000, people: 20, perPerson: 8, perArea: 0.1, ez: 1, imperial: true, measured: true }, [260, 20, 260, 100, 1], "imperial");
  is({ ...room, givenFlow: 300, measured: true }, [300, 45, 300, 62.5, 1], "an airflow given by the engineer");
  is({ ...room, givenFlow: 50 }, [50, 45, 50, 50, 0], "given, below the area part");
  is({ ...room, occupied: false }, [0, 0, 112.5, 62.5, 0], "nobody there");
});
test("CO2 moves airflow and damper between the area part and the full design", () => {
  for (const [ppm, flow, pos] of [[450, 62.5, 15], [600, 62.5, 15], [700, 75, 22.5], [800, 87.5, 30], [1000, 112.5, 45], [1900, 112.5, 45]])
    is({ ...co2, co2: ppm }, [flow, pos, 112.5, 62.5, 0], ppm + " ppm");
  is({ ...co2, co2: 500, areaPos: 0 }, [62.5, 45, 112.5, 62.5, 0], "a position that was not measured is not reduced");
  is({ co2: 500, co2Low: 600, co2High: 1000, designPos: 60, areaPos: 20 }, [0, 20, 0, 0, 0], "positions without airflows");
});
test("anything doubtful gives the full design airflow", () => {
  for (const [what, slots] of Object.entries({ "failed sensor": { co2: 500, co2OK: false }, "no reading": { co2: 0 }, "limits the wrong way round": { co2: 500, co2Low: 1000, co2High: 600 }, "no limits": { co2: 500, co2Low: 0, co2High: 0 } }))
    is({ ...co2, ...slots }, [112.5, 45, 112.5, 62.5, 0], what);
  is({ ...co2, perArea: 0, co2: 500 }, [50, 15, 50, 50, 0], "no known area part");
  is({ ...room, ez: 0 }, [90, 45, 90, 50, 0], "ez 0 counts as 1");
  is({ ...room, designPos: 140, area: -5 }, [50, 100, 50, 50, 0], "limits");
  assert.equal(vent({ ...co2, co2: 500 }, [{ t: 1, slot: [1, "co2OK", false] }])[1], 45, "while running");
});
test("the checks say what the engineer and the balancing contractor still have to do", () => {
  const check = (set, more = []) => checkDraft(applyEdits(emptyDraft(), [{ op: "add", name: "S", type: "UniversalInput", set: { ch: 1, sigType: 4, scaleHigh: 2000, units: 96 } }, { op: "add", name: "C", type: "UniversalContact", set: { ch: 2 } },
    { op: "add", name: "V", type: "Ventilation", set: { occupied: "@C", ...set } }, { op: "add", name: "D", type: "BoardAnalogOutput", set: { ch: 1, in16: "@V.position" } }, ...more]).draft);
  assert.match(check({}).warnings.join(), /V: outdoor air is not set up yet: the engineer must.*; the balancing contractor must/);
  assert.doesNotMatch(check({ ...room, measured: true }).warnings.join(), /not set up/);
  assert.match(check({ occupied: true }).warnings.join(), /asks for outdoor air at all times/);
  assert.match(check({ co2Low: 600, co2High: 1000 }).errors.join(), /no sensor on co2/);
  assert.match(check({ co2Low: 1000, co2High: 600, co2: "@S" }).errors.join(), /co2High above it/);
  assert.match(check({ co2: "@S" }).warnings.join(), /does nothing/);
  assert.match(check({ co2Low: 600, co2High: 1000, co2: "@S" }).warnings.join(), /co2OK is not wired.*areaPos is 0/);
  assert.match(check({ ez: 0, area: -1 }).errors.join(), /area must not.*ez must be/);
  const d = applyEdits(emptyDraft(), [{ op: "add", name: "V", type: "Ventilation", set: { imperial: true } }]).draft;
  assert.match(unitMistakes(d, "metric").V, /set imperial to false/); assert.deepEqual(unitMistakes(d, "imperial"), {});
});
