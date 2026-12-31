// The Psychrometric object, in the engine itself. Reference values: PsychroLib 2.5 (ASHRAE Handbook - Fundamentals).
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { callEngine } from "../src/catalog.js";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { unitMistakes } from "../src/plan.js";

const OUT = ["dewPoint", "wetBulb", "enthalpy", "humRatio", "density", "fault"];
const air = (temp, rh, imperial = false, altitude = 0, events = []) => callEngine("run", { duration: 2, every: 1, events, watch: OUT.map(s => [1, s]),
  program: { scan_ms: 50, objects: [{ id: 1, type: "Psychrometric", name: "Air", slots: { temp, rh, imperial, altitude } }], links: [] } }).samples.at(-1);
const near = (got, want, by, what) => assert.ok(Math.abs(got - want) <= by, `${what}: ${got}, want ${want}`);

//  imperial, temp, rh, altitude, dew point, wet bulb, enthalpy, humidity ratio, density
const REF = [
  [false, 24, 50, 0, 12.946, 17.068, 47.815, 9.299, 1.18133],
  [false, 35, 40, 0, 19.385, 23.934, 71.473, 14.132, 1.13592],
  [false, -10, 80, 0, -12.490, -10.648, -6.885, 1.279, 1.34039],
  [false, 30, 60, 1600, 21.388, 23.496, 80.210, 19.567, 0.94879],
  [true, 75, 50, 0, 55.120, 62.552, 28.107, 64.650, 0.07378],
  [true, 95, 40, 0, 66.892, 75.076, 38.390, 98.921, 0.07091],
  [true, 14, 80, 0, 9.519, 12.832, 4.725, 8.952, 0.08368],
  [true, 86, 60, 5000, 70.498, 74.317, 41.942, 135.657, 0.05979],
];
test("moist air agrees with the reference, metric and imperial, with the altitude", () => {
  for (const [ip, t, rh, z, ...want] of REF) {
    const got = air(t, rh, ip, z);
    want.forEach((w, i) => near(got[i], w, [0.02, 0.05, 0.02, 0.02, 0.0001][i], `${OUT[i]} at ${t}, ${rh} %, ${z}, ${ip ? "imperial" : "metric"}`));
    assert.ok(!got[5]);
  }
});
test("metric and imperial describe the same air", () => {
  const m = air(30, 60, false, 1524), i = air(86, 60, true, 5000);
  near(i[0], m[0] * 1.8 + 32, 0.01, "dew point"); near(i[1], m[1] * 1.8 + 32, 0.05, "wet bulb"); near(i[3], m[3] * 7, 0.05, "humidity ratio"); near(i[4], m[4] * 0.062428, 1e-4, "density");
});
test("saturated air: dew point, wet bulb and temperature are the same", () => { for (const t of [-20, 0, 25]) { const a = air(t, 100); near(a[0], t, 0.01, "dew"); near(a[1], t, 0.01, "wet"); } });
test("a humidity sensor slightly past its ends is limited; nonsense is a fault and the outputs hold", () => {
  assert.deepEqual(air(24, 104), air(24, 100)); assert.deepEqual(air(24, -3), air(24, 1));
  const ok = air(24, 50);
  for (const [slot, v] of [["temp", 200], ["temp", -80], ["rh", 150], ["rh", -20], ["altitude", 9000]])
    assert.deepEqual(air(24, 50, false, 0, [{ t: 1, slot: [1, slot, v] }]), [...ok.slice(0, 5), 1], slot);
  assert.deepEqual(air(200, 50, false, 0, [{ t: 1, slot: [1, "temp", 24] }]), ok, "recovers");
});
test("changing the units or the altitude while it runs counts at once", () => {
  assert.deepEqual(air(75, 50, false, 0, [{ t: 1, slot: [1, "imperial", true] }]), air(75, 50, true));
  assert.deepEqual(air(24, 50, false, 0, [{ t: 1, slot: [1, "altitude", 1600] }]), air(24, 50, false, 1600));
});
test("the AI's program: units must match, altitude must be possible, and the main output must be named", () => {
  const add = set => applyEdits(emptyDraft(), [{ op: "add", name: "Air", type: "Psychrometric", set }]);
  const { draft } = add({ imperial: true, altitude: 5000 });
  assert.match(unitMistakes(draft, "metric").Air, /set imperial to false/); assert.deepEqual(unitMistakes(draft, "imperial"), {});
  assert.deepEqual(checkDraft(draft).errors, []);
  assert.match(checkDraft(add({ altitude: 6000 }).draft).errors.join(), /altitude must be -500 to 5000 m/);
  assert.match(applyEdits(draft, [{ op: "add", name: "H", type: "Hysteresis", set: { in: "@Air" } }]).errors.join(), /Air/);
});
