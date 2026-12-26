// Builds what the AI reads. Everything goes in one message pair, so a free account with
// a small daily request limit can still finish an application.
import { catalog, NOT_FOR_BOARD } from "./catalog.js";
import { describeAll } from "./draft.js";
import { needsPlan } from "./plan.js";

let know;                                                     // {rules, scripts, examples:{fcu,rtu,ahu}}
export const setKnowledge = k => { know = k; };
export const example = name => structuredClone(know.examples[name]);

const WORDS = [
  ["ahu", /\bahu\b|air[- ]handl/i],
  ["rtu", /\brtu\b|roof ?top|packaged unit|compressor|\bdx\b|economi[sz]er/i],
  ["fcu", /\bfcu\b|fan[- ]coil/i],
];
export const pickExample = request => (WORDS.find(([, re]) => re.test(request)) || ["fcu"])[0];

function catalogText() {
  const slot = s => `${s.name}${s.type === "bool" ? "?" : ""}${s.dir === "out" ? "" : "=" + (s.type === "bool" ? !!s.def : s.def)}`;
  const lines = catalog().types.filter(t => !NOT_FOR_BOARD.has(t.name)).map(t => {
    if (t.name === "CurveFit") return "CurveFit | in: in=0 | config: nPts=2 (2-15), then x1,y1 .. x15,y15 with x rising | out: out";
    const part = dir => t.slots.filter(s => s.dir === dir).map(slot).join(", ");
    return [t.name, ...["in", "config", "out"].map(d => part(d) && `${d}: ${part(d)}`).filter(Boolean)].join(" | ");
  });
  return "# Object types\nname=default; ? marks true/false.\n" + lines.join("\n");
}

const lines = list => list.map(x => JSON.stringify(x)).join("\n");

export function systemText(request) {
  const name = pickExample(request), ex = example(name);
  return [know.rules.trim(), catalogText(), know.scripts.trim(),
    `# Worked example: ${ex.summary}\nIt passes every check. Adapt it to the request; do not copy parts the user does not need.\nedits:\n${lines(ex.edits)}\nOne of its tests:\n${JSON.stringify(ex.tests[0])}`,
  ].join("\n\n");
}

export function requestText(request, base) {
  const scripts = (base.scripts || []).map(s => ({ op: "script", name: s.name, src: s.src.trimEnd().split("\n") }));
  const sheet = base.objects.length || scripts.length
    ? `# The user's current wiresheet\n${scripts.length ? `Scripts, written like edits:\n${lines(scripts)}\n` : ""}${base.objects.length} objects, written like "add" edits:\n${lines(describeAll(base))}\n\nMake the change below to this sheet.`
    : "The wiresheet is empty. Create the application below.";
  const first = needsPlan(base, request) ? "\n\nThe user has not seen the I/O yet, so reply with a plan (io and questions, no edits)." : "";
  return `${sheet}\n\n# Request\n${request}${first}`;
}

export function fixText(problems, hints = []) {
  return `The draft is not ready. Problems found:\n${problems.map(p => "- " + p).join("\n")}${hints.length ? `\n\nSignal values when a test first failed:\n${hints.join("\n")}` : ""}\n\nReply with the complete corrected JSON object, all edits and tests included. The edits are applied again to the original wiresheet, not to your last draft. Change a test only if the test itself is wrong. If you were planning, reply with the corrected plan.`;
}
