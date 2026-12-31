// Metric or imperial: who is asked, and that the whole application follows.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { evaluateReply, Session } from "../src/agent.js";
import { ioList, needsUnits, unitsLine, unitsOf } from "../src/plan.js";
import { example, planText, systemText } from "../src/prompt.js";
import { runScenario } from "../src/simulate.js";

const empty = emptyDraft(), sheet = units => applyEdits(emptyDraft(), example("fcu", units).edits).draft;

test("the units of a request are read from its words, then from its values", () => {
  const is = (want, ...list) => { for (const t of list) assert.equal(unitsOf(empty, t), want, t); };
  is("metric", "metric please", "setpoint 23 C", "above 28\u00b0C", "cool to 24 degrees C", "4-20 mA = 0-500 Pa", "0-200 L/s", "Units: metric.");
  is("imperial", "imperial units", "setpoint 74F", "72 \u00b0F", "55 deg F", "0-2000 CFM", "static 1.5 in. w.c.", "1 inch of water", "0-100 psi", "US units", "imperial, the sensor data sheet says 25 C");
  is(null, "4-pipe FCU", "fan coil unit, room sensor 10k type 2 on UI1, fan on DO1", "2 compressors and 2 fans", "CO2 0-2000 ppm", "23 C or 74 F", "metric or imperial?");
});
test("every new application asks, also when the user wants no questions; a change and a script do not", () => {
  for (const t of ["fan coil unit", "FCU, sensor UI1, valve AO1", "AHU, use the usual choices, don't ask"]) assert.ok(needsUnits(empty, t), t);
  for (const t of ["FCU, setpoint 23 C", "FCU\n\n" + unitsLine("imperial"), "write a script that counts"]) assert.ok(!needsUnits(empty, t), t);
  assert.ok(!needsUnits(sheet("metric"), "add a window contact"));
});
test("a sheet keeps its units, unless the user names the others", () => {
  assert.equal(unitsOf(sheet("imperial"), "set it to 23 C"), "imperial");
  assert.equal(unitsOf(sheet("metric"), "a pump at 30 psi"), "metric");
  assert.equal(unitsOf(sheet("metric"), "change everything to imperial"), "imperial");
});
test("a sensor with units 64 reads degrees F", () => {
  const { draft } = applyEdits(empty, [{ op: "add", name: "T", type: "UniversalInput", set: { ch: 1, units: 64 } }, { op: "add", name: "P", type: "UniversalInput", set: { ch: 2, sigType: 2, units: 64, offset: 1 } }, { op: "add", name: "V", type: "UniversalInput", set: { ch: 3, sigType: 3, units: 64 } }]);
  const r = runScenario(draft, { name: "x", steps: [{ t: 0, set: { T: 72.5, P: 212, V: 40 } }], expect: [{ t: 2, is: { T: 72.5, P: 212, V: 40 } }] });
  assert.deepEqual([r.error, r.failures], [undefined, []]);
  assert.equal(ioList(draft)[0].signal, "10k type 2, \u00b0F");
});
test("an application in the wrong units goes back to the AI", () => {
  const judge = (made, chosen, base = empty) => evaluateReply(base, JSON.stringify(example("fcu", made)), undefined, chosen).problems;
  assert.deepEqual(judge("metric", "metric"), []);
  assert.deepEqual(judge("imperial", "imperial"), []);
  assert.match(judge("metric", "imperial").join(), /RoomTemp: the user chose imperial.*RoomSetpoint: units 62/);
  assert.match(judge("imperial", "metric").join(), /RoomTemp: units 64/);
  const change = (edits, units, base) => evaluateReply(base, JSON.stringify({ edits, tests: [{ name: "x", steps: [{ t: 0, set: { Schedule: "occupied" } }], expect: [{ t: 2, is: { FanStart: true } }] }] }), undefined, units).problems.join();
  const add = set => [{ op: "add", name: "Supply", type: "UniversalInput", set: { ch: 9, aiInst: 8, ...set } }];
  assert.equal(change(add({ units: 64 }), "imperial", sheet("imperial")), "");
  assert.match(change(add({}), "imperial", sheet("imperial")), /^Supply: the user chose imperial/);
  assert.match(change(add({ units: 64 }), "imperial", sheet("metric")), /RoomTemp.*RoomSetpoint/, "a switch covers the whole sheet");
});
test("the AI gets the recipe and the rules in the chosen units, and a later change of mind counts", async () => {
  assert.match(systemText("fan coil", "imperial"), /"relinqDef":73,"units":64/);
  assert.doesNotMatch(systemText("fan coil", "metric"), /"units":64/);
  assert.match(planText(), /# Units/);
  const seen = [], s = new Session({ base: empty, provider: { send: async m => { seen.push(m.system); return { text: JSON.stringify(example("fcu", "imperial")) }; } } });
  assert.deepEqual((await s.ask("FCU on UI1\n\n" + unitsLine("imperial"))).problems, []);
  assert.equal(s.units, "imperial"); assert.match(seen[0], /"relinqDef":73/);
  s.maxRequests = 1;
  assert.match((await s.ask("make it metric")).problems.join(), /units 64 means degrees F/);
});
