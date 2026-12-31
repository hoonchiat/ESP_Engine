// Guideline 36 objects (TrimRespond, ZoneRequests, RequestTotal) in the engine itself, and an air handler with four boxes.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { callEngine } from "../src/catalog.js";
import { Engine } from "../src/engine.js";
import { applyEdits, emptyDraft, toProgram } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { example, pickExample, systemText } from "../src/prompt.js";

const one = (type, slots, watch, duration, events = []) => { const r = callEngine("run", { duration, every: 1, events, watch: watch.map(s => [1, s]),
  program: { scan_ms: 50, objects: [{ id: 1, type, name: "T", slots }], links: [] } }); assert.ok(r.ok && !r.eventError, r.error || r.eventError); return r.samples; };
const near = (got, want, what) => assert.ok(Math.abs(got - want) < 0.02, `${what}: ${got}, want ${want}`);

const duct = { start: 120, min: 25, max: 250, trim: -12, respond: 15, respondMax: 32 };
test("trim and respond, worked by hand", () => {
  const s = one("TrimRespond", duct, ["out"], 3000, [{ t: 900, slot: [1, "requests", 3] }, { t: 1190, slot: [1, "requests", 9] }, { t: 1310, slot: [1, "requests", 2] }]).map(r => r[0]);
  // 10 minutes of delay, then a step each 2 minutes: 600, 720, 840 trim; 960 to 1200 +15-12 for one request too many, then at most +32-12
  for (const [t, v] of [[595, 120], [605, 108], [725, 96], [845, 84], [965, 87], [1085, 90], [1205, 110], [1325, 98], [3000, 25]]) near(s[t], v, t + " s");
  assert.ok(Math.max(...s) <= 250 && Math.min(...s) >= 25);
});
test("trim and respond: limit per step, limits, restart and direction", () => {
  const up = one("TrimRespond", { ...duct, requests: 50 }, ["out"], 1500).map(r => r[0]);
  near(up[605], 140, "at most respondMax in a step"); near(up[1500], 250, "upper limit");
  const off = one("TrimRespond", { ...duct, requests: 50 }, ["out"], 2000, [{ t: 1300, slot: [1, "enable", false] }, { t: 1310, slot: [1, "enable", true] }]).map(r => r[0]);
  near(off[1305], 120, "off"); near(off[1900], 120, "waits again after a start"); near(off[1915], 140, "then steps");
  const temp = one("TrimRespond", { start: 18, min: 13, max: 18, trim: 0.1, respond: -0.2, respondMax: -0.6, requests: 4 }, ["out"], 730).map(r => r[0]);
  near(temp[605], 17.7, "colder"); near(temp[725], 17.4, "colder still");
  const back = one("TrimRespond", { ...duct, requests: 50 }, ["out"], 4000, [{ t: 2950, slot: [1, "requests", 0] }]).map(r => r[0]);
  near(back[3060], 238, "it leaves a limit at once");
});
const zone = { temp: 27.5, coolSP: 24, coolLoop: 100, flow: 100, flowSP: 400, damper: 100 };
test("the requests of a box", () => {
  const req = (slots, t = 130) => one("ZoneRequests", { ...zone, ...slots }, ["tempReq", "pressReq"], t).at(-1);
  assert.deepEqual(req({}), [3, 3]);
  assert.deepEqual(req({}, 110), [1, 3]); assert.deepEqual(req({}, 50), [1, 1]);           // not yet long enough
  assert.deepEqual(req({ temp: 26.5, flow: 250 }), [2, 2]);
  assert.deepEqual(req({ temp: 25, flow: 390 }), [1, 1]);
  assert.deepEqual(req({ coolLoop: 90, damper: 90 }), [0, 0]);
  assert.deepEqual(req({ flowOK: false }), [3, 1]);                                        // judged by the damper only
  assert.deepEqual(req({ flowSP: 0, flow: 0 }), [3, 1]);
  assert.deepEqual(req({ importance: 2 }), [6, 6]);
  assert.deepEqual(req({ enable: false }), [0, 0]);
  const s = one("ZoneRequests", { ...zone, temp: 25, flow: 390 }, ["tempReq", "pressReq"], 40, [{ t: 10, slot: [1, "coolLoop", 90] }, { t: 10, slot: [1, "damper", 90] }, { t: 20, slot: [1, "coolLoop", 80] }, { t: 30, slot: [1, "damper", 80] }]);
  assert.deepEqual([s[15], s[25], s[35]], [[1, 1], [0, 1], [0, 0]]);                       // on above 95, off below 85
});
test("the total: a lost box counts as none and is reported after a minute", () => {
  const s = one("RequestTotal", { temp1: 3, press1: 1, temp2: 2, press2: 2, temp4: 1, tempMore: 4, pressMore: 5 }, ["tempReq", "pressReq", "lost"], 200,
    [{ t: 50, slot: [1, "ok1", false] }, { t: 150, slot: [1, "ok1", true] }]);
  assert.deepEqual([s[40], s[52], s[105], s[115], s[155]], [[10, 8, 0], [7, 7, 0], [7, 7, 0], [7, 7, 1], [10, 8, 0]]);
  assert.deepEqual(one("RequestTotal", { temp1: -4, lostMore: true }, ["tempReq", "lost"], 2).at(-1), [0, 1]);
});
test("the checks catch settings that cannot work", () => {
  const errs = (type, set) => { const c = checkDraft(applyEdits(emptyDraft(), [{ op: "add", name: "B", type: "RemoteAnalogInput" }, { op: "add", name: "T", type, set }]).draft); return c.errors.concat(c.warnings).join("\n"); };
  assert.match(errs("TrimRespond", { min: 5, max: 5 }), /min must be below max/);
  assert.match(errs("TrimRespond", { ...duct, trim: 12 }), /opposite signs/);
  assert.match(errs("TrimRespond", { ...duct, start: 10 }), /start must be between/);
  assert.match(errs("TrimRespond", { ...duct, respondMax: -32 }), /sign of respond/);
  assert.match(errs("RequestTotal", { temp1: "@B" }), /ok1 is not wired[^]*lost box raises no alarm/);
  assert.match(errs("ZoneRequests", { flow: "@B" }), /coolLoop is not wired[^]*flow and flowSP together/);
  assert.match(errs("RequestTotal", {}), /Not connected yet: B\./);
});
test("the right worked example is chosen", () => {
  const want = { "VAV box with electric reheat": "vav", "cooling-only variable air volume terminal unit": "vav", "AHU with VAV boxes": "vavahu", "air handler, duct pressure control": "vavahu", "multi-zone AHU after Guideline 36": "vavahu",
    "single zone AHU with variable speed fan": "szvav", "AHU for one large hall": "szvav", "AHU with return fan": "ahu", "rooftop unit": "rtu", "fan coil": "fcu", "exhaust fan": "fcu" };
  for (const [r, n] of Object.entries(want)) assert.equal(pickExample(r), n, r);
  assert.ok(!/remId|ip1/.test(systemText("AHU with VAV boxes")), "the AI does not see the connection slots");
});

