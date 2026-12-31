// A simple air handler and building around a recipe; everything the page would see comes from the recipe itself.
import "../src/node.js";
import assert from "node:assert/strict";
import { Engine } from "../src/engine.js";
import { applyEdits, emptyDraft, toProgram } from "../src/draft.js";
import { example } from "../src/prompt.js";
export const NAMES = ["sensors", "coolLeak", "heatLeak", "noHeat", "noCool", "both", "offSetpoint", "economizer"];
export const UNOCC = 2, WARM = 3, OCC = 1, H = 360;                        // steps of 10 seconds
export function unit(name, { days, units, fault = () => ({}), climate = 0 }) {
  const F = units === "imperial", d = applyEdits(emptyDraft(), example(name, units).edits).draft, e = new Engine(); d.scan_ms = 1000;
  assert.ok(e.call("apply", { program: toProgram(d) }).ok);
  const id = new Map(d.objects.map(o => [o.name, o])), ev = x => assert.ok(e.call("event", x).ok);
  const ui = (n, v) => { const s = id.get(n)?.slots; if (s) ev({ ui: [s.ch, s.sigType === 3 ? Math.min(10, Math.max(0, (v - s.scaleLow) / (s.scaleHigh - s.scaleLow) * 10)) : v] }); };
  const contact = (n, v) => id.has(n) && ev({ contact: [id.get(n).slots.ch, v] });
  let seed = 7; const noise = () => ((seed = seed * 16807 % 2147483647) / 2147483647 - 0.5) * 0.6;
  for (const n of ["FreezeOK", "SmokeOK", "DuctOK"]) contact(n, true);
  let room = 21, supply = 21, fan = 0; const seen = [];
  for (let i = 0; i < days * 24 * H; i++) {
    const hour = i / H % 24, day = Math.floor(i / H / 24) % 7, f = fault(i / H), work = day < 5;
    const mode = work && hour >= 7 && hour < 18 ? OCC : work && hour >= 5 && hour < 7 ? WARM : UNOCC;
    if (i % 12 === 0) ev({ bac: ["MSV", 0, mode] });
    const outdoor = [6, 12, 18, 25, 30, 20, 9][day] + climate + 5 * Math.sin((hour - 9) / 12 * Math.PI);
    const m = new Map(e.call("live").filter(v => v.id > 0).map(v => [v.id + "." + v.slot, +v.v])), out = n => m.get(id.get(n).id + ".out") || 0;
    const p = f.damper ?? out("OutdoorDamper"), share = fan ? 0.03 + 0.97 * (p / 100) ** 0.85 : 0;           // a damper is neither tight nor linear
    const mixed = room + (outdoor - room) * share, cool = f.cool ?? Math.max(out("ChilledWaterValve"), f.coolLeak || 0), heat = f.heat ?? Math.max(out("HotWaterValve"), f.heatLeak || 0);
    if (fan) supply += (Math.max(mixed + 1.2 - 0.19 * cool, Math.min(mixed + 1.2, 8)) + 0.3 * heat - supply) / 6; else supply += (room - supply) / 60;
    room += ((mode === OCC ? 2.2 : 0.2) * 0.9 + (outdoor - room) * 0.05 + (fan ? 0.28 * (supply - room) : 0)) / H * 1.2;
    ui("SupplyTemp", supply + 0.4 + noise()); ui("ReturnTemp", room - 0.4 + noise()); ui("RoomTemp", room + 0.2 + noise() / 3);
    ui("MixedTemp", mixed + (f.mixed || 0) + 0.6 + 2 * noise()); ui("OutdoorTemp", outdoor - 0.5 + noise());
    ui("FilterPressure", F ? 0.4 : 100); ui("OutdoorFlow", (F ? 5000 : 2500) * share * 0.9); ui("DuctPressure", fan * (F ? 0.5 : 120));
    if (id.has("Box1Temp")) for (let b = 1; b <= 4; b++) for (const k of ["Temp", "Press"]) ev({ remote: [id.get("Box" + b + k).id, k === "Temp" && room > 24.5 ? 1 : 0] });
    if (f.write) ev({ bac: f.write });
    e.call("step", { seconds: 10 });
    fan = +!!out("SupplyFanStart"); contact("SupplyFanStatus", !!fan); contact("ReturnFanStatus", !!fan);
    if (i % 60 === 59) { const k = n => m.get(id.get("Faults").id + "." + n); seen.push({ h: i / H, mode, outdoor, room, supply, mixed, sp: out("SupplySetpoint"), p: out("OutdoorDamper"), cool, heat, code: k("code"), found: NAMES.filter(k).join(" "), alarm: out("Alarm"), bms: out("FaultCode") }); }
  }
  return seen;
}
export const show = s => { if (process.env.SHOW) for (const x of s) if (x.h % 1 > 0.98 && x.mode !== UNOCC) console.log(JSON.stringify(x, (k, v) => typeof v === "number" ? +v.toFixed(1) : v)); };
// A healthy week, and then each fault for two days. "where" is a number added to the weather, so that the fault can show.
export function weekAndFaults(test, name, units) {
  test(`${name}: a healthy unit gives no false alarm in a week`, () => {
    const s = unit(name, { days: 7, units }); show(s);
    assert.deepEqual([...new Set(s.filter(x => x.found).map(x => `${x.h.toFixed(1)} h ${x.found}`))], []);
    assert.ok(!s.some(x => x.alarm), "no alarm at all");
    assert.ok(Math.max(...s.map(x => x.cool)) > 30 && Math.max(...s.map(x => x.heat)) > 30 && Math.max(...s.map(x => x.p)) > 95, "the week has cooling, heating and free cooling");
  });
  // A leaking valve shows as itself while both valves are closed, and otherwise as the other valve working in vain.
  for (const [what, want, climate, fault] of [
    ["the chilled water valve leaks", "coolLeak noHeat", 2, { coolLeak: 40 }], ["the hot water valve leaks", "heatLeak noCool", 2, { heatLeak: 40 }],
    ["the hot water valve does not open", "noHeat", -8, { heat: 0 }], ["the chilled water valve does not open", "noCool", 20, { cool: 0 }],
    ["somebody holds the hot water valve open while it cools", "both", 20, { write: ["AO", 1, 60] }],
    ["the outdoor damper is stuck closed", "economizer", 2, { damper: 0 }], ["the outdoor damper is stuck open", "economizer", 20, { damper: 100 }],
    ["the mixed air sensor reads wrong", "sensors", 2, { mixed: 12 }]]) test(`${name}: ${what}`, () => {
    const s = unit(name, { days: 2, units, climate, fault: () => fault }); show(s);
    const hit = s.find(x => x.found.split(" ").some(f => f && want.split(" ").includes(f))), log = [...new Set(s.map(x => x.found))].join(" | ");
    assert.ok(hit, `not found; it said: ${log}`);
    assert.ok(s.at(-1).bms > 0 || s.some(x => x.bms > 0), "the BMS gets the code"); assert.ok(s.some(x => x.alarm), "alarm");
    if (process.env.SHOW) console.log(`${name}: ${what}: ${hit.h.toFixed(1)} h, all: ${log}`);
  });
}
