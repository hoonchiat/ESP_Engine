// Every evaluation case must be solvable: its reference answer passes, and doing nothing fails.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits } from "../src/draft.js";
import { checkDraft } from "../src/check.js";
import { cases, baseOf, judge } from "../eval/judge.js";

test("there are 22 cases: 10 create, 10 modify, 2 scripts", () => {
  assert.equal(cases.length, 22);
  assert.equal(cases.filter(c => c.base).length, 10);
});
for (const c of cases) test(c.id, () => {
  const base = baseOf(c), { draft, errors } = applyEdits(base, c.reference);
  assert.deepEqual(errors, []);
  assert.deepEqual(checkDraft(draft).errors, []);
  assert.deepEqual(judge(c, draft), []);
  assert.notDeepEqual(judge(c, base), []);
});
