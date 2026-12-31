// Planning: the I/O list and the choices, before anything is built.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { evaluateReply, Session } from "../src/agent.js";
import { answerText, ioList, needsPlan } from "../src/plan.js";
import { example, systemText } from "../src/prompt.js";
import { cases, planCases, baseOf, judgePlan } from "../eval/judge.js";

const fcu = () => applyEdits(emptyDraft(), example("fcu").edits).draft;
const plan = (r, base = emptyDraft(), request) => evaluateReply(base, JSON.stringify(r), request);
const io = [{ terminal: "ui 2", name: "Status", signal: "dry contact", optional: true }, { terminal: "UI1", name: "Room", signal: "10k type 2" }, { terminal: "DO1", name: "Fan" }];

test("a plan is tidied: terminals sorted, options and recommendations kept", () => {
  const p = plan({ summary: "s", io, questions: [{ ask: "Pipes?", options: ["2-pipe", "4-pipe", "4-pipe"], recommended: 1 }, { ask: "Extras?", options: ["a", "b", "c"], recommended: [0, 2, 9], multi: true }, "Setpoint?"] }).plan;
  assert.deepEqual(p.io.map(x => x.terminal), ["UI1", "UI2", "DO1"]);
  assert.deepEqual(p.questions.map(q => [q.options.length, q.recommended]), [[2, [1]], [3, [0, 2]], [0, []]]);
  assert.deepEqual(p.count, { UI: 2, AO: 0, DO: 1 });
});
test("wrong terminals go back to the AI", () => {
  const bad = (x, base) => plan({ io: x, questions: ["q?"] }, base).problems.join();
  assert.match(bad([{ terminal: "UI17", name: "A" }]), /no UI17/);
  assert.match(bad([{ terminal: "AO1", name: "A" }, { terminal: "AO1", name: "B" }]), /both A and B/);
  assert.match(bad([{ terminal: "GPIO4", name: "A" }]), /needs "terminal"/);
  assert.match(bad([{ terminal: "UI1", name: "Humidity" }], fcu()), /already used by RoomTemp/);
  assert.match(bad([]), /list the points/);
});
test("counts what the sheet already uses, and says when the board is too small", () => {
  assert.deepEqual(plan({ io: [{ terminal: "UI4", name: "Humidity" }, { terminal: "UI1", name: "RoomTemp" }] }, fcu()).plan.count, { UI: 4, AO: 3, DO: 1 });
  const many = Array.from({ length: 10 }, (_, i) => ({ terminal: i < 8 ? "DO" + (i + 1) : "DO", name: "R" + i }));
  assert.deepEqual(plan({ io: many }).plan.over, ["10 DO are needed; the board has 8"]);
});
test("edits that come with open questions are not built", () => {
  const r = plan({ ...example("fcu"), io, questions: ["Which valve?"] });
  assert.ok(r.plan && !r.program);
});
test("a vague new application must be planned; a clear one, a change or 'you choose' need not", () => {
  const empty = emptyDraft();
  assert.ok(needsPlan(empty, "fan coil unit"));
  assert.ok(!needsPlan(empty, "FCU, room sensor UI1") && !needsPlan(fcu(), "add humidity") && !needsPlan(empty, "FCU, you choose"));
  assert.match(plan(example("fcu"), empty, "fan coil unit").problems[0], /plan/);
  for (const c of cases) assert.ok(!needsPlan(baseOf(c), c.request), c.id);
});
test("conversation: vague request, plan, choices, build", async () => {
  const sent = [], replies = [example("fcu"), { summary: "FCU", io, questions: [{ ask: "Pipes?", options: ["2", "4"], recommended: 1 }] }, example("fcu")];
  const s = new Session({ base: emptyDraft(), provider: { send: async m => { sent.push(structuredClone(m.messages)); return { text: JSON.stringify(replies.shift()) }; } } });
  const a = await s.ask("fan coil unit");
  assert.ok(a.plan); assert.equal(s.requests, 2);
  const b = await s.ask(answerText(a.plan.questions, ["4"], "PT1000 sensor"));
  assert.ok(b.program); assert.match(sent[2].at(-1).text, /Pipes\? 4\nAlso: PT1000/);
});
test("an AI that will not plan is nudged once, not blocked", async () => {
  const s = new Session({ base: emptyDraft(), provider: { send: async () => ({ text: JSON.stringify(example("fcu")) }) } });
  assert.ok((await s.ask("fan coil unit")).program); assert.equal(s.requests, 2);
});
test("the final I/O list comes from the program itself", () => {
  assert.deepEqual(ioList(fcu()).map(p => p.terminal), ["UI1", "UI2", "UI3", "AO1", "AO2", "AO3", "DO1"]);
  assert.equal(ioList(fcu())[0].signal, "10k type 2");             // left at its default
  assert.equal(ioList(applyEdits(emptyDraft(), example("ahu").edits).draft)[4].signal.slice(0, 8), "0-10 V, ");
});
test("the plan cases can be judged, and building or asking without options fails them", () => {
  for (const c of planCases) assert.deepEqual(judgePlan(c, { problems: [], program: {} }), ["built without asking"]);
  const good = plan({ io: [{ terminal: "UI1", name: "RoomTemp" }, { terminal: "DO1", name: "Fan" }, { terminal: "AO1", name: "CoolValve" }],
    questions: [{ ask: "Coil?", options: ["2-pipe", "4-pipe"] }, { ask: "Valves?", options: ["modulating", "on/off"] }, { ask: "Fan?", options: ["one speed", "3 speed"] }] });
  assert.deepEqual(judgePlan(planCases[0], good), []);
  assert.ok(judgePlan(planCases[1], good).length);
});
test("the prompt stays small enough for free accounts", () => assert.ok(systemText("ahu").length < 40000, String(systemText("ahu").length)));

