// Script objects in the engine: wires, settings, retained values, live changes.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { loadEngine, Engine } from "../src/engine.js";

await loadEngine(readFileSync(new URL("../../main/ai_sim.wasm", import.meta.url)));
const SRC = `input bool Run;
input float Temp = 20;
config float Limit = 25;
output bool Fan;
output float Total;
retain float hours;
int scans;
start() { scans = 0; }
loop() {
  scans++;
  Fan = Run && Temp > Limit;
  if (Fan) hours += 1;
  Total = hours;
}`;
const program = (src = SRC) => ({ scan_ms: 50, scripts: [{ name: "FanCtl", src }],
  objects: [{ id: 1, type: "Not", name: "On" }, { id: 2, type: "Script:FanCtl", name: "F1", x: 10, y: 20, slots: { Temp: 30, Limit: 28 } }, { id: 3, type: "Script:FanCtl", name: "F2", slots: { Temp: 30 } }, { id: 4, type: "Not", name: "N" }],
  links: [{ src: 1, srcSlot: "out", dst: 2, dstSlot: "Run" }, { src: 2, srcSlot: "Fan", dst: 4, dstSlot: "a" }] });
const boot = src => { const e = new Engine(); e.call("init"); const r = e.call("apply", { program: program(src) }); assert.ok(r.ok, r.error); return e; };
const val = (e, id, slot) => e.call("live").find(x => x.id === id && x.slot === slot).v;
const v = (e, id, name) => e.call("scriptlive", { id }).vars.find(x => x.name === name).v;
const set = (e, body) => e.call("script", { body });

test("a script runs with its own wires and settings", () => {
  const e = boot();
  e.call("step", { seconds: 0.5 });
  assert.deepEqual([val(e, 2, "Fan"), val(e, 2, "Total"), val(e, 4, "out"), val(e, 3, "Fan"), val(e, 2, "fault")], [true, 10, false, false, false]);
  assert.equal(e.call("event", { slot: [2, "Limit", 31] }).ok, true);
  e.call("step", { seconds: 0.1 });
  assert.deepEqual([val(e, 2, "Fan"), v(e, 2, "scans"), v(e, 2, "hours")], [false, 12, 10], "a new setting does not restart it");
  const p = e.call("program");
  assert.equal(p.scripts[0].src, SRC);
  assert.deepEqual(p.objects[1].slots, { Run: true, Temp: 30, Limit: 31 });
  assert.equal(p.links.length, 2);
  const again = new Engine(); again.call("init"); assert.ok(again.call("apply", { program: p }).ok);
  assert.deepEqual(again.call("program").objects, p.objects);
});

test("changing a script updates every copy, keeps wires by name and retained values", () => {
  const e = boot();
  e.call("step", { seconds: 0.5 });
  const next = SRC.replace("input bool Run;", "input float Extra; input bool Run;").replace("config float Limit = 25;", "config int N = 3; config float Limit = 25;");
  assert.deepEqual(set(e, { name: "FanCtl", src: next }), { ok: true, dropped: 0 });
  assert.deepEqual([v(e, 2, "hours"), val(e, 2, "Fan")], [10, true], "not run yet: outputs and retained values hold");
  e.call("step", { seconds: 0.05 });
  assert.deepEqual([v(e, 2, "hours"), v(e, 2, "scans"), val(e, 4, "out")], [11, 1, false]);
  const p = e.call("program");
  assert.deepEqual(p.objects[1].slots, { Extra: 0, Run: true, Temp: 30, N: 3, Limit: 28 });
  assert.deepEqual(p.objects[2].slots, { Extra: 0, Run: false, Temp: 30, N: 3, Limit: 25 });
  assert.deepEqual(p.links[0], { src: 1, srcSlot: "out", dst: 2, dstSlot: "Run" });
  assert.equal(set(e, { name: "FanCtl", src: next.replaceAll("Run", "Go").replace("output bool Fan", "output int Fan").replace("Fan = Go && Temp > Limit;", "Fan = Go ? 1 : 0;").replace("if (Fan)", "if (Go)") }).dropped, 2);
  e.call("step", { seconds: 0.1 });
  assert.deepEqual(e.call("program").links, []);
});

