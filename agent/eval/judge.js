// Judges a draft with tests the AI never sees. For a change, the recipe's own tests
// listed in "keep" must still pass, so that a change cannot break something else.
import "../src/node.js";
import { readFileSync } from "node:fs";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { runScenario } from "../src/simulate.js";
import { example } from "../src/prompt.js";

export const cases = JSON.parse(readFileSync(new URL("cases.json", import.meta.url)));
export const baseOf = c => c.base ? applyEdits(emptyDraft(), example(c.base).edits).draft : emptyDraft();

export function judge(c, draft) {
  const keep = !c.base ? [] : example(c.base).tests.filter(t => c.keep === "all" || c.keep.includes(t.name));
  const out = [];
  for (const t of [...c.tests, ...keep]) {
    // A kept test does not know about sensors the change added: give those a normal value.
    const first = structuredClone(t);
    if (keep.includes(t)) for (const o of draft.objects)
      if (o.type === "UniversalInput" && !(o.name in first.steps[0].set)) first.steps[0].set[o.name] = o.slots.scaleLow ?? 22;
    const r = runScenario(draft, first);
    if (!r.pass) out.push(`${t.name}: ${r.error || r.failures.join("; ")}`);
  }
  return out;
}
