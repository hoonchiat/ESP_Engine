// Two AIs: the one of the wiresheet works with objects, the one of the script editor writes text.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft, fromProgram, toProgram, diff, find } from "../src/draft.js";
import { evaluateReply, Session } from "../src/agent.js";
import { evaluateScript, scriptLocal } from "../src/scriptagent.js";
import { systemText, requestText, scriptSystem, scriptRequest, scriptFix } from "../src/prompt.js";
import { toSvg } from "../src/preview.js";
import { needsPlan } from "../src/plan.js";
import { readFileSync } from "node:fs";

const HOURS = ["input bool Run;", "output float Hours;", "config float First = 0;", "retain float total;", "loop() {", "  if (Run) total += dt / 3600;", "  Hours = First + total;", "}"];
const src = HOURS.join("\n") + "\n";
const objects = [
  { op: "add", name: "FanStatus", type: "UniversalContact", set: { ch: 1, biInst: 0 } },
  { op: "add", name: "FanHours", type: "Script:RunHours", set: { Run: "@FanStatus", First: 10 } },
  { op: "add", name: "HoursAV", type: "BACnetAV", set: { inst: 0, in16: "@FanHours", en16: true } },
];
const withScript = () => ({ ...emptyDraft(), scripts: [{ name: "RunHours", src }] });
const built = () => applyEdits(withScript(), objects).draft;
const tests = [{ name: "counts", steps: [{ t: 0, set: { FanStatus: true } }, { t: 3600, set: { FanStatus: false } }], expect: [{ t: 3500, is: { "FanHours.Hours": ">10.9" } }, { t: 7200, is: { HoursAV: "10.95..11.05" } }] }];
const reply = (edits, t = tests) => JSON.stringify({ summary: "s", edits, tests: t });

test("the wiresheet AI adds, wires and tests objects of a script that exists", () => {
  const r = evaluateReply(withScript(), reply(objects));
  assert.deepEqual(r.problems, []);
  assert.deepEqual(r.changes, { added: ["FanStatus (UniversalContact)", "FanHours (Script:RunHours)", "HoursAV (BACnetAV)"], changed: [], removed: [] });
  assert.deepEqual(r.program.scripts, [{ name: "RunHours", src }]);
  assert.deepEqual(toProgram(fromProgram(r.program)), r.program);
  assert.match(toSvg(r.draft), /Hours/);
});

test("the wiresheet AI cannot write, change or remove the text of a script", () => {
  for (const e of [{ op: "script", name: "RunHours", src: HOURS }, { op: "script", name: "New", src: HOURS }, { op: "removeScript", name: "RunHours" }]) {
    const r = evaluateReply(built(), reply([e]));
    assert.match(r.problems.join(), /the text of a script cannot be written here/);
    assert.equal(r.program, undefined);
  }
  assert.match(evaluateReply(emptyDraft(), reply([{ op: "add", name: "A", type: "Script:Nope" }])).problems.join(), /unknown type "Script:Nope"/);
});

test("a request for code is passed on to the script editor", () => {
  const ask = script => evaluateReply(emptyDraft(), JSON.stringify({ summary: "s", script }), "write a script");
  assert.deepEqual(ask({ name: "Script:RunHours", request: " count " }).script, { name: "RunHours", request: "count" });
  assert.equal(ask({ name: "9", request: "count" }).script.name, "");
  assert.match(ask({ name: "RunHours" }).problems.join(), /needs "name" and "request"/);
  assert.equal(needsPlan(emptyDraft(), "write a script that counts run hours"), false);
});

test("each AI reads only what its work needs", () => {
  const sheet = systemText("x") + requestText("change it", built()), script = scriptSystem() + scriptRequest("change it", { name: "RunHours", src });
  assert.match(sheet, /Script:RunHours \| in: Run\?=false \| config: First=0 \| out: Hours, fault\?/);
  assert.doesNotMatch(sheet, /total \+=|on_delay\(t, in, seconds\)|"op":"script"/);
  assert.match(script, /on_delay\(t, in, seconds\)[\s\S]*total \+= dt/);
  assert.doesNotMatch(script, /UniversalInput|"op"/);
  assert.match(scriptRequest("x", { name: "A", src: "loop() { a = 1; }", users: 2, wired: [{ slot: "Run", dir: "in", type: "bool", with: "FanStatus.out" }] }), /mistake now: line 1: [\s\S]*2 objects use it\. Wired: Run \(from FanStatus\.out\)\./);
});

