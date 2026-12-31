// Repair rounds: the AI sends only what changes, and the rest of its draft stays.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { correct, canCorrect } from "../src/correct.js";
import { Session } from "../src/agent.js";
import { scriptLocal } from "../src/scriptagent.js";
import { example, scriptFix, scriptChange } from "../src/prompt.js";
import { emptyDraft } from "../src/draft.js";

const draft = () => ({ summary: "s", edits: [
  { op: "add", name: "A", type: "PID", set: { Kp: 1, sp: "@T", enable: "@On" } },
  { op: "add", name: "B", type: "Not", set: { a: "@A" } },
  { op: "update", name: "Old", set: { a: 1 } }], tests: [{ name: "one", v: 1 }, { name: "two", v: 1 }] });
const fix = (edits, more) => correct(draft(), { correction: true, edits, ...more });

test("only the named slots change; null takes a slot out", () => {
  const r = fix([{ op: "update", name: "A", set: { Kp: 5, enable: null } }]);
  assert.deepEqual(r.edits[0], { op: "add", name: "A", type: "PID", set: { Kp: 5, sp: "@T" } });
  assert.deepEqual([r.edits.slice(1), r.tests, r.summary], [draft().edits.slice(1), draft().tests, "s"]);
  assert.ok(!("correction" in r));
});
test("an object that is added again keeps what the correction leaves out", () =>
  assert.deepEqual(fix([{ op: "add", name: "A", type: "PID", set: { Kp: 5 } }]).edits[0].set, { Kp: 5, sp: "@T", enable: "@On" }));
test("another type replaces the object", () =>
  assert.deepEqual(fix([{ op: "add", name: "B", type: "Or", set: { b: "@A" } }]).edits[1], { op: "add", name: "B", type: "Or", set: { b: "@A" } }));
test("null on an object of the user's sheet stays: it removes a wire there", () =>
  assert.deepEqual(fix([{ op: "update", name: "Old", set: { a: null } }]).edits[2], { op: "update", name: "Old", set: { a: null } }));
test("remove takes back an added object, but removes one of the user's sheet", () => {
  assert.deepEqual(fix([{ op: "remove", name: "B" }]).edits.map(e => e.name), ["A", "Old"]);
  assert.deepEqual(fix([{ op: "remove", name: "Old" }]).edits.at(-1), { op: "remove", name: "Old" });
  assert.deepEqual(fix([], { drop: ["Old", "two"] }), { ...draft(), edits: draft().edits.slice(0, 2), tests: [{ name: "one", v: 1 }] });
});
test("an object of the user's sheet that was to go stays when a correction changes it", () => {
  const last = { ...draft(), edits: [{ op: "remove", name: "Gone" }, ...draft().edits] };
  const r = correct(last, { correction: true, edits: [{ op: "update", name: "Gone", set: { a: "@A" } }] });
  assert.deepEqual(r.edits.filter(e => e.name === "Gone"), [{ op: "update", name: "Gone", set: { a: "@A" } }]);
});
test("a new object and a new test are added, a test of the same name is replaced", () => {
  const r = fix([{ op: "add", name: "C", type: "And" }], { tests: [{ name: "two", v: 2 }, { name: "three", v: 1 }] });
  assert.equal(r.edits.at(-1).name, "C");
  assert.deepEqual(r.tests.map(t => t.name + t.v), ["one1", "two2", "three1"]);
});
test("a short answer without the mark loses nothing; a whole new draft is taken as it is", () => {
  assert.equal(correct(draft(), { edits: [{ op: "update", name: "A", set: { Kp: 5 } }], tests: [] }).edits.length, 3);
  const whole = { ...draft(), summary: "new" };
  assert.equal(correct(draft(), whole), whole);
  const plan = { io: [{ terminal: "UI1" }], questions: [] };
  assert.equal(correct(draft(), plan), plan);
  assert.ok(!canCorrect({ questions: [{}] }) && !canCorrect(null) && canCorrect(draft()));
});

