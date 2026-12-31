// Judges a draft with tests the AI never sees. For a change, the recipe's own tests
// listed in "keep" must still pass, so that a change cannot break something else.
import "../src/node.js";
import { readFileSync } from "node:fs";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { runScenario } from "../src/simulate.js";
import { evaluateScript } from "../src/scriptagent.js";
import { example } from "../src/prompt.js";

export const cases = JSON.parse(readFileSync(new URL("cases.json", import.meta.url)));
// Vague requests, which must come back as a plan: the I/O list and choices.
export const planCases = JSON.parse(readFileSync(new URL("plan-cases.json", import.meta.url))).map(c => ({ ...c, plan: true }));
// Requests for the AI of the script editor.
export const scriptCases = JSON.parse(readFileSync(new URL("script-cases.json", import.meta.url))).map(c => ({ ...c, script: true, src: c.src ? c.src.join("\n") + "\n" : "loop() {\n}\n" }));
export const judgeScript = (c, src) => evaluateScript({}, JSON.stringify({ src, tests: c.tests })).problems;
export const baseOf = c => c.script ? { name: "Script1", src: c.src } : c.base ? applyEdits(emptyDraft(), example(c.base, c.units).edits).draft : emptyDraft();

export function judge(c, draft) {
  const keep = !c.base ? [] : example(c.base, c.units).tests.filter(t => c.keep === "all" || c.keep.includes(t.name));
  const out = [];
  for (const t of [...c.tests, ...keep]) {
    // A kept test does not know about sensors the change added: give those a normal value.
    const first = structuredClone(t), warm = c.units === "imperial" ? 72 : 22;
    if (keep.includes(t)) for (const o of draft.objects)
      if (o.type === "UniversalInput" && !(o.name in first.steps[0].set)) first.steps[0].set[o.name] = o.slots.units === 96 ? 450 : o.slots.scaleLow ?? warm;      // 96 = ppm: fresh air, not a dead sensor
    const r = runScenario(draft, first);
    if (!r.pass) out.push(`${t.name}: ${r.error || r.failures.join("; ")}`);
  }
  return out;
}

// A good plan names the points and asks about what decides the design, with options.
export function judgePlan(c, r) {
  if (r.problems.length) return ["not ready: " + r.problems.join(" | ")];
  if (!r.plan) return ["built without asking"];
  const has = (re, t) => new RegExp(re, "i").test(t), out = [];
  const io = r.plan.io.map(p => `${p.name.replace(/([a-z])([A-Z])/g, "$1 $2")} ${p.signal} ${p.why}`).join("\n");
  const asked = r.plan.questions.map(q => [q.ask, ...q.options].join(" ")).join("\n");
  for (const p of c.points) if (!has(p, io)) out.push(`no point for ${p}`);
  for (const t of c.topics) if (!has(t, asked)) out.push(`does not ask about ${t}`);
  if (r.plan.questions.some(q => q.options.length < 2)) out.push("a question has no options");
  if (r.plan.questions.length > 5) out.push("more than five questions");
  return out;
}