const T = [{ name: "counts", steps: [{ t: 0, set: { Run: true, First: 10 } }, { t: 3600, set: { Run: false } }], expect: [{ t: 7200, is: { Hours: "10.95..11.05" } }] }];
const judge = (o, script = {}) => evaluateScript(script, JSON.stringify({ summary: "s", src: HOURS, tests: T, ...o }));
const say = (o, script) => judge(o, script).problems.join("\n");

test("the script AI: text, compiled and tested by the names of its slots", () => {
  const r = judge({});
  assert.deepEqual([r.problems, r.warnings, r.src], [[], [], src]);
  assert.equal(judge({ src }).src, src);
  assert.match(say({ src: HOURS.map(l => l.replace("total +=", "totl +=")) }), /^line 6: 'totl' is not declared; the line is: if \(Run\) totl \+= dt \/ 3600;$/);
  assert.match(say({ tests: [] }), /there are no tests/);
  assert.match(say({ tests: [{ ...T[0], expect: [{ t: 60, is: { Hours: ">50" } }] }] }), /^test "counts": Hours at 60 s: expected ">50", got 10\.02$/);
  assert.match(say({ tests: [{ ...T[0], steps: [{ t: 0, set: { Speed: 1 } }] }] }), /has no slot "Speed"/);
  assert.match(say({ src: HOURS.map(l => l.replace("Hours = First", "while (Run) { } Hours = First")) }), /the script was stopped: line 7: /);
  for (const t of [null, {}, { steps: 1, expect: [null] }, { steps: [null], expect: [{ t: 1 }] }]) assert.equal(judge({ tests: [t] }).problems.length, 1);
});

test("the script AI: only text, and questions", () => {
  const r = judge({ src: undefined, edits: objects });
  assert.match(r.problems.join(), /you can only write the script, not objects or wires/);
  assert.equal(judge({ edits: objects }).program, undefined);
  const q = judge({ src: undefined, questions: [{ ask: "Which pump first?", options: ["One", "Two"], recommended: 1 }] });
  assert.deepEqual([q.problems, q.plan.io, q.plan.questions[0].recommended], [[], [], [1]]);
});

test("the script AI: a wire that would be lost is a warning", () => {
  const script = { wired: [{ slot: "Run", dir: "in", type: "bool", with: "FanStatus.out" }, { slot: "Hours", dir: "out", type: "float", with: "HoursAV.in16" }] };
  assert.deepEqual(judge({}, script).warnings, []);
  const r = judge({ src: HOURS.map(l => l.replace("Hours", "Total")), tests: [{ ...T[0], expect: [{ t: 7200, is: { Total: ">10" } }] }] }, script);
  assert.deepEqual(r.problems, []);
  assert.match(r.warnings.join(), /^Hours is wired to HoursAV\.in16\. .*removes that wire\.$/);
});

test("the script AI: a session asks for a correction", async () => {
  const answers = [HOURS.map(l => l.replace("total +=", "totl +=")), HOURS], seen = [];
  const provider = { send: async ({ messages }) => { seen.push(messages.at(-1).text); return { text: JSON.stringify({ summary: "s", src: answers.shift(), tests: T }) }; } };
  const r = await new Session({ provider, base: { name: "RunHours", src }, tools: scriptLocal, fix: scriptFix }).ask("count hours");
  assert.deepEqual(r.problems, []);
  assert.match(seen[1], /The script is not ready[\s\S]*'totl' is not declared/);
});

test("the sample answer in the script rules passes the checks", () => {
  const md = readFileSync(new URL("../knowledge/script-rules.md", import.meta.url), "utf8"), sample = md.split("\n").find(l => l.startsWith('{"summary"') && l.includes('"src"'));
  assert.deepEqual(evaluateScript({}, sample).problems, []);
});

test("a script changed by hand: what the sheet keeps", () => {
  const base = built(), gone = HOURS.map(l => l.replace("Hours", "Total"));
  assert.match(applyEdits(base, [{ op: "script", name: "RunHours", src: gone }]).errors.join(), /HoursAV\.in16 was wired to FanHours\.Hours, which your edits remove/);
  const { draft, errors } = applyEdits(base, [{ op: "script", name: "RunHours", src: [...HOURS, "// new"] }]);
  assert.deepEqual([errors, find(draft, "FanHours").slots.First], [[], 10]);
  assert.deepEqual(diff(base, draft).changed, ["script RunHours: new text; 1 object restarts"]);
});
