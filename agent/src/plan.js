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
    const signal = o.type === "UniversalInput" ? SIGNALS[slot(o, "sigType")] + (slot(o, "sigType") > 2 ? `, ${slot(o, "scaleLow")} to ${slot(o, "scaleHigh")}` : slot(o, "units") === 64 ? ", \u00b0F" : "")
      : o.type === "UniversalContact" ? "dry contact" + (slot(o, "invert") ? ", inverted" : "") : o.type === "BoardAnalogOutput" ? "0-100 %" : "on/off";
    return { terminal: b.term + slot(o, "ch"), name: o.name, signal, bacnet: inst >= 0 ? `${b.bac}-${inst}` : "" };
  }).sort((a, b) => order(a.terminal) - order(b.terminal));
}
const order = t => ["UI", "AO", "DO"].indexOf(t.slice(0, 2)) * 100 + (+t.slice(2) || 99);

// A new application whose request names no terminal: the user has not seen the wiring yet.
export const needsPlan = (base, request) => !base.objects.length && !/\b(UI|AO|DO) ?\d/i.test(request)
  && !/\bscripts?\b|\bcode\b|program object/i.test(request)
  && !/just build|build it (now|anyway)|you (choose|decide|pick)|your choice|use (the )?(usual|typical|default)|(don'?t|do not) ask|no questions/i.test(request);

// Metric or imperial? What the words say, null when they do not. The words themselves count more than values such as 23 C.
const SAYS = { metric: /\bmetric\b|\bSI units?\b|\bcelsius\b|\bcentigrade\b/i, imperial: /\bimperial\b|\b(US|IP|american) units?\b|\bfahrenheit\b/i };
const SHOWS = { metric: /\d ?(°|deg(rees?)?\.?)? ?C\b|\d ?k?Pa\b|\d ?(l\/s|m3\/h|m³\/h)/i, imperial: /\d ?(°|deg(rees?)?\.?)? ?F\b|\b(cfm|gpm|fpm|psig?|btuh?)\b|\bin(ch(es)?|\.)? ?(w\.?[cg]|of water|h2o)/i };
const one = (re, text) => { const m = re.metric.test(text), i = re.imperial.test(text); return m === i ? null : m ? "metric" : "imperial"; };
export const saysUnits = text => one(SAYS, text);
const isTemp = o => o.type === "UniversalInput" && !(slot(o, "sigType") > 2);
const FAHRENHEIT = 64, CELSIUS = 62;
// A sheet keeps its units, whatever a change to it mentions; only the words metric or imperial switch it.
export function unitsOf(base, request) {
  if (saysUnits(request)) return saysUnits(request);
  if (base.objects.some(o => o.slots.units === FAHRENHEIT)) return "imperial";
  if (base.objects.some(isTemp)) return "metric";
  return SAYS.metric.test(request) || SAYS.imperial.test(request) ? null : one(SHOWS, request);
}
// The user decides the units of every new application. Scripts have none.
export const needsUnits = (base, request) => !base.objects.length && !unitsOf(base, request) && !/\bscripts?\b|\bcode\b|program object/i.test(request);
export const unitsLine = units => `Units: ${units}.`;
// Temperatures in the other system: {name: what is wrong}
export function unitMistakes(d, units) {
  const out = {};
  for (const o of d.objects) {
    if (["Psychrometric", "Ventilation"].includes(o.type) && units && !!slot(o, "imperial") !== (units === "imperial")) out[o.name] = `${o.name}: set imperial to ${units === "imperial"}, the application is ${units}`;
    if (o.type === "AirFaults" && units && (slot(o, "minDiff") >= 8) !== (units === "imperial")) out[o.name] = units === "imperial" ? `${o.name}: its limits are in K; for degrees F set fanRise 2, supplyErr 2, mixedErr 5, outdoorErr 2, minDiff 10, follow 5` : `${o.name}: its limits are in degrees F; for metric leave out fanRise, supplyErr, mixedErr, outdoorErr, minDiff and follow`;
    if (!["UniversalInput", "BACnetAV"].includes(o.type)) continue;
    const u = slot(o, "units");
    if (units === "imperial" && isTemp(o) && u !== FAHRENHEIT) out[o.name] = `${o.name}: the user chose imperial units; set units 64, then the sensor reads degrees F`;
    else if (units === "imperial" && u === CELSIUS) out[o.name] = `${o.name}: units 62 means degrees C, but the user chose imperial units; set units (64 = degrees F, 98 = %, 58 = in. w.c., 56 = psi, 84 = CFM, 89 = GPM)`;
    else if (units === "metric" && u === FAHRENHEIT) out[o.name] = `${o.name}: units 64 means degrees F, but this application is metric; use 62 and values in degrees C`;
  }
  return out;
}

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