const session = (replies, more = {}) => {
  const sent = [];
  const s = new Session({ base: emptyDraft(), ...more, provider: { send: async m => { sent.push(structuredClone(m.messages)); const r = replies.shift(); if (!r) throw new Error("busy"); return { text: typeof r === "string" ? r : JSON.stringify(r) }; } } });
  return { s, sent };
};
const ASK = "4-pipe FCU, room sensor UI1, occupancy UI2, you choose";
const broken = () => { const d = structuredClone(example("fcu")); d.edits.find(e => e.name === "CoolPID").set.Kq = 1; return d; };
const repair = { correction: true, edits: [{ op: "update", name: "CoolPID", set: { Kq: null } }], tests: [] };

test("a session puts the correction in, checks everything, and goes on from the whole draft", async () => {
  const { s, sent } = session([broken(), repair]), r = await s.ask(ASK);
  assert.deepEqual(r.problems, []);
  assert.equal(r.tests.length, example("fcu").tests.length);
  assert.match(sent[1].at(-1).text, /no slot "Kq"[\s\S]*only the corrections/);
  assert.deepEqual(s.messages.map(m => m.role), ["user", "assistant"]);
  assert.deepEqual(JSON.parse(s.messages[1].text), example("fcu"));
});
test("a correction after a failure of the service still belongs to the draft", async () => {
  const { s } = session([broken(), null, repair]);
  await assert.rejects(s.ask(ASK), /busy/);
  const r = await s.retry();
  assert.deepEqual([r.problems, r.draft.objects.length], [[], example("fcu").edits.length]);
});
test("a new message instead drops the open question about corrections", async () => {
  const { s, sent } = session([broken(), null, example("fcu")]);
  await assert.rejects(s.ask(ASK), /busy/);
  assert.deepEqual((await s.ask("make it simpler")).problems, []);
  assert.deepEqual(sent[2].map(m => m.role), ["user", "assistant", "user"]);
  assert.equal(sent[2].at(-1).text, "make it simpler");
});
test("a correction that cannot be read is asked for again in full", async () => {
  const { s, sent } = session([broken(), "nonsense", example("fcu")]);
  assert.deepEqual((await s.ask(ASK)).problems, []);
  assert.match(sent[2].at(-1).text, /complete corrected JSON object/);
});
test("problems solved earlier are named, so that they do not come back", async () => {
  const second = { correction: true, edits: [{ op: "update", name: "CoolPID", set: { Kq: null } }, { op: "update", name: "HeatPID", set: { Zz: 1 } }] };
  const { s, sent } = session([broken(), second, { correction: true, edits: [{ op: "update", name: "HeatPID", set: { Zz: null } }] }]);
  assert.deepEqual((await s.ask(ASK)).problems, []);
  assert.match(sent[2].at(-1).text, /no slot "Zz"[\s\S]*solved these before[\s\S]*no slot "Kq"/);
});
test("a script: only the test that changes is sent", async () => {
  const src = ["input bool X;", "output bool Y;", "loop() { Y = X; }"], t = (name, Y) => ({ name, steps: [{ t: 0, set: { X: true } }], expect: [{ t: 2, is: { Y } }] });
  const { s } = session([{ summary: "s", src, tests: [t("a", true), t("b", false)] }, { correction: true, tests: [t("b", true)] }], { base: { name: "A", src: "" }, tools: scriptLocal, fix: scriptFix });
  const r = await s.ask("Y follows X");
  assert.deepEqual([r.problems, r.tests.map(x => x.name), r.src], [[], ["a", "b"], src.join("\n") + "\n"]);
});