// ---- five controllers and a simple building ----
function plant({ seconds, load, events = {} }) {
  const make = name => { const d = applyEdits(emptyDraft(), example(name).edits).draft, e = new Engine(); d.scan_ms = 500;
    assert.ok(e.call("apply", { program: toProgram(d) }).ok);
    const id = n => d.objects.find(o => o.name === n), ev = x => assert.ok(e.call("event", x).ok);
    const ui = (n, v) => { const o = id(n), s = o.slots; ev({ ui: [s.ch, v === null ? null : s.sigType === 3 ? (v - s.scaleLow) / (s.scaleHigh - s.scaleLow) * 10 : v] }); };
    return { e, id, ev, ui, contact: (n, v) => ev({ contact: [id(n).slots.ch, v] }), mode: m => ev({ bac: ["MSV", 0, m] }),
      step: () => { e.call("step", { seconds: 1 }); const m = new Map(e.call("live").filter(v => v.id > 0).map(v => [v.id + "." + v.slot, +v.v])); return (n, s) => m.get(id(n).id + "." + s); } }; };
  const ahu = make("vavahu"), boxes = [0, 1, 2, 3].map(() => make("vav")), all = [ahu, ...boxes];
  for (const n of ["SupplyFanStatus", "ReturnFanStatus"]) ahu.contact(n, false);
  for (const n of ["FreezeOK", "SmokeOK", "DuctOK"]) ahu.contact(n, true);
  all.forEach(c => c.mode(1));
  const T = [25, 25, 25, 25], discharge = [20, 20, 20, 20], flow = [0, 0, 0, 0], log = [], online = [true, true, true, true];
  let fan = 0, p = 0, supply = 20;
  for (let t = 0; t < seconds; t++) {
    events[t]?.({ all, ahu, boxes, online, log });
    const outdoor = 12, q = flow.reduce((a, b) => a + b, 0), ret = T.reduce((a, b) => a + b, 0) / 4;
    ahu.ui("SupplyTemp", supply); ahu.ui("ReturnTemp", ret); ahu.ui("OutdoorTemp", outdoor); ahu.ui("FilterPressure", 100);
    ahu.ui("DuctPressure", Math.min(p, 740)); ahu.contact("SupplyFanStatus", fan > 5); ahu.contact("ReturnFanStatus", fan > 5);
    const a = ahu.step(), damper = a("OutdoorDamper", "out"), mixed = ret + (outdoor - ret) * damper / 100;
    ahu.ui("MixedTemp", mixed); ahu.ui("OutdoorFlow", q * damper / 100);
    fan += Math.max(-3, Math.min(3, a("SupplyFanSpeed", "out") - fan));
    p = Math.max(0, 600 * (fan / 100) ** 2 - 350 * (q / 1400) ** 2);
    const aim = mixed + 1 - 0.14 * a("ChilledWaterValve", "out") + 0.25 * a("HotWaterValve", "out");
    if (q > 5) supply += (aim - supply) / 60;
    const reqs = boxes.map((b, i) => {
      b.ui("RoomTemp", T[i]); b.ui("DischargeTemp", discharge[i]); b.ui("BoxFlow", Math.min(flow[i], 499));
      const v = b.step(), want = 400 * (v("BoxDamper", "out") / 100) * Math.sqrt(p / 100);
      flow[i] += (want - flow[i]) / 10;
      if (flow[i] > 1) discharge[i] += (supply + 0.25 * v("ReheatValve", "out") - discharge[i]) / 30;
      T[i] += (load[i] - flow[i] * 1.2 * (T[i] - discharge[i])) / 900000;
      const r = [v("Requests", "tempReq"), v("Requests", "pressReq")];
      for (const [k, n] of [[0, "Temp"], [1, "Press"]]) ahu.ev({ remote: [ahu.id(`Box${i + 1}${n}`).id, online[i] ? r[k] : null] });
      return { r, damper: v("BoxDamper", "out"), reheat: v("ReheatValve", "out") };
    });
    if (t % 60 === 59) { all.forEach(c => c.mode(1)); log.push({ t, T: [...T], flow: [...flow], p, fan, supply, sp: a("PressSetpoint", "out"), tsp: a("OutdoorReset", "out"), alarm: a("Alarm", "out"), reqs }); }
  }
  return log;
}
test("an air handler with four boxes: every room is comfortable at a lower duct pressure, and a lost box alarms", () => {
  const log = plant({ seconds: 4 * 3600, load: [2500, 1500, 1500, -600], events: { 12600: ({ online }) => { online[0] = false; } } });
  const last = log.filter(x => x.t < 12600).at(-1), start = log.find(x => x.t > 500);
  if (process.env.SHOW) for (const x of log.filter((_, i) => i % 15 === 0)) console.log(JSON.stringify(x, (k, v) => typeof v === "number" ? +v.toFixed(1) : v));
  last.T.slice(0, 3).forEach((t, i) => assert.ok(t > 21 && t < 25.3, `room ${i + 1} is ${t}`));
  assert.ok(last.T[3] > 20.5 && last.T[3] < 23, `the cold room is ${last.T[3]}`);
  assert.ok(last.sp < start.sp - 10, `duct pressure went from ${start.sp} to ${last.sp}`);
  assert.ok(last.fan < 80 && Math.abs(last.p - last.sp) < 15, `pressure ${last.p}, setpoint ${last.sp}`);
  assert.ok(!last.alarm && log.at(-1).alarm, "alarm only after box 1 was lost");
});
test("an air handler with four boxes: three hot zones get colder air, and the pressure for their full airflow", () => {
  const log = plant({ seconds: 2 * 3600, load: [6500, 6500, 6500, 1000] }), a = log.find(x => x.t > 500), z = log.at(-1);
  if (process.env.SHOW) for (const x of log.filter((_, i) => i % 15 === 0)) console.log(JSON.stringify(x, (k, v) => typeof v === "number" ? +v.toFixed(1) : v));
  assert.ok(Math.max(...log.map(x => x.sp)) > 130 && z.flow.slice(0, 3).every(f => f > 380), `airflows ${z.flow}`);
  assert.ok(z.T[0] < a.T[0] || z.T[0] < 27, `room 1 is ${z.T[0]}`);
  assert.ok(z.tsp < a.tsp - 1, `supply setpoint went from ${a.tsp} to ${z.tsp}`);
});
