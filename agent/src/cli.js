#!/usr/bin/env node
import "./node.js";
import { readFileSync, writeFileSync } from "node:fs";
import { createInterface } from "node:readline/promises";
import { parseArgs } from "node:util";
import { emptyDraft, fromProgram } from "./draft.js";
import { checkDraft } from "./check.js";
import { toSvg } from "./preview.js";
import { systemText, requestText, fixText, example } from "./prompt.js";
import { Session, evaluateReply } from "./agent.js";
import { LIMITS, needsUnits, unitsLine, unitsOf } from "./plan.js";
import { gemini, DEFAULT_MODEL } from "./providers/gemini.js";

const HELP = `ai-wiresheet: describe an HVAC application, get a checked and simulated ESP_Engine program

With a Gemini key (set GEMINI_API_KEY):
  ai-wiresheet draft "4-pipe FCU, room sensor on UI1"          create
  ai-wiresheet draft "add a window contact" --sheet fcu.json   change an existing program

With any chat website, no key:
  ai-wiresheet prompt "4-pipe FCU" [--sheet s.json]   writes prompt.txt; paste it into the chat
  ai-wiresheet load reply.txt [--sheet s.json]        checks the saved answer

Without an AI:
  ai-wiresheet example NAME            write a ready-made application: fcu, rtu, ahu, vav, szvav or vavahu
  ai-wiresheet check sheet.json        check a program
  ai-wiresheet preview sheet.json      draw a program
  ai-wiresheet models                  list the Gemini models your key can use

Options:
  --sheet FILE    the current program (a wiresheet backup file works)
  --units NAME    metric or imperial, for a new application (asked when missing)
  --out NAME      name for the result files (default: draft)
  --model NAME    Gemini model (default: ${DEFAULT_MODEL})
  --requests N    most AI requests per question (default: 5)

Results are files on this computer. Nothing is sent to a controller.`;

const { values: opt, positionals: [cmd, arg] } = parseArgs({
  allowPositionals: true,
  options: { sheet: { type: "string" }, units: { type: "string" }, out: { type: "string", default: "draft" }, model: { type: "string", default: DEFAULT_MODEL }, requests: { type: "string", default: "5" }, help: { type: "boolean" } },
});

const readSheet = f => {
  const j = JSON.parse(readFileSync(f, "utf8"));
  return fromProgram(j.program || j);
};
const need = what => { if (!arg) throw new Error(`Missing ${what}. See ai-wiresheet --help`); return arg; };

async function withUnits(request, base) {
  if (opt.units && !["metric", "imperial"].includes(opt.units)) throw new Error("--units must be metric or imperial");
  let units = opt.units;
  if (!units && needsUnits(base, request)) {
    if (!process.stdin.isTTY) throw new Error("Metric or imperial units? Add --units metric or --units imperial");
    const rl = createInterface({ input: process.stdin, output: process.stdout });
    while (!units) { const a = (await rl.question("Metric or imperial units? [m/i] ")).trim().toLowerCase(); units = a.startsWith("m") ? "metric" : a.startsWith("i") ? "imperial" : ""; }
    rl.close();
  }
  return units ? `${request}\n\n${unitsLine(units)}` : request;
}

function showPlan(r) {
  if (r.reply.summary) console.log("\n" + r.reply.summary);
  if (r.plan.io.length) console.log("\nI/O needed:\n" + r.plan.io.map(p => `  ${p.terminal.padEnd(5)} ${p.name}, ${p.signal}${p.optional ? " (optional)" : ""}`).join("\n") + "\nTotal: " + Object.keys(LIMITS).map(k => `${r.plan.count[k]} of ${LIMITS[k]} ${k}`).join(", "));
  for (const o of r.plan.over) console.log("Does not fit: " + o);
  if (r.reply.assumptions?.length) console.log("\nWill assume:\n" + r.reply.assumptions.map(a => "  - " + a).join("\n"));
  r.plan.questions.forEach((q, i) => console.log(`\n${i + 1}. ${q.ask}${q.multi ? " (any number)" : ""}\n` + q.options.map((o, k) => `   ${"abcdefgh"[k]}) ${o}${q.recommended.includes(k) ? "  [recommended]" : ""}`).join("\n")));
}