test("a mistake changes nothing and tells where it is", () => {
  const e = boot(), rev = e.call("program").rev;
  const r = set(e, { name: "FanCtl", src: SRC.replace("scans++", "scan++") });
  assert.deepEqual([r.ok, r.line, r.col, r.error], [false, 10, 3, "'scan' is not declared"]);
  assert.equal(e.call("program").rev, rev);
  const bad = e.call("apply", { program: program(SRC.replace("scans++", "scan++")) });
  assert.match(bad.error, /script FanCtl, line 10: 'scan' is not declared/);
  assert.match(e.call("apply", { program: { ...program(), scripts: [] } }).error, /no script/);
  assert.match(e.call("apply", { program: { ...program(), scripts: [...program().scripts, ...program().scripts] } }).error, /same name/);
  assert.match(set(e, { name: "2x", src: SRC }).error, /start with a letter/);
  assert.match(set(e, { name: "Big", src: `retain float a[498];\nloop() {}` }).error ?? "", /^$/);
  assert.match(e.call("edit", { body: { op: "addObj", obj: { id: 9, type: "Script:Big", name: "B" } } }).error ?? "", /^$/);
  assert.match(e.call("edit", { body: { op: "addObj", obj: { id: 10, type: "Script:Big", name: "B2" } } }).error, /retain/);
});

test("rename and remove", () => {
  const e = boot();
  e.call("step", { seconds: 0.5 });
  assert.ok(set(e, { name: "FanCtl", rename: "Fans", src: SRC }).ok);
  assert.equal(v(e, 2, "scans"), 10, "a new name does not restart it");
  assert.equal(e.call("program").objects[1].type, "Script:Fans");
  assert.match(set(e, { name: "Fans", delete: true }).error, /2 objects use/);
  for (const id of [2, 3]) assert.ok(e.call("edit", { body: { op: "delObj", id } }).ok);
  assert.ok(set(e, { name: "Fans", delete: true }).ok);
  assert.equal(e.call("program").scripts, undefined);
});

test("an AI change in place keeps the variables of untouched scripts", () => {
  const e = boot();
  e.call("step", { seconds: 0.5 });
  const p = e.call("program");
  p.objects.push({ id: 7, type: "Add", name: "Sum" });
  assert.ok(e.call("update", { program: p, rev: p.rev }).ok);
  e.call("step", { seconds: 0.05 });
  assert.deepEqual([v(e, 2, "scans"), v(e, 2, "hours")], [11, 11]);
  const { scripts, ...rest } = e.call("program");
  assert.ok(e.call("update", { program: rest }).ok, "without scripts the running ones stay");
  assert.equal(v(e, 2, "scans"), 11);
  const q = e.call("program"); q.scripts[0].src = SRC + "\n// changed";
  assert.ok(e.call("update", { program: q }).ok);
  e.call("step", { seconds: 0.05 });
  assert.deepEqual([v(e, 2, "scans"), v(e, 2, "hours")], [1, 12]);
  assert.ok(e.call("apply", { program: q }).ok, "a full download");
  e.call("step", { seconds: 0.05 });
  assert.deepEqual([v(e, 2, "scans"), v(e, 2, "hours")], [1, 13]);
});

test("a script that fails turns its outputs to their defaults and the rest runs on", () => {
  const e = boot("input bool Run; input float Temp; config float Limit; output bool Fan; output float Total = 5; int n;\nloop() {\n  Total = 9; n++;\n  while (n > 3) { }\n}");
  e.call("step", { seconds: 1 });
  const l = e.call("scriptlive", { id: 2 });
  assert.match(l.fault, /too long/); assert.equal(l.line, 4);
  assert.deepEqual([val(e, 2, "Total"), val(e, 2, "fault"), val(e, 4, "out")], [5, true, true]);
});

test("a slot called pin is not a GPIO", () => {
  const e = new Engine(); e.call("init");
  assert.ok(e.call("apply", { program: { scripts: [{ name: "P", src: "config float pin = 99; loop() {}" }], objects: [{ id: 1, type: "Script:P", name: "a" }, { id: 2, type: "Script:P", name: "b" }] } }).ok);
});

test("saving the same text again restarts the script (the Restart button), and keeps settings and retained values", () => {
  const e = boot();
  e.call("step", { seconds: 0.5 });
  assert.equal(v(e, 2, "scans"), 10);
  assert.deepEqual([set(e, { name: "FanCtl", src: SRC }).ok, v(e, 2, "scans"), v(e, 2, "hours")], [true, 0, 10]);
  assert.ok(set(e, { name: "FanCtl", src: SRC }).ok, "twice within one scan");
  e.call("step", { seconds: 0.1 });
  assert.deepEqual([v(e, 2, "scans"), v(e, 2, "hours"), val(e, 2, "Fan")], [2, 12, true]);
});
