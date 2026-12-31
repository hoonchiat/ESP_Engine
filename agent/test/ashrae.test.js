// The ASHRAE check on the recipes, and on programs with one thing taken away.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { ashraeCheck, ashraeText } from "../src/ashrae.js";
import { applyEdits, emptyDraft, toProgram } from "../src/draft.js";
import { example } from "../src/prompt.js";

const make = (name, more = [], units) => { const r = applyEdits(applyEdits(emptyDraft(), example(name, units).edits).draft, more); assert.deepEqual(r.errors, []); return toProgram(r.draft); };
const states = r => Object.fromEntries(r.items.map(i => [i.topic, i.state]));
const VENT = { op: "update", name: "Ventilation", set: { givenFlow: 500, measured: true } };
test("the recipes: only what people must still do is missing", () => {
  for (const n of ["fcu", "rtu", "ahu", "vav", "szvav", "vavahu"]) for (const units of ["metric", "imperial"]) {
    const r = ashraeCheck(make(n, [], units)), miss = r.items.filter(i => i.state === "not met").map(i => i.topic);
    if (process.env.SHOW) console.log(ashraeText(r, n));
    assert.equal(r.units, units);
    assert.deepEqual(miss, { fcu: [], vav: [], vavahu: ["Minimum outdoor air", "Requests of the zones"] }[n] || ["Minimum outdoor air"], `${n} ${units}`);
    const apart = r.items.find(i => i.topic === "Heating and cooling apart");
    assert.equal(apart.state, ["ahu", "vavahu"].includes(n) ? "engineer" : "met", n); if (apart.state === "met") assert.match(apart.text, units === "metric" ? / 3 K apart/ : / 5 °F apart/);
  }
  for (const n of ["rtu", "ahu", "szvav"]) assert.deepEqual(ashraeCheck(make(n, [VENT])).items.filter(i => i.state === "not met"), [], n);
});
test("what is missing is found", () => {
  const miss = (n, more) => ashraeCheck(make(n, [VENT].filter(() => !["fcu", "vav"].includes(n)).concat(more))).items.filter(i => i.state === "not met").map(i => i.topic);
  const set = (name, s) => ({ op: "update", name, set: s });
  assert.deepEqual(miss("fcu", [set("HalfBand", { outLow: 0.5 })]), ["Heating and cooling apart"]);
  assert.deepEqual(miss("fcu", [set("CoolOffset", { whenFalse: 1.5 }), set("HeatOffset", { whenFalse: 1.5 })]), ["Setback when unoccupied"]);
  assert.deepEqual(miss("fcu", [set("Schedule", { timeoutMin: 0 })]), ["Lost BMS"]);
  assert.deepEqual(miss("fcu", [{ op: "remove", name: "BACnet" }]), ["BACnet"]);
  assert.deepEqual(miss("ahu", [set("FaultAlarm", { b: null })]), ["Fault detection"]);
  assert.deepEqual(miss("ahu", [set("AnyAlarm", { a: "@UnitAlarm" }), { op: "remove", name: "FaultAlarm" }, { op: "remove", name: "FaultCode" }, { op: "remove", name: "Faults" }]), ["Fault detection"]);
  assert.deepEqual(miss("ahu", [set("Ventilation", { occupied: null })]), ["Outdoor air when unoccupied"]);
  assert.deepEqual(miss("ahu", [set("SupplySetpoint", { in16: null })]), ["Supply temperature reset"]);
  assert.deepEqual(miss("ahu", [set("RunCall", { a: true })]), ["Off when unoccupied"]);
  assert.deepEqual(miss("vavahu", [set("PressSetpoint", { in16: null })]), ["Duct pressure reset", "Requests of the zones"]);
  assert.equal(states(ashraeCheck(make("ahu", [VENT, set("Faults", { ignore: 36 })])))["Fault detection"], "engineer");
});
test("an empty sheet, a program of other things, and the text to copy", () => {
  assert.deepEqual(ashraeCheck({ objects: [], links: [] }).items, []);
  const other = toProgram(applyEdits(emptyDraft(), [{ op: "add", name: "In", type: "UniversalContact", set: { ch: 1 } }, { op: "add", name: "Out", type: "BoardBinaryOutput", set: { ch: 1, in16: "@In" } }]).draft);
  const r = ashraeCheck(other); assert.equal(states(r).Schedule, "not met"); assert.ok(r.items.every(i => ["met", "not met", "engineer"].includes(i.state) && i.text && i.standard));
  assert.match(ashraeText(r, "Pump"), /ASHRAE check of Pump: 0 met, 2 not met, [^]*does not show that a building complies/); assert.ok(!/\bcompliant\b/i.test(ashraeText(r)));
});
