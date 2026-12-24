// Mistakes the engine accepts silently must be caught here.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft, fromProgram, toProgram, diff } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { runScenario } from "../src/simulate.js";
import { evaluateReply, parseReply, Session } from "../src/agent.js";
import { layout } from "../src/layout.js";
import { example, systemText } from "../src/prompt.js";

const add = (name, type, set, expr) => ({ op: "add", name, type, set, ...(expr ? { expr } : {}) });
const bad = (edits, re) => { const r = applyEdits(emptyDraft(), edits); assert.match([...r.errors, ...(r.errors.length ? [] : checkDraft(r.draft).errors)].join("\n"), re); };

test("rejects what the engine lets through", () => {
  bad([add("A", "Tstat", { deadband: 1 })], /no slot "deadband"/);
  bad([add("A", "Tstat", { sp: "22" })], /needs a number/);
  bad([add("A", "Formula", {}, "X" + "+1".repeat(80))], /limit is 128/);
  bad([add("A", "PID", { outMin: 100, outMax: 0 })], /outMin must be below/);
  bad([add("A", "BoardBinaryOutput", { ch: 1, in16: true })], /does nothing/);
  bad([add("A".repeat(24), "Not")], /longer than 23/);
});
test("rejects wiring and terminal mistakes", () => {
  bad([add("A", "Not"), add("B", "Add", { a: "@A" })], /takes a number/);
  bad([add("A", "Add", { a: "@Nope" })], /does not exist/);
  bad([add("A", "UniversalInput", { ch: 17 })], /UI17 does not exist/);
  bad([add("A", "UniversalInput", { ch: 1 }), add("B", "UniversalContact", { ch: 1 })], /UI1 is used by both/);
  bad([add("A", "BoardAnalogOutput", { ch: 1, aoInst: 8 })], /aoInst must be/);
  bad([add("A", "Formula", {}, "X+(")], /engine rejected it: formula error/);
  bad([{ op: "update", name: "Gone", set: {} }], /no object named/);
});
test("a program survives a round trip, and rename keeps its wires", () => {
  const d = layout(applyEdits(emptyDraft(), example("rtu").edits).draft);
  const again = fromProgram(JSON.parse(JSON.stringify(toProgram(d))));
  assert.deepEqual(diff(d, again), { added: [], removed: [], changed: [] });
  const r = applyEdits(d, [{ op: "rename", name: "RoomTemp", to: "SpaceTemp" }]);
  assert.deepEqual(diff(d, r.draft), { added: [], removed: [], changed: ["SpaceTemp: renamed from RoomTemp"] });
  assert.equal(r.draft.links.length, d.links.length);
});
test("a change leaves existing objects where they are", () => {
  const d = layout(applyEdits(emptyDraft(), example("fcu").edits).draft);
  const r = layout(applyEdits(d, [add("Extra", "Not", { a: "@Occupied" })]).draft);
  for (const o of d.objects) { const n = r.objects.find(x => x.id === o.id); assert.deepEqual([n.x, n.y], [o.x, o.y]); }
});
test("scenarios report bad tests as errors, not passes", () => {
  const d = applyEdits(emptyDraft(), example("fcu").edits).draft;
  assert.match(runScenario(d, { name: "x", steps: [{ t: 0, set: { Occupied: true } }], expect: [{ t: 1, is: { FanStart: true } }] }).error, /RoomTemp/);
  assert.match(runScenario(d, { name: "x", steps: [{ t: 0, set: { CoolPID: 5 } }], expect: [{ t: 1, is: { FanStart: true } }] }).error, /cannot be set/);
  assert.equal(runScenario(d, { name: "x", steps: [{ t: 0, set: { RoomTemp: 27, Occupied: true } }], expect: [{ t: 60, is: { CoolValve: 0 } }] }).pass, false);
});
test("replies: fences, junk and questions", () => {
  assert.deepEqual(parseReply('Here:\n```json\n{"a":1}\n```\nDone'), { a: 1 });
  assert.equal(parseReply("sorry"), null);
  assert.equal(evaluateReply(emptyDraft(), '{"questions":["2 or 4 pipe?"],"io":[{"terminal":"UI1","name":"Room"}]}').plan.questions[0].ask, "2 or 4 pipe?");
  assert.match(evaluateReply(emptyDraft(), JSON.stringify({ edits: [add("A", "UniversalContact", { ch: 1, biInst: 0 })], tests: [] })).problems[0], /no tests/);
});
test("a failed reply goes back with the reasons, and stops at the request limit", async () => {
  const good = JSON.stringify(example("fcu"));
  const replies = ['{"edits":[{"op":"add","name":"A","type":"Tstat","set":{"deadband":1}}]}', good], seen = [];
  const provider = { send: async m => { seen.push(m.messages.at(-1).text); return { text: replies.shift() ?? "nope" }; } };
  const s = new Session({ provider, base: emptyDraft() });
  const r = await s.ask("an FCU with its sensor on UI1");
  assert.deepEqual(r.problems, []);
  assert.equal(s.requests, 2);
  assert.match(seen[1], /no slot "deadband"/);
  const s2 = new Session({ provider, base: emptyDraft(), maxRequests: 2 });
  assert.equal((await s2.ask("an FCU with its sensor on UI1")).problems.length, 1);
  assert.equal(s2.requests, 2);
});
test("the prompt picks the matching example", () => {
  assert.match(systemText("rooftop unit"), /Worked example: Rooftop/);
  assert.match(systemText("an AHU"), /Worked example: Constant-volume/);
});
