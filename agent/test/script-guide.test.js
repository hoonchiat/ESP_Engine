// Every example in the Script Guide compiles, and the larger ones do what they say.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { compileScript } from "../src/catalog.js";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { evaluateReply } from "../src/agent.js";

const guide = readFileSync(new URL("../../docs/v2/SCRIPT_GUIDE.md", import.meta.url), "utf8").replace(/\r\n/g, "\n");
const blocks = [...guide.matchAll(/^ *```c\n([^]*?)^ *```/gm)].map(m => m[1]);
const example = title => { const at = guide.indexOf("### " + title); assert.ok(at > 0, title); return guide.slice(at).match(/```c\n([^]*?)```/)[1]; };
const check = (title, steps, expect) => test(title, () => {
  const r = evaluateReply(emptyDraft(), JSON.stringify({ summary: "s", edits: [{ op: "script", name: "Ex", src: example(title) }, { op: "add", name: "X", type: "Script:Ex" }],
    tests: [{ name: "t", steps: steps.map(([t, set]) => ({ t, set: x(set) })), expect: expect.map(e => ({ ...e, is: x(e.is) })) }] }));
  assert.deepEqual(r.problems, []);
});
const x = o => Object.fromEntries(Object.entries(o).map(([k, v]) => ["X." + k, v]));

test("every example compiles", () => {
  assert.ok(blocks.length >= 12, String(blocks.length));
  for (const src of blocks) { const r = compileScript(src); assert.ok(r.ok, `line ${r.line}: ${r.error}\n${src}`); }
});
check("Run hours with a service reminder", [[0, { Run: true, Limit: 1 }], [5400, { Run: false }], [6000, { ServiceDone: true }]],
  [{ t: 3000, is: { Service: false } }, { t: 5900, is: { Hours: "1.48..1.51", Service: true } }, { t: 6010, is: { Hours: 0, Service: false } }]);
check("Two pumps in lead/lag", [[0, { Request: true, Hours: 1 }], [5000, { Status2: false }], [6000, { Status2: true, Reset: true }]],
  [{ t: 3000, is: { Pump1: true, Pump2: false } }, { t: 4000, is: { Pump1: false, Pump2: true } }, { t: 5020, is: { Pump1: true, Pump2: false, Alarm: true } }, { t: 6010, is: { Alarm: false, Pump2: true } }]);
check("A start sequence", [[0, { Request: true }], [60, { DamperOpen: true }], [70, { FanStatus: true }], [600, { Request: false }]],
  [{ t: 50, is: { Damper: true, Fan: false } }, { t: 65, is: { Fan: true, HeatAllowed: false } }, { t: 80, is: { HeatAllowed: true } }, { t: 660, is: { Fan: true, HeatAllowed: false } }, { t: 730, is: { Fan: false, Damper: false } }]);
check("Average of the last 15 minutes", [[0, { In: 10 }], [10, { In: 25 }]], [{ t: 470, is: { Average: "16..20" } }, { t: 1200, is: { Average: "24.9..25.1" } }]);
check("Highest of four zone demands", [[0, { Zone1: 5, Zone3: 40, Zone4: 12 }]], [{ t: 5, is: { Highest: 40, Zone: 3 } }]);
