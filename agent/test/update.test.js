// A live update must not restart the engine: whatever the change does not touch has to
// carry on exactly as in an engine that was never changed.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { Engine } from "../src/engine.js";
import { applyEdits, emptyDraft, toProgram, fromProgram } from "../src/draft.js";
import { layout } from "../src/layout.js";
import { slotOf } from "../src/catalog.js";
import { example } from "../src/prompt.js";

const build = name => layout(applyEdits(emptyDraft(), example(name).edits).draft);
const edited = (d, edits) => { const r = applyEdits(d, edits); assert.deepEqual(r.errors, []); return layout(r.draft); };
function start(d) {
  const e = new Engine();
  assert.ok(e.call("apply", { program: toProgram(d) }).ok);
  return e;
}
const values = e => new Map(e.call("live").filter(v => v.id > 0).map(v => [v.id + "." + v.slot, +v.v]));
const read = (e, d, name, slot) => values(e).get(d.objects.find(o => o.name === name).id + "." + slot);
const spare = d => { const u = new Set(d.objects.map(o => o.slots.ch)); for (let i = 16; ; i--) if (!u.has(i)) return i; };

// Every recipe, disturbed first so that timers, integrals and latches are all in motion.
for (const name of ["fcu", "rtu", "ahu"]) for (const seconds of [3.7, 61, 700]) {
  test(`${name}: untouched objects do not notice a change after ${seconds} s`, () => {
    const d = build(name);
    const a = start(d), b = start(d);
    const events = d.objects.filter(o => o.type === "UniversalContact").map(o => ({ contact: [o.slots.ch, !o.slots.invert] }))
      .concat(d.objects.filter(o => o.type === "BACnetBV").map(o => ({ bac: ["BV", o.slots.inst ?? 0, true] })));
    // Sensors swing up and down the whole time, so the loops never settle.
    const sensors = d.objects.filter(o => o.type === "UniversalInput");
    let clock = 0;
    const run = s => {
      for (const e of [a, b]) {
        sensors.forEach((o, i) => e.call("event", { ui: [o.slots.ch, (o.slots.sigType >= 3 ? 7 : 22) + 5 * Math.sin((clock + 40 * i) / 90)] }));
        e.call("step", { seconds: s });
      }
      clock += s;
    };
    for (const e of [a, b]) for (const ev of events) assert.ok(e.call("event", ev).ok);
    for (let t = 0; t < seconds; t += 1) run(Math.min(1, seconds - t));
    const more = edited(d, [
      { op: "add", name: "NewSensor", type: "UniversalInput", set: { ch: spare(d), sigType: 0 } },
      { op: "add", name: "NewLimit", type: "Hysteresis", set: { highLimit: 50, lowLimit: 40, in: "@NewSensor" } },
    ]);
    assert.deepEqual(values(b), values(a));
    const u = b.call("update", { program: toProgram(more), rev: b.call("program").rev });
    assert.ok(u.ok, u.error);
    const old = new Set(d.objects.map(o => o.id));
    const only = m => new Map([...m].filter(([k]) => old.has(+k.split(".")[0])));
    // Inputs fed by a feedback wire already show the newer value here, so compare results only.
    const outs = m => new Map([...only(m)].filter(([k]) => { const [id, s] = k.split("."); return slotOf(d.objects.find(o => o.id === +id).type, s).dir === "out"; }));
    assert.deepEqual(outs(values(b)), outs(values(a)), "right after the update");
    const before = JSON.stringify([...values(a)]);
    for (let i = 0; i < 400; i++) {
      run(0.05);
      assert.deepEqual(only(values(b)), only(values(a)), `scan ${i}`);
      assert.deepEqual(b.call("io"), a.call("io"), `outputs at scan ${i}`);
    }
    for (let i = 0; i < 300; i++) run(3);
    assert.deepEqual(only(values(b)), only(values(a)));
    assert.notEqual(JSON.stringify([...values(a)]), before, "the scenario must actually be in motion");
  });
}

test("a full replace does restart: the comparison above can fail", () => {
  const d = edited(emptyDraft(), [{ op: "add", name: "T", type: "OnDelay", set: { delayMs: 10000, in: true } }]);
  const a = start(d), b = start(d);
  for (const e of [a, b]) e.call("step", { seconds: 8 });
  a.call("update", { program: toProgram(d) }); b.call("apply", { program: toProgram(d) });
  for (const e of [a, b]) e.call("step", { seconds: 3 });
  assert.equal(read(a, d, "T", "out"), 1);
  assert.equal(read(b, d, "T", "out"), 0);
});

