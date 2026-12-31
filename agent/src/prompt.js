// Builds what the AI reads. Everything goes in one message pair, so a free account with
// a small daily request limit can still finish an application.
import { catalog, compileScript, NOT_FOR_BOARD, REMOTE_IN, REMOTE_BIND } from "./catalog.js";
import { describeAll } from "./draft.js";
import { needsPlan } from "./plan.js";

let know;                                                     // {rules, scripts, scriptRules, examples:{fcu,rtu,ahu,vav,szvav,vavahu}}
export const setKnowledge = k => { know = k; };
// The recipes are metric. "imperial" holds what differs: slots by object, scales of the sensors in the tests as [factor,
// offset], and tests that need values of their own.
export function example(name, units) {
  const { imperial: im, ...ex } = structuredClone(know.examples[name]);
  if (units !== "imperial") return ex;
  for (const e of ex.edits) Object.assign(e.set, im.set[e.name]);
  ex.tests = ex.tests.map(t => im.tests[t.name] || { ...t, steps: t.steps.map(s => ({ ...s, set: Object.fromEntries(Object.entries(s.set).map(([k, v]) => {
    const [f, add] = im.scale[k] || [1, 0];
    return [k, im.scale[k] && typeof v === "number" ? +(v * f + add).toFixed(1) : v];
  })) })) });
  return ex;
}

// The first that fits. An air handler is of the variable-volume kind when it serves boxes or holds a duct pressure.
const AHU = /\bahu\b|air[- ]handl/i;
const WORDS = [
  ["szvav", { test: r => AHU.test(r) && /single[- ]zone|one (large )?(room|zone|hall)/i.test(r) }],
  ["vavahu", { test: r => AHU.test(r) && /\bvav\b|variable[- ]air|(duct|static) pressure|multi(ple)?[- ]?zone|trim|guideline 36/i.test(r) }],
  ["ahu", AHU],
  ["rtu", /\brtu\b|roof ?top|packaged unit|compressor|\bdx\b|economi[sz]er/i],
  ["vav", /\bvav\b|terminal unit|reheat|variable[- ]air/i],
  ["fcu", /\bfcu\b|fan[- ]coil/i],
];
export const pickExample = request => (WORDS.find(([, re]) => re.test(request)) || ["fcu"])[0];

function typeLine(t) {
  const slot = s => `${s.name}${s.type === "bool" ? "?" : ""}${s.dir === "out" ? "" : "=" + (s.type === "bool" ? !!s.def : s.def)}${s.doc ? ` (${s.doc})` : ""}`;
  const part = dir => t.slots.filter(s => s.dir === dir && !(REMOTE_IN.has(t.name) && REMOTE_BIND.has(s.name))).map(slot).join(", ");
  return [t.name, ...["in", "config", "out"].map(d => part(d) && `${d}: ${part(d)}`).filter(Boolean)].join(" | ");
}

function catalogText() {
  const lines = catalog().types.filter(t => !NOT_FOR_BOARD.has(t.name)).map(t =>
    t.name === "CurveFit" ? "CurveFit | in: in=0 | config: nPts=2 (2-15), then x1,y1 .. x15,y15 with x rising | out: out" : typeLine(t));
  return "# Object types\nname=default; ? marks true/false.\n" + lines.join("\n");
}

const lines = list => list.map(x => JSON.stringify(x)).join("\n");

export function systemText(request, units) {
  const name = pickExample(request), ex = example(name, units);
  return [know.rules.trim(), catalogText(),
    `# Worked example: ${ex.summary}\nIt passes every check. Adapt it to the request; do not copy parts the user does not need.\nedits:\n${lines(ex.edits)}\nOne of its tests:\n${JSON.stringify(ex.tests[0])}`,
  ].join("\n\n");
}

// For the planning step: how to plan, the board and what a good application includes. Building needs far more.
const section = title => { const t = know.rules.split(/^(?=# )/m).find(s => s.startsWith(`# ${title}\n`)); if (!t) throw new Error(`the rules have no section "${title}"`); return t.trim(); };
export function planText() {
  return [know.rules.split(/^# /m)[0].trim(), ...["Reply format", "Units", "Board", "What a good application includes"].map(section)].join("\n\n");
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

// The user wants something else before the draft goes live: again only what changes.
const CHANGE = (what, request) => `The user has seen your last answer. It passed the checks and is not in use yet. The user now says:\n${request}\n\nDo that and keep the rest. Reply with a JSON object that holds only what changes:\n${what}
- Everything you leave out stays as it is in your last answer. Do not repeat it.
- "summary" and "assumptions": only if they change, and then complete.
- "tests": a test for the change, and those that no longer fit, each one complete; one with an old name replaces the old one. "drop":["name"] takes a test out.
- Only if you cannot do it without an answer from the user, reply with "questions" instead.`;
export const changeText = request => CHANGE(`{"correction":true,"edits":[{"op":"update","name":"CoolPID","set":{"Kp":20}}],"tests":[...]}
- "edits": for an object of your last answer use "update" with only the slots that change; null takes a slot out. Use "add" for a new object and "remove" for one that has to go.`, request);
export const scriptChange = request => CHANGE('{"correction":true,"src":["the whole text of the script, only if it changes"],"tests":[...]}', request);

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
