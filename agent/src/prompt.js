// Builds what the AI reads. Everything goes in one message pair, so a free account with
// a small daily request limit can still finish an application.
import { catalog, compileScript, NOT_FOR_BOARD } from "./catalog.js";
import { describeAll } from "./draft.js";
import { needsPlan } from "./plan.js";

let know;                                                     // {rules, scripts, scriptRules, examples:{fcu,rtu,ahu}}
export const setKnowledge = k => { know = k; };
export const example = name => structuredClone(know.examples[name]);

const WORDS = [
  ["ahu", /\bahu\b|air[- ]handl/i],
  ["rtu", /\brtu\b|roof ?top|packaged unit|compressor|\bdx\b|economi[sz]er/i],
  ["fcu", /\bfcu\b|fan[- ]coil/i],
];
export const pickExample = request => (WORDS.find(([, re]) => re.test(request)) || ["fcu"])[0];

function typeLine(t) {
  const slot = s => `${s.name}${s.type === "bool" ? "?" : ""}${s.dir === "out" ? "" : "=" + (s.type === "bool" ? !!s.def : s.def)}${s.doc ? ` (${s.doc})` : ""}`;
  const part = dir => t.slots.filter(s => s.dir === dir).map(slot).join(", ");
  return [t.name, ...["in", "config", "out"].map(d => part(d) && `${d}: ${part(d)}`).filter(Boolean)].join(" | ");
}

function catalogText() {
  const lines = catalog().types.filter(t => !NOT_FOR_BOARD.has(t.name)).map(t =>
    t.name === "CurveFit" ? "CurveFit | in: in=0 | config: nPts=2 (2-15), then x1,y1 .. x15,y15 with x rising | out: out" : typeLine(t));
  return "# Object types\nname=default; ? marks true/false.\n" + lines.join("\n");
}

const lines = list => list.map(x => JSON.stringify(x)).join("\n");

export function systemText(request) {
  const name = pickExample(request), ex = example(name);
  return [know.rules.trim(), catalogText(),
    `# Worked example: ${ex.summary}\nIt passes every check. Adapt it to the request; do not copy parts the user does not need.\nedits:\n${lines(ex.edits)}\nOne of its tests:\n${JSON.stringify(ex.tests[0])}`,
  ].join("\n\n");
}

export function requestText(request, base) {
  const scripts = (base.scripts || []).map(s => typeLine({ name: "Script:" + s.name, slots: compileScript(s.src).slots || [] }));
  const sheet = base.objects.length || scripts.length
    ? `# The user's current wiresheet\n${scripts.length ? `The user's scripts, as object types:\n${scripts.join("\n")}\n` : ""}${base.objects.length} objects, written like "add" edits:\n${lines(describeAll(base))}\n\nMake the change below to this sheet.`
    : "The wiresheet is empty. Create the application below.";
  const first = needsPlan(base, request) ? "\n\nThe user has not seen the I/O yet, so reply with a plan (io and questions, no edits)." : "";
  return `${sheet}\n\n# Request\n${request}${first}`;
}

// ---- the AI of the script editor ----
// script: {name, src, users, wired: [{slot, dir, type, with}]}
export const scriptSystem = () => know.scriptRules.trim() + "\n\n" + know.scripts.trim();
export function scriptRequest(request, { name, src, users = 0, wired = [] }) {
  const r = compileScript(src);
  return [`# The script ${name}, as it is in the editor\n${src.trimEnd()}\n# End of the script`,
    !r.ok && `It has a mistake now: line ${r.line}: ${r.error}`,
    users ? `${users} object${users === 1 ? " uses" : "s use"} it.${wired.length ? ` Wired: ${wired.map(w => `${w.slot} (${w.dir === "in" ? "from" : "to"} ${w.with})`).join(", ")}.` : ""}` : "No object uses it yet.",
    `# Request\n${request}`].filter(Boolean).join("\n\n");
}
// part: ask for the corrections only (correct.js puts them into the last draft). fixed: problems of earlier rounds.
const again = fixed => fixed?.length ? `\n\nYou solved these before; do not bring them back:\n${fixed.map(p => "- " + p).join("\n")}` : "";
export const scriptFix = (problems, hints, { part, fixed } = {}) => `The script is not ready. Problems found:\n${problems.map(p => "- " + p).join("\n")}${again(fixed)}\n\n${part
  ? `Reply with a JSON object that holds only the corrections:
{"correction":true,"src":["the whole text of the script, only if it changes"],"tests":[only the tests that change, each one complete and under its old name]}
Everything you leave out stays as it is. "drop":["test name"] takes a test out.`
  : `Reply with the complete corrected JSON object, with the whole text in "src" and all tests.`} Change a test only if the test itself is wrong.`;

export function fixText(problems, hints = [], { part, fixed } = {}) {
  return `The draft is not ready. Problems found:\n${problems.map(p => "- " + p).join("\n")}${hints.length ? `\n\nSignal values when a test first failed:\n${hints.join("\n")}` : ""}${again(fixed)}\n\n${part
    ? `Reply with a JSON object that holds only the corrections:
{"correction":true,"edits":[{"op":"update","name":"CoolPID","set":{"Kp":20}}],"tests":[]}
- "edits": only what changes. For an object of your draft use "update" with only the slots that change; null takes a slot out of the draft. Use "add" for a new object and "remove" for one that has to go.
- "tests": only the tests that change, each one complete and under its old name.
- "drop":["name"] takes back your earlier edits of that object, or a test.
- Everything you leave out stays as it is in your draft. Do not repeat it. Change a test only if the test itself is wrong.`
    : "Reply with the complete corrected JSON object, all edits and tests included. The edits are applied again to the original wiresheet, not to your last draft. Change a test only if the test itself is wrong. If you were planning, reply with the corrected plan."}`;
}