test("changed settings take effect without losing the timer", () => {
  const d = edited(emptyDraft(), [{ op: "add", name: "T", type: "OnDelay", set: { delayMs: 60000, in: true } },
    { op: "add", name: "F", type: "Formula", expr: "X*a", set: { X: 2, a: 3 } }]);
  const e = start(d);
  e.call("step", { seconds: 20 });
  assert.equal(read(e, d, "F", "out"), 6);
  const d2 = edited(d, [{ op: "update", name: "T", set: { delayMs: 25000 } }, { op: "update", name: "F", set: { a: 4 } }]);
  assert.ok(e.call("update", { program: toProgram(d2) }).ok);
  e.call("step", { seconds: 0.05 });
  assert.equal(read(e, d2, "F", "out"), 8);
  assert.equal(read(e, d2, "T", "out"), 0);
  e.call("step", { seconds: 6 });
  assert.equal(read(e, d2, "T", "out"), 1);
  const d3 = edited(d2, [{ op: "update", name: "F", expr: "X-a" }]);
  assert.ok(e.call("update", { program: toProgram(d3) }).ok);
  e.call("step", { seconds: 0.05 });
  assert.equal(read(e, d3, "F", "out"), -2);
});

test("a removed output switches off, a renamed or re-wired one does not blink", () => {
  const d = edited(emptyDraft(), [
    { op: "add", name: "On", type: "Not", set: { a: false } },
    { op: "add", name: "Fan", type: "BoardBinaryOutput", set: { ch: 1, boInst: 0, in16: "@On" } },
    { op: "add", name: "Heat", type: "BoardBinaryOutput", set: { ch: 2, boInst: 1, in16: "@On" } },
    { op: "add", name: "Speed", type: "Formula", expr: "70", set: {} },
    { op: "add", name: "Vfd", type: "BoardAnalogOutput", set: { ch: 1, aoInst: 0, in16: "@Speed" } }]);
  const e = start(d);
  e.call("step", { seconds: 1 });
  assert.deepEqual([e.call("io").do.slice(0, 3), e.call("io").ao[0]], [[1, 1, 0], 70]);
  const d2 = edited(d, [{ op: "remove", name: "Heat" }, { op: "remove", name: "Vfd" }, { op: "rename", name: "Fan", to: "SupplyFan" }]);
  assert.ok(e.call("update", { program: toProgram(d2) }).ok);
  assert.deepEqual([e.call("io").do.slice(0, 3), e.call("io").ao[0]], [[1, 0, 0], 0], "before the next scan");
  // Moved to another terminal: the old one goes off, the new one comes on.
  const d3 = edited(d2, [{ op: "update", name: "SupplyFan", set: { ch: 3 } }]);
  assert.ok(e.call("update", { program: toProgram(d3) }).ok);
  e.call("step", { seconds: 0.05 });
  assert.deepEqual(e.call("io").do.slice(0, 3), [0, 0, 1]);
  // A point nobody drives any more is released, so a new object there starts clean.
  const d4 = edited(d3, [{ op: "add", name: "Other", type: "BoardBinaryOutput", set: { ch: 2, boInst: 1 } }]);
  assert.ok(e.call("update", { program: toProgram(d4) }).ok);
  e.call("step", { seconds: 0.05 });
  assert.equal(read(e, d4, "Other", "out"), 0);
});

test("a rejected or outdated update changes nothing", () => {
  const d = build("fcu"), e = start(d);
  e.call("step", { seconds: 30 });
  const before = e.call("program"), live = values(e);
  const bad = toProgram(d); bad.objects[0].slots = { ...bad.objects[0].slots, ch: 99 };
  assert.equal(e.call("update", { program: bad }).ok, false);
  const old = e.call("update", { program: toProgram(d), rev: before.rev - 1 });
  assert.deepEqual([old.ok, old.conflict], [false, true]);
  assert.deepEqual(e.call("program"), before);
  assert.deepEqual(values(e), live);
});

test("thousands of random updates keep the engine sound", () => {
  let seed = 7;
  const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
  let d = build("rtu");
  const e = start(d);
  for (let i = 0; i < 1500; i++) {
    const o = d.objects[rnd(d.objects.length)], pick = rnd(4);
    const edits = pick === 0 && d.objects.length > 5 ? [{ op: "remove", name: o.name }]
      : pick === 1 ? [{ op: "rename", name: o.name, to: "R" + i }]
      : pick === 2 && o.type === "Formula" ? [{ op: "update", name: o.name, expr: `X+${i % 9}` }]
      : [{ op: "add", name: "N" + i, type: ["Formula", "OnDelay", "PID", "RgbLed"][rnd(4)] }];
    if (edits[0].type === "Formula") edits[0].expr = "X*2+a";
    if (edits[0].type === "RgbLed") edits[0].set = { pin: -1 };
    if (d.objects.length > 100 && edits[0].op === "add") continue;
    d = applyEdits(d, edits).draft;
    const r = e.call("update", { program: toProgram(d) });
    assert.ok(r.ok, r.error);
    e.call("step", { seconds: 0.1 });
  }
  const back = fromProgram(e.call("program"));
  assert.deepEqual(back.objects.map(o => o.name).sort(), d.objects.map(o => o.name).sort());
});
