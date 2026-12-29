// The planning step: before building, the AI can list the I/O an application needs and
// offer choices. This checks and tidies that reply, and lists the terminals a program uses.
import { BOARD, slotOf } from "./catalog.js";

export const LIMITS = { UI: 16, AO: 8, DO: 8 };
const SIGNALS = ["10k type 2", "10k type 3", "PT1000", "0-10 V", "4-20 mA"];

const text = (v, max) => (typeof v === "string" || typeof v === "number") ? String(v).trim().slice(0, max) : "";
const slot = (o, name) => o.slots[name] ?? slotOf(o.type, name)?.def;    // unset = the default

// Every board point of a draft, in terminal order: what the electrician wires.
export function ioList(d) {
  return d.objects.filter(o => BOARD[o.type] && slot(o, "ch") >= 1).map(o => {
    const b = BOARD[o.type], inst = slot(o, b.inst);
    const signal = o.type === "UniversalInput" ? SIGNALS[slot(o, "sigType")] + (slot(o, "sigType") > 2 ? `, ${slot(o, "scaleLow")} to ${slot(o, "scaleHigh")}` : "")
      : o.type === "UniversalContact" ? "dry contact" + (slot(o, "invert") ? ", inverted" : "") : o.type === "BoardAnalogOutput" ? "0-100 %" : "on/off";
    return { terminal: b.term + slot(o, "ch"), name: o.name, signal, bacnet: inst >= 0 ? `${b.bac}-${inst}` : "" };
  }).sort((a, b) => order(a.terminal) - order(b.terminal));
}
const order = t => ["UI", "AO", "DO"].indexOf(t.slice(0, 2)) * 100 + (+t.slice(2) || 99);

// A new application whose request names no terminal: the user has not seen the wiring yet.
export const needsPlan = (base, request) => !base.objects.length && !/\b(UI|AO|DO) ?\d/i.test(request)
  && !/\bscripts?\b|\bcode\b|program object/i.test(request)
  && !/just build|build it (now|anyway)|you (choose|decide|pick)|your choice|use (the )?(usual|typical|default)|(don'?t|do not) ask|no questions/i.test(request);

// reply -> {plan, problems}, or null when the reply is not a plan.
export function readPlan(base, reply) {
  const rawQ = Array.isArray(reply.questions) ? reply.questions : [], rawIo = Array.isArray(reply.io) ? reply.io : [];
  const questions = rawQ.map(q => {
    if (typeof q === "string") return { ask: text(q, 400), options: [], recommended: [], multi: false };
    const options = [...new Set((Array.isArray(q?.options) ? q.options : []).map(o => text(o?.label ?? o, 200)).filter(Boolean))].slice(0, 8);
    const rec = [q?.recommended].flat().map(r => Number.isInteger(r) ? r : options.indexOf(text(r, 200))).filter(r => r >= 0 && r < options.length);
    return { ask: text(q?.ask ?? q?.question, 400), options, recommended: q?.multi === true ? rec : rec.slice(0, 1), multi: q?.multi === true };
  }).filter(q => q.ask);
  // Edits together with open questions must not go live either.
  if (!questions.length && (reply.edits?.length || !rawIo.length)) return null;

  const problems = [], used = new Map(ioList(base).map(p => [p.terminal, p.name])), seen = new Map();
  const io = rawIo.map((p, i) => {
    const m = /^(UI|AO|DO) ?(\d*)$/i.exec(text(p?.terminal, 12)), name = text(p?.name, 60);
    if (!m || !name) { problems.push(`io ${i + 1}: needs "terminal" (UI1-UI16, AO1-AO8 or DO1-DO8) and "name"`); return null; }
    const kind = m[1].toUpperCase(), terminal = kind + (m[2] && +m[2]);
    if (m[2] && !(+m[2] >= 1 && +m[2] <= LIMITS[kind])) problems.push(`io ${name}: there is no ${terminal}; if the points do not fit, give "${kind}" without a number`);
    else if (m[2] && seen.has(terminal)) problems.push(`io: ${terminal} is given to both ${seen.get(terminal)} and ${name}`);
    else if (used.has(terminal) && used.get(terminal) !== name) problems.push(`io: ${terminal} is already used by ${used.get(terminal)} on the user's sheet; give ${name} a free terminal`);
    seen.set(terminal, name);
    return { terminal, kind, name, signal: text(p.signal, 80), optional: p.optional === true, why: text(p.why, 200) };
  }).filter(Boolean).sort((a, b) => order(a.terminal) - order(b.terminal));

  // Totals include what the sheet already uses.
  const count = {}, over = [];
  for (const k of Object.keys(LIMITS)) {
    const fresh = io.filter(p => p.kind === k && !(p.terminal !== k && used.has(p.terminal))).length;
    count[k] = fresh + [...used.keys()].filter(t => t.startsWith(k)).length;
    if (count[k] > LIMITS[k]) over.push(`${count[k]} ${k} are needed; the board has ${LIMITS[k]}`);
  }
  if (!base.objects.length && !io.length) problems.push('list the points this application needs in "io"');
  return { plan: { io, questions, count, over }, problems };
}

// The user's choices, as the next message of the conversation.
export const answerText = (questions, answers, note) => [
  ...questions.map((q, i) => `- ${q.ask} ${answers[i] || "Use your recommendation."}`),
  note && `Also: ${note}`].filter(Boolean).join("\n");
