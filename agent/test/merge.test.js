// The page puts the AI's change on whatever the controller runs at that moment. This runs
// the page's own mergeProgram (main/app.js).
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const src = readFileSync(new URL("../../main/app.js", import.meta.url), "utf8");
const body = src.match(/^function mergeProgram\(cur, from, to\) \{[\s\S]*?^\}/m)[0];
const merge = new Function(body + "\nreturn mergeProgram;")();
const copy = o => JSON.parse(JSON.stringify(o));
const obj = (p, id) => p.objects.find(o => o.id === id);
const base = () => ({ scan_ms: 50, objects: [
  { id: 1, type: "BACnetAV", name: "A", x: 0, y: 0, order: 1, slots: { inst: 1, in16: 5 } },
  { id: 2, type: "Limiter", name: "B", x: 200, y: 0, order: 2, slots: { min: 0, max: 100 } },
  { id: 3, type: "Limiter", name: "C", x: 400, y: 0, order: 3, slots: { min: 0, max: 100 } } ],
  links: [{ src: 1, srcSlot: "out", dst: 2, dstSlot: "in" }, { src: 2, srcSlot: "out", dst: 3, dstSlot: "in" }] });

test("nobody else edited: the result is exactly the AI's program", () => {
  const from = base(), to = base();
  to.objects = to.objects.filter(o => o.id !== 3); to.links.pop(); obj(to, 2).slots.max = 80;
  to.objects.push({ id: 4, type: "Not", name: "N", x: 1, y: 2, order: 4, slots: {} });
  assert.deepEqual(merge(from, from, to), to);
});

test("an edit made while the AI was thinking stays", () => {
  const from = base(), to = base(), cur = base();
  obj(to, 2).slots.max = 80;
  obj(cur, 2).slots.min = 10; obj(cur, 1).x = 77; obj(cur, 3).name = "Renamed";
  const r = merge(cur, from, to);
  assert.deepEqual([obj(r, 2).slots, obj(r, 1).x, obj(r, 3).name], [{ min: 10, max: 80 }, 77, "Renamed"]);
});

test("a new object whose id or name was taken meanwhile gets free ones, wires follow", () => {
  const from = base(), to = base(), cur = base();
  to.objects.push({ id: 4, type: "Limiter", name: "New", x: 0, y: 0, order: 4, slots: {} });
  to.links.push({ src: 3, srcSlot: "out", dst: 4, dstSlot: "in" });
  cur.objects.push({ id: 4, type: "Not", name: "New", x: 0, y: 0, order: 4, slots: {} });
  const r = merge(cur, from, to);
  assert.equal(obj(r, 4).type, "Not");
  const added = r.objects.find(o => o.type === "Limiter" && o.id > 4);
  assert.notEqual(added.name, "New");
  assert.ok(r.links.some(l => l.src === 3 && l.dst === added.id));
});

test("wires to an object someone deleted are dropped; a rewired input takes the AI's wire", () => {
  const from = base(), to = base(), cur = base();
  to.links[1] = { src: 1, srcSlot: "out", dst: 3, dstSlot: "in" };
  assert.deepEqual(merge(cur, from, to).links.filter(l => l.dst === 3), [to.links[1]]);
  cur.objects = cur.objects.filter(o => o.id !== 3); cur.links.pop();
  const r = merge(cur, from, to);
  assert.equal(r.objects.length, 2); assert.equal(r.links.length, 1);
});

test("undo reverses the change and keeps a later edit", () => {
  const before = base(), after = base(), cur = base();
  obj(after, 2).slots.max = obj(cur, 2).slots.max = 80; obj(cur, 1).slots.in16 = 9;
  after.objects.push({ id: 4, type: "Not", name: "N", x: 0, y: 0, order: 4, slots: {} }); cur.objects.push(copy(obj(after, 4)));
  const r = merge(cur, after, before), want = base(); obj(want, 1).slots.in16 = 9;
  assert.deepEqual(r, want);
});

test("scripts are merged by name", () => {
  const from = base(), to = base(), cur = base();
  from.scripts = [{ name: "A", src: "1" }, { name: "B", src: "1" }, { name: "C", src: "1" }];
  to.scripts = [{ name: "A", src: "2" }, { name: "B", src: "1" }, { name: "New", src: "n" }];
  to.objects.push({ id: 4, type: "Script:New", name: "N", x: 0, y: 0, order: 4, slots: {} });
  cur.scripts = [{ name: "A", src: "1" }, { name: "B", src: "mine" }, { name: "C", src: "1" }, { name: "New", src: "other" }];
  const r = merge(cur, from, to);
  assert.deepEqual(r.scripts, [{ name: "A", src: "2" }, { name: "B", src: "mine" }, { name: "New", src: "other" }, { name: "New_2", src: "n" }]);
  assert.equal(obj(r, 4).type, "Script:New_2");
});
