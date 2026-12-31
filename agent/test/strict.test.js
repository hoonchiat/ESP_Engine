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
  const r = layout(applyEdits(d, [add("Extra", "Not", { a: "@Schedule.run" })]).draft);
  for (const o of d.objects) { const n = r.objects.find(x => x.id === o.id); assert.deepEqual([n.x, n.y], [o.x, o.y]); }
});
test("scenarios report bad tests as errors, not passes", () => {
  const d = applyEdits(emptyDraft(), example("fcu").edits).draft;
  const cold = runScenario(d, { name: "x", steps: [{ t: 0, set: { Schedule: "occupied" } }], expect: [{ t: 60, is: { CoolValve: ">50" } }] });
  assert.ok(!cold.error && !cold.pass && cold.trace.some(l => l === "RoomTemp was not given in the test, so it read 22"), "a sensor left out reads 22, and the report says so");
  assert.ok(cold.trace.some(l => /^CoolValve \(BoardAnalogOutput\) is 0: in16=/.test(l)), "the report shows the signals behind the failed check");
  assert.match(runScenario(d, { name: "x", steps: [{ t: 0, set: { CoolPID: 5 } }], expect: [{ t: 1, is: { FanStart: true } }] }).error, /cannot be set/);
  assert.equal(runScenario(d, { name: "x", steps: [{ t: 0, set: { RoomTemp: 27, Schedule: "occupied" } }], expect: [{ t: 60, is: { CoolValve: 0 } }] }).pass, false);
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

test("removing a block never leaves what it fed dead in silence", () => {
  const base = applyEdits(emptyDraft(), [add("In", "UniversalContact", { ch: 1 }), add("Call", "Not", { a: "@In" }), add("Out", "BoardBinaryOutput", { ch: 1, in16: "@Call" })]).draft;
  assert.match(applyEdits(base, [{ op: "remove", name: "Call" }]).errors[0], /Out\.in16 was wired to Call\.out/);
  assert.deepEqual(applyEdits(base, [{ op: "remove", name: "Call" }, { op: "update", name: "Out", set: { in16: "@In" } }]).errors, []);
  assert.deepEqual(applyEdits(base, [{ op: "remove", name: "Call" }, { op: "remove", name: "Out" }]).errors, []);
  const swapped = applyEdits(base, [{ op: "remove", name: "Call" }, add("Call", "And", { a: "@In", b: "@In" })]);
  assert.deepEqual(swapped.errors, []);
  assert.ok(swapped.draft.links.some(l => l.src === "Call" && l.dst === "Out" && l.dstSlot === "in16"), "a replaced block keeps its wires");
});

test("a missing comma or bracket is put back, a cut-off reply is not", () => {
  const good = { edits: [{ op: "add", set: { a: "x}{" } }, { op: "add" }], tests: [{ expect: [{ t: 1, is: { A: true } }] }] }, s = JSON.stringify(good);
  assert.deepEqual(parseReply(s.replace("}},{", "}}{")), good, "comma between two edits");
  assert.deepEqual(parseReply(s.slice(0, -1) ), good, "last bracket missing");
  assert.deepEqual(parseReply(s.replace("true}}]}", "true}]}")), good, "bracket missing inside");
  assert.deepEqual(parseReply(s + "}"), good, "one bracket too many");
  assert.equal(parseReply(s.slice(0, 30)), null, "cut off in the middle of a text");
  assert.match(evaluateReply(emptyDraft(), '{"edits":[{"op" "add"}]}').problems[0], /right after: .*"op"/);
});

test("a change may not cut off an existing alarm or interlock in silence", () => {
  const base = applyEdits(emptyDraft(), [add("T", "UniversalInput", { ch: 1 }), add("C", "UniversalContact", { ch: 2 }), add("W", "UniversalContact", { ch: 3 }), add("Any", "Or", { a: "@T.fault", b: "@C" }), add("Alarm", "BoardBinaryOutput", { ch: 1, in16: "@Any" })]).draft;
  const run = edits => evaluateReply(base, JSON.stringify({ edits, tests: [{ name: "x", steps: [{ t: 0, set: { W: true } }], expect: [{ t: 2, is: { Alarm: true } }] }] }));
  assert.match(run([{ op: "update", name: "Any", set: { a: "@W" } }]).problems[0], /T\.fault used to go to Any\.a and now reaches nothing/);
  assert.match(run([{ op: "update", name: "Alarm", set: { in16: "@W" } }]).problems[0], /Any\.out used to go to Alarm\.in16/);
  const r = run([{ op: "update", name: "Any", set: { b: "@W" } }]);
  assert.deepEqual(r.problems, []);
  assert.match(r.check.warnings[0], /C\.out no longer controls anything/);
});

test("BMS points without a BACnetServer get a warning", () => {
  const sheet = applyEdits(emptyDraft(), [add("Occupied", "BACnetBV", { inst: 2 })]).draft;
  assert.match(checkDraft(sheet).warnings.join(), /no BACnetServer object, so the BMS cannot reach Occupied/);
  assert.doesNotMatch(checkDraft(applyEdits(sheet, [add("BACnet", "BACnetServer", {})]).draft).warnings.join(), /BACnetServer/);
});

test("Supervisor: modes, a lost BMS, after-hours and on/off schedules", () => {
  const sheet = (set = {}) => applyEdits(emptyDraft(), [add("BACnet", "BACnetServer", {}), add("Button", "UniversalContact", { ch: 1 }),
    add("Schedule", "Supervisor", { inst: 0, timeoutMin: 10, afterMin: 60, afterHours: "@Button", ...set }), add("Alarm", "BACnetBV", { inst: 0, in16: "@Schedule.fault" })]).draft;
  const run = (steps, expect, set) => assert.deepEqual(runScenario(sheet(set), { name: "x", steps, expect }).failures, []);
  const at = (t, mode, fault = false) => ({ t, is: { "Schedule.mode": mode, Alarm: fault } });
  assert.deepEqual(checkDraft(sheet()).errors, []);
  run([{ t: 0, set: { Schedule: "unoccupied" } }, { t: 100, set: { Schedule: "warm-up" } }, { t: 200, set: { Schedule: 1 } }, { t: 300, set: { MSV0: 4 } }, { t: 400, set: { Schedule: null } }],
    [at(50, 2), { t: 150, is: { "Schedule.warmUp": true, "Schedule.run": true, "Schedule.occupied": false } }, at(250, 1), { t: 350, is: { "Schedule.coolDown": true, "Schedule.run": true } }, at(450, 1)]);
  // lost: the time runs from the last write; the first new write ends the alarm
  run([{ t: 0, set: { Schedule: "unoccupied" } }, { t: 300, set: { Schedule: "lost" } }, { t: 1500, set: { Schedule: "unoccupied" } }], [at(895, 2), at(905, 1, true), at(1505, 2)]);
  run([{ t: 0, set: { Schedule: "lost" } }], [at(5, 2), at(595, 2), at(605, 2, true)], { fallback: 2 });      // a restart: nothing was ever written
  run([{ t: 0, set: { Schedule: "lost" } }], [at(5000, 1)], { timeoutMin: 0 });
  // after hours: from the press, whatever the schedule does in between, also with the BMS lost
  run([{ t: 0, set: { Schedule: "unoccupied", Button: false } }, { t: 100, set: { Button: true } }, { t: 102, set: { Button: false } }], [at(95, 2), at(105, 1), at(3695, 1), at(3705, 2)]);
  run([{ t: 0, set: { Schedule: "lost", Button: false } }, { t: 1000, set: { Button: true } }], [at(995, 2, true), at(1005, 1, true), at(4595, 1, true), at(4605, 2, true)], { fallback: 2 });
  run([{ t: 0, set: { Schedule: "unoccupied", Button: true } }], [at(100, 2)]);                                // held at power-up
  run([{ t: 0, set: { Schedule: false } }, { t: 100, set: { BV3: true } }], [at(50, 2), at(150, 1)], { inst: 3, binary: true });
  for (const [v, re, set] of [["holiday", /use "occupied"/], [5, /use "occupied"/], ["warm-up", /with binary true/, { binary: true, inst: 3 }]])
    assert.match(runScenario(sheet(set), { name: "x", steps: [{ t: 0, set: { Schedule: v } }], expect: [at(1, 1)] }).error, re);
});

test("Supervisor: settings that cannot work are refused", () => {
  const check = (set, more = []) => checkDraft(applyEdits(emptyDraft(), [add("BACnet", "BACnetServer", {}), add("Schedule", "Supervisor", { inst: 0, ...set }), add("Fan", "BoardBinaryOutput", { ch: 1, in16: "@Schedule.run" }), ...more]).draft);
  assert.match(check({}).warnings.join(), /a lost BMS raises no alarm/);
  assert.match(check({ timeoutMin: 0 }).warnings.join(), /nobody notices/);
  assert.match(check({ fallback: 5 }).errors.join(), /fallback must be/);
  assert.match(check({ timeoutMin: -1 }).errors.join(), /timeoutMin must be/);
  assert.match(check({ inst: 8 }).errors.join(), /inst/);
  assert.match(check({ binary: true }, [add("B", "BACnetBV", { inst: 0, in16: "@Schedule.fault" })]).errors.join(), /BV0/);
  assert.deepEqual(check({}, [add("B", "BACnetBV", { inst: 0, in16: "@Schedule.fault" })]).errors, []);
  assert.match(check({}, [add("S2", "Supervisor", { inst: 0 })]).errors.join(), /MSV0/);
});
