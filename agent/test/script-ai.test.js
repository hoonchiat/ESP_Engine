// The AI writing and changing scripts: edits, checks, tests, what the user sees.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft, fromProgram, toProgram, diff, find } from "../src/draft.js";
import { evaluateReply } from "../src/agent.js";
import { systemText, requestText } from "../src/prompt.js";
import { toSvg } from "../src/preview.js";
import { needsPlan } from "../src/plan.js";
import { readFileSync } from "node:fs";

const HOURS = ["input bool Run;", "output float Hours;", "config float First = 0;", "retain float total;", "loop() {", "  if (Run) total += dt / 3600;", "  Hours = First + total;", "}"];
const edits = [
  { op: "add", name: "FanStatus", type: "UniversalContact", set: { ch: 1, biInst: 0 } },
  { op: "add", name: "FanHours", type: "Script:RunHours", set: { Run: "@FanStatus", First: 10 } },
  { op: "script", name: "RunHours", src: HOURS },
  { op: "add", name: "HoursAV", type: "BACnetAV", set: { inst: 0, in16: "@FanHours", en16: true } },
];
const tests = [{ name: "counts", steps: [{ t: 0, set: { FanStatus: true } }, { t: 3600, set: { FanStatus: false } }], expect: [{ t: 3500, is: { "FanHours.Hours": ">10.9" } }, { t: 7200, is: { HoursAV: "10.95..11.05" } }] }];
const reply = (e, t = tests) => JSON.stringify({ summary: "s", edits: e, tests: t });
const built = () => applyEdits(emptyDraft(), edits).draft;
const problems = (base, e, t) => evaluateReply(base, reply(e, t)).problems.join("\n");

test("a new script with an object, wired and tested", () => {
  const r = evaluateReply(emptyDraft(), reply(edits));
  assert.deepEqual(r.problems, []);
  assert.deepEqual(r.changes.added, ["FanStatus (UniversalContact)", "FanHours (Script:RunHours)", "HoursAV (BACnetAV)", "script RunHours"]);
  assert.equal(r.scripts[0].src, HOURS.join("\n") + "\n");
  assert.equal(r.program.scripts.length, 1);
  assert.deepEqual(toProgram(fromProgram(r.program)), r.program);
  assert.match(toSvg(r.draft), /Hours/);
});

test("a changed script: slots by name, lost outputs must be settled", () => {
  const base = built(), change = [...HOURS]; change[2] = "config float First = 0; config int Service = 500;";
  const r = evaluateReply(base, reply([{ op: "script", name: "RunHours", src: change.join("\n") }]));
  assert.deepEqual(r.problems, []);
  assert.deepEqual(r.changes, { added: [], removed: [], changed: ["script RunHours: new text; 1 object restarts"] });
  assert.equal(find(r.draft, "FanHours").slots.First, 10);
  const gone = change.map(l => l.replace("Hours", "Total"));
  assert.match(problems(base, [{ op: "script", name: "RunHours", src: gone }]), /HoursAV\.in16 was wired to FanHours\.Hours, which your edits remove/);
  assert.equal(problems(base, [{ op: "script", name: "RunHours", src: gone }, { op: "update", name: "HoursAV", set: { in16: "@FanHours.Total" } }], [{ name: "x", steps: tests[0].steps, expect: [tests[0].expect[1]] }]), "");
  assert.deepEqual(diff(base, base), { added: [], removed: [], changed: [] });
});

test("mistakes come back with the line", () => {
  assert.match(problems(emptyDraft(), [{ op: "script", name: "RunHours", src: HOURS.map(l => l.replace("total +=", "totl +=")) }, ...edits.filter(e => e.op !== "script")]), /^edit 1 \(script RunHours\): line 6: 'totl' is not declared; the line is: if \(Run\) totl \+= dt \/ 3600;$/);
  assert.match(problems(emptyDraft(), [{ op: "add", name: "A", type: "Script:Nope" }]), /unknown type "Script:Nope"/);
  assert.match(problems(built(), [{ op: "removeScript", name: "RunHours" }]), /FanHours still uses this script/);
  const loop = HOURS.map(l => l.replace("Hours = First", "while (Run) { } Hours = First"));
  assert.match(problems(emptyDraft(), edits.map(e => e.op === "script" ? { ...e, src: loop } : e)), /FanHours was stopped: Script:RunHours line 7: /);
  assert.match(problems(built(), [{ op: "script", name: "RunHours", src: [...HOURS, "config int N = 1;"] }, { op: "update", name: "FanHours", set: { N: 1.5 } }]), /"N" needs a whole number/);
});

test("removing the object and its script", () => {
  const { draft, errors } = applyEdits(built(), [{ op: "remove", name: "FanHours" }, { op: "remove", name: "HoursAV" }, { op: "removeScript", name: "RunHours" }]);
  assert.deepEqual([errors, draft.scripts, draft.objects.length], [[], [], 1]);
});

test("a line break inside a text of the reply is repaired", () => {
  const raw = reply(edits.map(e => e.op === "script" ? { ...e, src: HOURS.join("\n") } : e)).replace(/\\n/g, "\n");
  assert.throws(() => JSON.parse(raw));
  assert.deepEqual(evaluateReply(emptyDraft(), raw).problems, []);
});

test("the AI is shown the language and the scripts of the sheet, and its example works", () => {
  assert.match(systemText("x"), /# Scripts[\s\S]*on_delay\(t, in, seconds\)/);
  assert.match(requestText("change it", built()), /"op":"script","name":"RunHours","src":\["input bool Run;"/);
  assert.equal(needsPlan(emptyDraft(), "write a script that counts run hours"), false);
  const md = readFileSync(new URL("../knowledge/scripts.md", import.meta.url), "utf8"), sample = md.split("\n").filter(l => /^\{"op":"(script|add)"/.test(l)).map(l => JSON.parse(l));
  assert.equal(sample.length, 2);
  assert.deepEqual(applyEdits(emptyDraft(), [{ op: "add", name: "FanStatus", type: "UniversalContact" }, ...sample]).errors, []);
});
