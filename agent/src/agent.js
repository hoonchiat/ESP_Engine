// request -> AI reply -> strict checks and simulation -> fix round if needed -> draft.
// The caller decides what happens to a draft; only one without problems may go live.
import { applyEdits, diff, toProgram } from "./draft.js";
import { checkDraft } from "./check.js";
import { runScenarios } from "./simulate.js";
import { layout } from "./layout.js";
import { ioList, needsPlan, readPlan } from "./plan.js";
import { systemText, requestText, fixText } from "./prompt.js";

export function parseReply(text) {
  const tries = [text, /```(?:json)?\s*([\s\S]*?)```/i.exec(text)?.[1], text.slice(text.indexOf("{"), text.lastIndexOf("}") + 1)];
  for (const t of tries) {
    if (!t) continue;
    try { const r = JSON.parse(t); if (r && typeof r === "object" && !Array.isArray(r)) return r; } catch { /* try the next form */ }
  }
  return null;
}

// Judges one reply against the original sheet. problems is empty when it is ready.
// A reply with a plan (I/O list, questions) builds nothing. request is given for the first
// reply only: a vague new application should come back as a plan, not as a guess.
export function evaluateReply(base, text, request) {
  const reply = parseReply(text);
  if (!reply) return { reply: null, problems: ["the reply is not a valid JSON object (it may have been cut off)"] };
  const p = readPlan(base, reply);
  if (p) return p.problems.length ? { reply, problems: p.problems } : { reply, plan: p.plan, problems: [] };
  if (request && needsPlan(base, request)) return { reply, problems: ["the user named no terminals and has not seen the I/O yet: reply with a plan (io and questions, no edits) first"] };
  if (!Array.isArray(reply.edits) || !reply.edits.length) return { reply, problems: ['"edits" is empty'] };

  const { draft, errors } = applyEdits(base, reply.edits);
  if (errors.length) return { reply, problems: errors };
  const before = checkDraft(base), old = new Set(before.errors.concat(before.warnings));
  const check = checkDraft(draft, new Set(before.errors));
  check.warnings = check.warnings.filter(w => !old.has(w));      // only what this change brings
  if (check.errors.length) return { reply, check, problems: check.errors };
  const tests = runScenarios(draft, Array.isArray(reply.tests) ? reply.tests : []);
  const problems = tests.filter(t => !t.pass).map(t => `test "${t.name}": ${t.error || t.failures.join("; ")}`);
  if (!tests.length) problems.push("there are no tests");
  layout(draft);
  return { reply, draft, program: toProgram(draft), check, tests, changes: diff(base, draft), io: ioList(draft), problems };
}

// What a session needs to do locally. In the page these run in a worker (web/worker.js).
export const local = {
  open: (request, base) => ({ system: systemText(request + " " + base.objects.map(o => o.type + o.name).join(" ")), text: requestText(request, base) }),
  evaluate: evaluateReply,
};

export class Session {
  // provider.send({system, messages:[{role:"user"|"assistant", text}]}) -> {text, usage?}
  constructor({ provider, base, maxRequests = 3, log = () => {}, tools = local }) {
    Object.assign(this, { provider, base, maxRequests, log, tools, messages: [], requests: 0, usage: { input: 0, output: 0 } });
  }
  async ask(request) {
    const opening = !this.messages.length;
    if (opening) {
      const first = await this.tools.open(request, this.base);
      this.system = first.system;
      this.messages.push({ role: "user", text: first.text });
    } else this.messages.push({ role: "user", text: request });
    let result;
    for (let i = 0; i < this.maxRequests; i++) {
      if (i) this.messages.push({ role: "user", text: fixText(result.problems) });
      this.log(i ? `Asking the AI to fix ${result.problems.length} problem${result.problems.length > 1 ? "s" : ""}...` : "Asking the AI...");
      const r = await this.provider.send({ system: this.system, messages: this.messages });
      this.requests++;
      this.usage.input += r.usage?.input || 0;
      this.usage.output += r.usage?.output || 0;
      this.messages.push({ role: "assistant", text: r.text });
      this.log("Checking and simulating...");
      result = await this.tools.evaluate(this.base, r.text, opening && !i ? request : undefined);
      if (!result.problems.length) break;
      for (const p of result.problems) this.log("  - " + p);
    }
    return result;
  }
}
