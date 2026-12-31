// Every evaluation case must be solvable: its reference answer passes, and doing nothing fails.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { cases, scriptCases, baseOf, judge, judgeScript } from "../eval/judge.js";

test("there are 32 cases: 16 create, 16 modify", () => {
  assert.equal(cases.length, 32);
  assert.equal(cases.filter(c => c.base).length, 16);
});
for (const c of cases) test(c.id, () => {
  // "from": the reference answer is this recipe with the changes in "reference".
  const base = baseOf(c), { draft, errors } = applyEdits(c.from ? baseOf({ base: c.from }) : base, c.reference);
  assert.deepEqual(errors, []);
  assert.deepEqual(checkDraft(draft).errors, []);
  assert.deepEqual(judge(c, draft), []);
  assert.notDeepEqual(judge(c, base), []);
});
for (const c of scriptCases) test(c.id, () => {
  assert.deepEqual(judgeScript(c, c.reference), []);
  assert.notDeepEqual(judgeScript(c, c.src), []);
});
