// request -> AI reply -> strict checks and simulation -> fix round if needed -> draft.
// There is deliberately no way to write to a controller from here.
import { applyEdits, diff, toProgram } from "./draft.js";
import { checkDraft } from "./check.js";
import { runScenarios } from "./simulate.js";
import { layout } from "./layout.js";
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
export function evaluateReply(base, text) {
  const reply = parseReply(text);
  if (!reply) return { reply: null, problems: ["the reply is not a valid JSON object (it may have been cut off)"] };
  const questions = Array.isArray(reply.questions) ? reply.questions.filter(q => typeof q === "string" && q.trim()) : [];
  if (questions.length && !reply.edits?.length) return { reply, questions, problems: [] };
  if (!Array.isArray(reply.edits) || !reply.edits.length) return { reply, problems: ['"edits" is empty'] };

  const { draft, errors } = applyEdits(base, reply.edits);
  if (errors.length) return { reply, problems: errors };
  const check = checkDraft(draft);
  if (check.errors.length) return { reply, check, problems: check.errors };
  const tests = runScenarios(draft, Array.isArray(reply.tests) ? reply.tests : []);
  const problems = tests.filter(t => !t.pass).map(t => `test "${t.name}": ${t.error || t.failures.join("; ")}`);
  if (!tests.length) problems.push("there are no tests");
  layout(draft);
  return { reply, draft, program: toProgram(draft), check, tests, changes: diff(base, draft), problems };
}

export class Session {
  // provider.send({system, messages:[{role:"user"|"assistant", text}]}) -> {text, usage?}
  constructor({ provider, base, maxRequests = 3, log = () => {} }) {
    Object.assign(this, { provider, base, maxRequests, log, messages: [], requests: 0, usage: { input: 0, output: 0 } });
  }
  async ask(request) {
    if (!this.messages.length) {
      this.system = systemText(request + " " + this.base.objects.map(o => o.type + o.name).join(" "));
      this.messages.push({ role: "user", text: requestText(request, this.base) });
    } else this.messages.push({ role: "user", text: request });
    let result;
    for (let i = 0; i < this.maxRequests; i++) {
      if (i) this.messages.push({ role: "user", text: fixText(result.problems) });
      this.log(i ? `Fixing ${result.problems.length} problem(s)...` : "Drafting...");
      const r = await this.provider.send({ system: this.system, messages: this.messages });
      this.requests++;
      this.usage.input += r.usage?.input || 0;
      this.usage.output += r.usage?.output || 0;
      this.messages.push({ role: "assistant", text: r.text });
      result = evaluateReply(this.base, r.text);
      if (!result.problems.length) break;
      for (const p of result.problems) this.log("  - " + p);
    }
    return result;
  }
}