function report(r, out) {
  if (r.script) return console.log(`\n${r.reply.summary || ""}\nScripts are written in the script editor of the wiresheet. Ask its AI:\n  ${r.script.request}`);
  if (r.reply?.summary) console.log("\n" + r.reply.summary);
  if (r.reply?.assumptions?.length) console.log("\nAssumed:\n" + r.reply.assumptions.map(a => "  - " + a).join("\n"));
  if (r.changes) for (const k of ["added", "changed", "removed"]) if (r.changes[k].length) console.log(`\n${k[0].toUpperCase() + k.slice(1)} (${r.changes[k].length}):\n` + r.changes[k].map(x => "  - " + x).join("\n"));
  if (r.tests?.length) console.log("\nSimulation:\n" + r.tests.map(t => `  ${t.pass ? "PASS" : "FAIL"}  ${t.name}`).join("\n"));
  if (r.check?.warnings.length) console.log("\nCheck these:\n" + r.check.warnings.map(w => "  - " + w).join("\n"));
  if (r.problems.length) { console.log("\nNOT READY:\n" + r.problems.map(p => "  - " + p).join("\n")); process.exitCode = 1; return; }
  if (!r.program) return;
  writeFileSync(out + ".json", JSON.stringify(r.program, null, 1));
  const names = list => new Set(list.map(x => x.split(/[ :]/)[0]));
  writeFileSync(out + ".svg", toSvg(r.draft, { added: r.changes.removed.length || r.changes.changed.length || r.changes.added.length < r.draft.objects.length ? names(r.changes.added) : new Set(), changed: names(r.changes.changed) }));
  console.log(`\nWrote ${out}.json and ${out}.svg`);
}

async function main() {
  if (opt.help || !cmd) return console.log(HELP);
  const base = opt.sheet ? readSheet(opt.sheet) : emptyDraft();
  if (cmd === "draft") {
    const s = new Session({ provider: gemini({ key: process.env.GEMINI_API_KEY, model: opt.model }), base, maxRequests: Math.max(1, +opt.requests || 5), log: m => console.log(m) });
    let r = await s.ask(await withUnits(need("a description"), base));
    while (r.plan) {
      showPlan(r);
      if (!process.stdin.isTTY) { process.exitCode = 3; return; }
      const rl = createInterface({ input: process.stdin, output: process.stdout });
      const answer = await rl.question('\nAnswer, for example "1b, 2a", or press Enter to build with the recommendations: ');
      rl.close();
      r = await s.ask(answer.trim() || "Use your recommendations and build it now.");
    }
    report(r, opt.out);
    console.log(`${s.requests} AI request(s), ${s.usage.input} tokens in (${s.usage.cached} of them repeated), ${s.usage.output} out`);
  } else if (cmd === "prompt") {
    const q = await withUnits(need("a description"), base);
    writeFileSync("prompt.txt", systemText(q + " " + base.objects.map(o => o.type + o.name).join(" "), unitsOf(base, q)) + "\n\n" + requestText(q, base) + "\n");
    console.log("Wrote prompt.txt. Paste it into the chat, save the answer as reply.txt, then run: ai-wiresheet load reply.txt" + (opt.sheet ? ` --sheet ${opt.sheet}` : ""));
  } else if (cmd === "load") {
    const r = evaluateReply(base, readFileSync(need("the answer file"), "utf8"));
    if (r.plan) { showPlan(r); return console.log("\nAnswer in the same chat, then load the new reply."); }
    report(r, opt.out);
    if (r.problems.length) { writeFileSync("fix.txt", fixText(r.problems) + "\n"); console.log("\nWrote fix.txt. Paste it into the same chat and load the new answer."); }
  } else if (cmd === "example") {
    if (!["fcu", "rtu", "ahu", "vav", "szvav", "vavahu"].includes(arg)) throw new Error("Choose fcu, rtu, ahu, vav, szvav or vavahu");
    const ex = example(arg);
    report(evaluateReply(emptyDraft(), JSON.stringify(ex)), opt.out);
  } else if (cmd === "check") {
    const c = checkDraft(readSheet(need("a program file")));
    for (const [k, list] of [["Errors", c.errors], ["Warnings", c.warnings], ["Feedback loops (one scan of delay)", c.feedback]]) if (list.length) console.log(`${k}:\n` + list.map(x => "  - " + x).join("\n"));
    if (!c.errors.length) console.log("The engine accepts this program."); else process.exitCode = 1;
  } else if (cmd === "preview") {
    writeFileSync(opt.out + ".svg", toSvg(readSheet(need("a program file"))));
    console.log(`Wrote ${opt.out}.svg`);
  } else if (cmd === "models") console.log((await gemini({ key: process.env.GEMINI_API_KEY }).models()).join("\n"));
  else throw new Error(`Unknown command "${cmd}". See ai-wiresheet --help`);
}
main().catch(e => { console.error("Error: " + e.message); process.exitCode = 1; });
