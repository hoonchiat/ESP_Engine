// The shipped FCU, RTU and AHU recipes must build cleanly and pass all their scenarios.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { runScenario } from "../src/simulate.js";
import { example } from "../src/prompt.js";
import { unitMistakes } from "../src/plan.js";
import { layout, nodeHeight, NODE_W } from "../src/layout.js";

for (const units of ["metric", "imperial"]) for (const recipe of ["fcu", "rtu", "ahu", "vav", "szvav", "vavahu"]) {
  const ex = example(recipe, units), name = `${recipe} ${units}`;
  const { draft, errors } = applyEdits(emptyDraft(), ex.edits);
  test(`${name}: edits and checks are clean`, () => {
    assert.deepEqual(errors, []);
    const c = checkDraft(draft);
    assert.deepEqual(c.errors, []);
    assert.deepEqual(c.warnings.filter(w => !/^Ventilation: outdoor air is not set up yet|^Not connected yet/.test(w)), []);      // that is for the engineer
    assert.deepEqual(unitMistakes(draft, units), {});
  });
  test(`${name}: layout has no overlaps`, () => {
    const d = layout(structuredClone(draft));
    for (const a of d.objects) for (const b of d.objects) if (a !== b)
      assert.ok(a.x + NODE_W <= b.x || b.x + NODE_W <= a.x || a.y + nodeHeight(a) <= b.y || b.y + nodeHeight(b) <= a.y, `${a.name} overlaps ${b.name}`);
  });
  for (const t of ex.tests) test(`${name}: ${t.name}`, () => {
    const r = runScenario(draft, t);
    assert.equal(r.error, undefined);
    assert.deepEqual(r.failures, []);
  });
}
