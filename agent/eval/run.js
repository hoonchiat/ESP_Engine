#!/usr/bin/env node
// Scores an AI on the cases in cases.json. Usage: node eval/run.js [--service gemini|deepseek|openrouter|opencode] [--model NAME] [--only TEXT] [--delay SECONDS]
import "../src/node.js";
import { writeFileSync, mkdirSync } from "node:fs";
import { parseArgs } from "node:util";
import { Session } from "../src/agent.js";
import { gemini, DEFAULT_MODEL } from "../src/providers/gemini.js";
import { deepseek, DEEPSEEK_MODEL } from "../src/providers/deepseek.js";
import { opencode, OPENCODE_MODEL } from "../src/providers/opencode.js";
import { openrouter, OPENROUTER_MODEL } from "../src/providers/openrouter.js";
import { scriptLocal } from "../src/scriptagent.js";
import { scriptFix, scriptChange } from "../src/prompt.js";
import { cases, planCases, scriptCases, baseOf, judge, judgePlan, judgeScript } from "./judge.js";

const { values: o } = parseArgs({ options: { service: { type: "string", default: "gemini" }, model: { type: "string" }, only: { type: "string", default: "" }, delay: { type: "string", default: "5" } } });
const [make, key, usual] = o.service === "opencode" ? [c => opencode(c, fetch), process.env.OPENCODE_API_KEY, OPENCODE_MODEL] : o.service === "deepseek" ? [deepseek, process.env.DEEPSEEK_API_KEY, DEEPSEEK_MODEL] : o.service === "openrouter" ? [openrouter, process.env.OPENROUTER_API_KEY, OPENROUTER_MODEL] : [gemini, process.env.GEMINI_API_KEY, DEFAULT_MODEL];
o.model ||= usual;
const results = [];
const all = [...cases, ...planCases, ...scriptCases];
let stopped = "";
try {
  const provider = make({ key, model: o.model });
  for (const c of all.filter(c => c.id.includes(o.only))) {
    const s = new Session({ provider, base: baseOf(c), ...(c.script ? { tools: scriptLocal, fix: scriptFix, change: scriptChange } : {}) });
    const t0 = Date.now();
    let r = await s.ask(c.request);
    const planned = r.plan;
    if (planned && !c.plan) r = await s.ask("Use your recommendations, keep the terminals and values I gave, and build it now.");
    const why = c.plan ? judgePlan(c, r) : r.plan ? ["asked twice: " + r.plan.questions.map(q => q.ask).join(" / ")] : r.problems.length ? ["not ready: " + r.problems.join(" | ")] : c.script ? judgeScript(c, r.src) : r.draft ? judge(c, r.draft) : ["passed on to the script editor"];
    results.push({ id: c.id, pass: !why.length, planned: !!planned, requests: s.requests, tokens: s.usage, seconds: Math.round((Date.now() - t0) / 1000), why, reply: s.messages.at(-1).text });
    console.log(`${why.length ? "FAIL" : "PASS"}  ${c.id}  (${s.requests} request(s), ${results.at(-1).seconds} s)${why.map(w => "\n      " + w).join("")}`);
    await new Promise(r => setTimeout(r, +o.delay * 1000));
  }
} catch (e) { stopped = e.message; }
const pass = results.filter(r => r.pass).length;
console.log(`\n${o.model}: ${pass} of ${results.length} run passed; ${all.length} cases exist. The target is 90%.`);
if (stopped) { console.log("Stopped early: " + stopped); process.exitCode = 1; }
if (results.length) {
  mkdirSync(new URL("results/", import.meta.url), { recursive: true });
  writeFileSync(new URL(`results/${o.model.replace(/[^\w.-]/g, "_")}.json`, import.meta.url), JSON.stringify({ model: o.model, date: new Date().toISOString(), pass, run: results.length, results }, null, 1));
}
