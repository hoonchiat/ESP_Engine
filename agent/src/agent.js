// request -> AI reply -> strict checks and simulation -> fix round if needed -> draft.
// The caller decides what happens to a draft; only one without problems may go live.
import { applyEdits, diff, orphans, toProgram } from "./draft.js";
import { checkDraft } from "./check.js";
import { runScenarios } from "./simulate.js";
import { layout } from "./layout.js";
import { ioList, needsPlan, readPlan, saysUnits, unitMistakes, unitsOf } from "./plan.js";
import { systemText, planText, requestText, fixText, changeText } from "./prompt.js";
import { canCorrect, correct } from "./correct.js";

// Small models drop a comma or a bracket now and then, or break a line inside a text. Puts back only those; what comes out
// still has to pass every check. A reply that was cut off is left alone.
function mend(t) {
  let out = "", inText = false, last = "";
  const open = [];
  for (let i = 0; i < t.length; i++) {
    const c = t[i];
    if (inText) { out += c === "\n" ? "\\n" : c === "\t" ? "\\t" : c === "\r" ? "" : c; if (c === "\\") out += t[++i] ?? ""; else if (c === '"') { inText = false; last = c; } continue; }
    if (/\s/.test(c)) { out += c; continue; }
    if (c === "{" || c === "[") { if (last === "}" || last === "]") out += ","; open.push(c === "{" ? "}" : "]"); }
    else if (c === "}" || c === "]") {
      while (open.length && open.at(-1) !== c && open.includes(c)) out += open.pop();
      if (open.at(-1) !== c) continue;                          // one bracket too many
      open.pop();
    } else if (c === '"') inText = true;
    out += c; last = c;
  }
  return inText || open.length > 3 || !/[}\]]/.test(last) ? null : out + open.reverse().join("");
}

export function parseReply(text) {
  const tries = [text, /```(?:json)?\s*([\s\S]*?)```/i.exec(text)?.[1], text.slice(text.indexOf("{"), text.lastIndexOf("}") + 1)];
  for (const t of [...tries, mend(tries[2])]) {
    if (!t) continue;
    try { const r = JSON.parse(t); if (r && typeof r === "object" && !Array.isArray(r)) return r; } catch { /* try the next form */ }
  }
  return null;
}

function where(text) {
  try { JSON.parse(text); } catch (e) {
    const at = +/position (\d+)/.exec(e.message)?.[1];
    if (at < text.length - 1) return `; the first mistake is right after: ${text.slice(Math.max(0, at - 60), at).replace(/\s+/g, " ")}`;
  }
  return " (it may have been cut off)";
}

// Judges one reply against the original sheet. problems is empty when it is ready.
// whole: the AI has to answer anew, corrections will not do.
// A reply with a plan (I/O list, questions) builds nothing. request is given for the first
// reply only: a vague new application should come back as a plan, not as a guess.
// units: "metric" or "imperial" when that is settled; temperatures of the change must be in it.
export function evaluateReply(base, text, request, units) {
  const reply = parseReply(text);
  if (!reply) return { reply: null, problems: ["the reply is not a valid JSON object" + where(text)] };
  // Text of scripts is the script editor's job: say what to ask there.
  if (reply.script && typeof reply.script === "object" && !reply.edits?.length) {
    const name = String(reply.script.name ?? "").replace(/^Script:/, "").replace(/\W/g, "").slice(0, 23), ask = String(reply.script.request ?? "").trim().slice(0, 4000);
    return ask ? { reply, script: { name: /^[A-Za-z]/.test(name) ? name : "", request: ask }, problems: [] } : { reply, problems: ['"script" needs "name" and "request"'] };
  }
  const p = readPlan(base, reply);
  if (p) return p.problems.length ? { reply, problems: p.problems } : { reply, plan: p.plan, problems: [] };
  if (request && needsPlan(base, request)) return { reply, whole: true, problems: ["the user named no terminals and has not seen the I/O yet: reply with a plan (io and questions, no edits) first"] };
  if (!Array.isArray(reply.edits) || !reply.edits.length) return { reply, problems: ['"edits" is empty'] };

  if (reply.edits.some(e => e?.op === "script" || e?.op === "removeScript")) return { reply, whole: true, problems: ['the text of a script cannot be written here; reply with "script" (name and request) and no edits, or do it with the listed object types'] };

  const { draft, errors } = applyEdits(base, reply.edits);
  if (errors.length) return { reply, problems: errors };
  const idle = orphans(base, draft), cut = idle.filter(o => !o.input);
  if (cut.length) return { reply, problems: cut.map(o => `${o.key} used to go to ${o.was} and now reaches nothing; combine it with the new signal (And, Or, Maximum, NumericSwitch), or remove its object if the request makes it unnecessary`) };
  const before = checkDraft(base), old = new Set(before.errors.concat(before.warnings));
  const check = checkDraft(draft, new Set(before.errors));
  check.warnings = check.warnings.filter(w => !old.has(w));      // only what this change brings
  check.warnings.unshift(...idle.map(o => `${o.key} no longer controls anything; it used to go to ${o.was}`));
  if (units) {
    const was = unitMistakes(base, units), all = unitsOf(base, "") !== units;      // a sheet that changes its units changes them everywhere
    check.errors.push(...Object.entries(unitMistakes(draft, units)).filter(([name]) => all || !was[name]).map(([, p]) => p));
  }
  if (check.errors.length) return { reply, check, problems: check.errors };
  const tests = runScenarios(draft, Array.isArray(reply.tests) ? reply.tests : []);
  const problems = tests.filter(t => !t.pass).map(t => `test "${t.name}": ${t.error || t.failures.join("; ")}`);
  if (!tests.length) problems.push("there are no tests");
  // What the AI needs to repair a failed test; too much detail for the user.
  const hints = tests.filter(t => t.trace.length).slice(0, 3).map(t => `test "${t.name}". ${t.trace.join("\n  ")}`);
  layout(draft);
  return { reply, draft, program: toProgram(draft), check, tests, changes: diff(base, draft), io: ioList(draft), problems, hints };
}

