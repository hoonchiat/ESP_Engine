// The AI of the script editor: it writes the text of one script and nothing else.
import { parseReply } from "./agent.js";
import { compileScript } from "./catalog.js";
import { readPlan } from "./plan.js";
import { runScenarios } from "./simulate.js";
import { scriptSystem, scriptRequest } from "./prompt.js";

const OBJ = "Script";                                       // the one object that the tests run
const plain = s => s.replaceAll(OBJ + ".", "").replaceAll(`${OBJ} was stopped: Script:${OBJ} `, "the script was stopped: ");
const byObject = o => Object.fromEntries(Object.entries(o || {}).map(([k, v]) => [`${OBJ}.${k.split(".").pop()}`, v]));

// script: {name, src, users, wired}. Returns questions as a plan, or the checked text in src.
export function evaluateScript(script, text) {
  const reply = parseReply(text);
  if (!reply) return { reply: null, problems: ["the reply is not a valid JSON object (it may have been cut off)"] };
  if (reply.questions?.length) {
    const p = readPlan({ objects: [{}] }, { questions: reply.questions });
    if (p) return p.problems.length ? { reply, problems: p.problems } : { reply, plan: p.plan, problems: [] };
  }
  const src = (Array.isArray(reply.src) ? reply.src.join("\n") : typeof reply.src === "string" ? reply.src : "").replace(/\r\n?/g, "\n").trimEnd() + "\n";
  if (!src.trim()) return { reply, problems: ['"src" must be the whole text of the script, as a list of lines; you can only write the script, not objects or wires'] };
  const r = compileScript(src);
  if (!r.ok) return { reply, problems: [`line ${r.line}: ${r.error}; the line is: ${(src.split("\n")[r.line - 1] || "").trim().slice(0, 120)}`] };

  const list = Array.isArray(reply.tests) ? reply.tests : [];
  const own = list.map(t => ({ ...t, steps: Array.isArray(t?.steps) ? t.steps.map(s => ({ ...s, set: byObject(s?.set) })) : undefined, expect: Array.isArray(t?.expect) ? t.expect.map(e => ({ ...e, is: byObject(e?.is) })) : undefined }));
  const tests = runScenarios({ scan_ms: 50, scripts: [{ name: OBJ, src }], links: [], objects: [{ id: 1, type: "Script:" + OBJ, name: OBJ, order: 0, x: 0, y: 0, slots: {} }] }, own);
  const problems = tests.filter(t => !t.pass).map(t => plain(`test "${t.name}": ${t.error || t.failures.join("; ")}`));
  if (!tests.length) problems.push("there are no tests");
  const warnings = (script.wired || []).filter(w => { const s = r.slots.find(x => x.name === w.slot); return !s || s.dir !== w.dir || s.type !== w.type; })
    .map(w => `${w.slot} is wired ${w.dir === "in" ? "from" : "to"} ${w.with}. This text renames, removes or changes ${w.slot}, so saving it removes that wire.`);
  return { reply, src, tests, warnings, problems };
}

export const scriptLocal = { open: (request, script) => ({ system: scriptSystem(), text: scriptRequest(request, script) }), evaluate: evaluateScript };
