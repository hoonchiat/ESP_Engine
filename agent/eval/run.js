#!/usr/bin/env node
// Scores an AI on the 20 cases. Usage: node eval/run.js [--model NAME] [--only TEXT] [--delay SECONDS]
import "../src/node.js";
import { writeFileSync, mkdirSync } from "node:fs";
import { parseArgs } from "node:util";
import { Session } from "../src/agent.js";
import { gemini, DEFAULT_MODEL } from "../src/providers/gemini.js";
import { cases, baseOf, judge } from "./judge.js";

const { values: o } = parseArgs({ options: { model: { type: "string", default: DEFAULT_MODEL }, only: { type: "string", default: "" }, delay: { type: "string", default: "5" } } });
const results = [];
let stopped = "";
try {
  const provider = gemini({ key: process.env.GEMINI_API_KEY, model: o.model });
  for (const c of cases.filter(c => c.id.includes(o.only))) {
    const s = new Session({ provider, base: baseOf(c) });
    const t0 = Date.now();
    const r = await s.ask(c.request);
    const why = r.questions?.length ? ["asked: " + r.questions.join(" / ")] : r.problems.length ? ["not ready: " + r.problems.join(" | ")] : judge(c, r.draft);
    results.push({ id: c.id, pass: !why.length, requests: s.requests, tokens: s.usage, seconds: Math.round((Date.now() - t0) / 1000), why, reply: s.messages.at(-1).text });
    console.log(`${why.length ? "FAIL" : "PASS"}  ${c.id}  (${s.requests} request(s), ${results.at(-1).seconds} s)${why.map(w => "\n      " + w).join("")}`);
    await new Promise(r => setTimeout(r, +o.delay * 1000));
  }
} catch (e) { stopped = e.message; }
const pass = results.filter(r => r.pass).length;
console.log(`\n${o.model}: ${pass} of ${results.length} run passed; ${cases.length} cases exist. The target is 18 of 20.`);
if (stopped) { console.log("Stopped early: " + stopped); process.exitCode = 1; }
if (results.length) {
  mkdirSync(new URL("results/", import.meta.url), { recursive: true });
  writeFileSync(new URL(`results/${o.model.replace(/[^\w.-]/g, "_")}.json`, import.meta.url), JSON.stringify({ model: o.model, date: new Date().toISOString(), pass, run: results.length, results }, null, 1));
}