// ---- a change the user asks for before the draft goes live ----
const gain = Kp => ({ correction: true, edits: [{ op: "update", name: "CoolPID", set: { Kp } }] });
test("a change to a draft that passed: only what changes is asked for, and the rest stays", async () => {
  const { s, sent } = session([example("fcu"), gain(33)]);
  await s.ask(ASK);
  const r = await s.ask("less cooling gain");
  assert.deepEqual([r.problems, r.tests.length], [[], example("fcu").tests.length]);
  assert.equal(r.draft.objects.find(o => o.name === "CoolPID").slots.Kp, 33);
  assert.match(sent[1].at(-1).text, /less cooling gain[\s\S]*holds only what changes/);
  assert.deepEqual(s.messages.map(m => m.role), ["user", "assistant"]);
  assert.match(s.messages[0].text, /your answer already does it:\nless cooling gain$/);
});
test("a change that brings a mistake is repaired, and the next change builds on it", async () => {
  const { s, sent } = session([example("fcu"), { correction: true, edits: [{ op: "update", name: "CoolPID", set: { Kp: 33, Kq: 1 } }] }, repair, gain(44)]);
  await s.ask(ASK);
  assert.equal((await s.ask("less gain")).draft.objects.find(o => o.name === "CoolPID").slots.Kp, 33);
  assert.match(sent[2][0].text, /less gain/);                 // the repair must not undo what the user wanted
  assert.equal((await s.ask("more gain")).draft.objects.find(o => o.name === "CoolPID").slots.Kp, 44);
  assert.match(s.messages[0].text, /less gain[\s\S]*more gain/);
});
test("a change is not lost when the service fails", async () => {
  for (const again of [s => s.retry(), s => s.ask("and quieter")]) {
    const { s, sent } = session([example("fcu"), null, gain(33)]);
    await s.ask(ASK);
    await assert.rejects(s.ask("less gain"), /busy/);
    assert.equal((await again(s)).draft.objects.find(o => o.name === "CoolPID").slots.Kp, 33);
    assert.match(sent[2].at(-1).text, /less gain/);
    assert.deepEqual(sent[2].map(m => m.role), ["user", "assistant", "user"]);
  }
});
test("the AI may ask back about a change; the answer still changes the same draft", async () => {
  const { s, sent } = session([example("fcu"), { summary: "?", questions: [{ ask: "Which valve?", options: ["cooling", "heating"], recommended: 0 }] }, gain(33)]);
  await s.ask(ASK);
  const q = await s.ask("slower valve");
  assert.equal(q.plan?.questions[0].ask, "Which valve?");
  const r = await s.ask("cooling");
  assert.deepEqual([r.problems, r.draft.objects.length], [[], example("fcu").edits.length]);
  assert.deepEqual(sent[2].map(m => m.role), ["user", "assistant", "user", "assistant", "user"]);
  assert.match(s.messages[0].text, /slower valve\ncooling$/);
  assert.equal(s.messages.length, 2);
});
test("a whole new answer to a change is taken as it is", async () => {
  const { s } = session([example("fcu"), { ...example("fcu"), summary: "anew" }]);
  await s.ask(ASK);
  assert.equal((await s.ask("write it anew")).reply.summary, "anew");
});
test("a change to a script keeps the tests that still fit", async () => {
  const t = (name, Y) => ({ name, steps: [{ t: 0, set: { X: true } }], expect: [{ t: 2, is: { Y } }] }), src = y => ["input bool X;", "output bool Y;", `loop() { Y = ${y}; }`];
  const { s, sent } = session([{ summary: "s", src: src("X"), tests: [t("a", true)] }, { correction: true, src: src("X && true"), tests: [t("b", true)] }], { base: { name: "A", src: "" }, tools: scriptLocal, fix: scriptFix, change: scriptChange });
  await s.ask("Y follows X");
  const r = await s.ask("change it");
  assert.deepEqual([r.problems, r.tests.map(x => x.name)], [[], ["a", "b"]]);
  assert.match(sent[1].at(-1).text, /"src":\["the whole text/);
});