// What a session needs to do locally. In the page these run in a worker (web/worker.js).
export const local = {
  // plan: the shorter instructions that do until the user has answered the plan
  open: (request, base) => ({ system: systemText(request + " " + base.objects.map(o => o.type + o.name).join(" "), unitsOf(base, request)), text: requestText(request, base), ...(needsPlan(base, request) ? { plan: planText() } : {}) }),
  evaluate: evaluateReply,
};

export class Session {
  // provider.send({system, messages:[{role:"user"|"assistant", text}]}) -> {text, usage?}
  constructor({ provider, base, maxRequests = 5, log = () => {}, tools = local, fix = fixText, change = changeText }) {
    Object.assign(this, { provider, base, maxRequests, log, tools, fix, change, messages: [], wishes: [], requests: 0, usage: { input: 0, output: 0, cached: 0 } });
  }
  async ask(request) {
    if (!this.messages.length) {
      const first = await this.tools.open(request, this.base);
      this.system = first.system;
      this.planning = first.plan;
      this.first = request;
      this.messages.push({ role: "user", text: first.text });
    } else {
      if (this.last) this.messages.pop();                      // a question about corrections that was never answered
      this.last = null;                                        // the draft that the awaited corrections belong to
      this.planning = undefined;
      const { reply, problems = [], plan } = this.result || {};
      if (!problems.length && canCorrect(reply) && !this.wishes.length) { this.ready = reply; this.io = this.result.io; this.at = this.messages.length - 1; }
      else if (!this.wishes.length || problems.length) this.ready = null;
      if (this.ready) { this.wishes.push(request); this.last = this.ready; }       // a change to a draft that passed, or the answer to a question about it
      this.messages.push({ role: "user", text: this.ready ? this.change(plan ? request : this.wishes.join("\n\n")) : request });
    }
    this.units = saysUnits(request) || this.units || (this.base.objects && unitsOf(this.base, request));
    this.round = 0;
    this.fixed = [];
    return this.#run();
  }
  // Goes on where it stopped: sends an unanswered message again, or gives the AI more
  // rounds to fix its last answer. Everything the user chose stays in the conversation.
  retry() {
    if (this.round >= this.maxRequests) this.round = 0;
    return this.#run();
  }
  async #run() {
    while (this.round < this.maxRequests) {
      if (this.messages.at(-1).role === "assistant") {
        const { reply, problems, hints, whole } = this.result, n = problems.length;
        this.last = !whole && canCorrect(reply) ? reply : null;
        this.at = this.messages.length - 1;
        this.messages.push({ role: "user", text: this.fix(problems, hints, { part: !!this.last, fixed: this.fixed.filter(p => !problems.includes(p)) }) });
        this.fixed = [...new Set([...this.fixed, ...problems])];
        this.log(`Asking the AI to fix ${n} problem${n > 1 ? "s" : ""}...`);
      } else this.log("Asking the AI...");
      const r = await this.provider.send({ system: this.planning || this.system, messages: this.messages, log: this.log, hard: this.round >= 2 });
      this.round++;
      this.requests++;
      this.model = r.model;
      this.usage.input += r.usage?.input || 0;
      this.usage.output += r.usage?.output || 0;
      this.usage.cached += r.usage?.cached || 0;
      this.log("Checking and simulating...");
      const reply = this.last && parseReply(r.text);
      const asks = this.wishes.length && reply?.questions?.length;             // it wants to know more before it changes the draft
      if (reply && !asks) {                                    // the conversation goes on from the corrected draft, as if it had been the answer
        r.text = JSON.stringify(correct(this.last, reply));
        this.messages.length = this.at;
        if (this.wishes.length) this.messages.at(-1).text += "\n\nLater the user added, and your answer already does it:\n" + this.wishes.join("\n");
      }
      if (!asks) this.wishes = [];
      else if (!reply.io?.length && this.base.objects && !this.base.objects.length) r.text = JSON.stringify({ ...reply, io: this.io });   // a plan for an empty sheet lists its points
      this.last = null;
      this.result = await this.tools.evaluate(this.base, r.text, this.first, this.units);
      this.first = undefined;
      if (this.result.reply?.edits?.length) this.planning = undefined;       // it builds anyway, and needs all the rules for that
      this.messages.push({ role: "assistant", text: r.text });
      if (!this.result.problems.length) break;
      for (const p of this.result.problems) this.log("  - " + p);
    }
    return this.result;
  }
}