test("after a service failure, retry sends the same choices again and builds", async () => {
  const sent = [], plan = { summary: "p", io: [{ terminal: "UI1", name: "RoomTemp", signal: "10k type 2" }], questions: [{ ask: "Fan?", options: ["A", "B"], recommended: 0 }] };
  const replies = [plan, null, example("fcu")];
  const s = new Session({ base: emptyDraft(), provider: { send: async m => { sent.push(structuredClone(m.messages)); const r = replies.shift(); if (!r) throw new Error("busy"); return { text: JSON.stringify(r) }; } } });
  assert.ok((await s.ask("fan coil unit")).plan);
  await assert.rejects(s.ask("Build it now with these choices:\n- Fan? B"), /busy/);
  assert.deepEqual((await s.retry()).problems, []);
  assert.deepEqual(sent[2], sent[1]);
  assert.match(sent[2].at(-1).text, /Fan\? B/);
});
test("after the last fix round, retry gives the AI more rounds with the problems", async () => {
  const sent = [], bad = { ...example("fcu"), tests: [] }, replies = [bad, bad, example("fcu")];
  const s = new Session({ base: emptyDraft(), maxRequests: 2, provider: { send: async m => { sent.push(structuredClone(m.messages)); return { text: JSON.stringify(replies.shift()) }; } } });
  assert.ok((await s.ask("fan coil unit, just build it")).problems.length);
  assert.deepEqual((await s.retry()).problems, []);
  assert.match(sent[2].at(-1).text, /no tests/);
});
test("the planning step gets the short instructions, building gets them all", async () => {
  const sys = [], io = [{ terminal: "UI1", name: "RoomTemp", signal: "10k type 2" }], questions = [{ ask: "Fan?", options: ["A", "B"], recommended: 0 }];
  const run = async (replies, ...asks) => { sys.length = 0; const s = new Session({ base: emptyDraft(), provider: { send: async m => { sys.push(m.system); return { text: JSON.stringify(replies.shift()) }; } } }); for (const a of asks) await s.ask(a); return sys; };
  const [plan, build] = await run([{ summary: "p", io, questions }, example("fcu")], "fan coil unit", "Build it now");
  assert.ok(plan.length < build.length / 2, `${plan.length} of ${build.length}`);
  for (const part of ["How to plan", "# Board", "# What a good application includes", "time schedule"]) assert.ok(plan.includes(part), part);
  assert.ok(!plan.includes("# Object types") && build.includes("# Object types") && build.includes("# Worked example"));
  const nudged = await run([example("fcu"), example("fcu")], "fan coil unit");       // builds although asked to plan
  assert.ok(nudged[1].includes("# Object types"));
  assert.ok((await run([example("fcu")], "fan coil unit, sensor UI1"))[0].includes("# Object types"));
});
