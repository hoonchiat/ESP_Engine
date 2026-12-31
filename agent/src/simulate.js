// Runs a draft's scenarios on the real engine code and judges the results.
//
// Scenario: {"name":"..","duration":600,
//   "steps":[{"t":0,"set":{"RoomTemp":27,"Occupied":true}},{"t":300,"set":{"RoomTemp":"fault"}}],
//   "expect":[{"t":200,"is":{"CoolValve":">50","FanStart":true}},
//             {"from":310,"to":600,"is":{"CoolValve":0}}]}
// A key is an object name, Object.slot, or a point such as UI1, AO2, DO3, AV0, BV1, MSV0.
// A Remote...Input takes a value, or "lost". "set" on a sensor is in its engineering units. On AV, BV, AO or DO it is a BMS write. On a Supervisor it is a mode by
// name; the BMS then repeats it until "lost".
import { callEngine, slotOf, slotsOf, mainOut, BOARD, BACNET_VALUE, MODES, valuePoint, useScripts, REMOTE_IN } from "./catalog.js";
import { find, toProgram } from "./draft.js";

const TEMP_ONLY = 3;   // sigType below this is a temperature: the terminal reads degC, the object degF when its units are 64
const inF = get => get("sigType") < TEMP_ONLY && get("units") === 64;

function resolve(d, key) {
  const m = /^(UI|AO|DO|AV|BV|MSV)(\d+)$/.exec(key);
  if (m && !find(d, key)) {
    const n = +m[2];
    const o = d.objects.find(x => BOARD[x.type]?.term === m[1] && x.slots.ch === n
      || valuePoint(x) === m[1] && (x.slots.inst ?? slotOf(x.type, "inst").def) === n);
    if (!o) throw new Error(`nothing in the draft uses ${key}`);
    return { o, slot: null };
  }
  const [name, slot] = key.split(".");
  const o = find(d, name);
  if (!o) throw new Error(`no object or point named "${name}"`);
  if (slot && !slotOf(o.type, slot)) throw new Error(`${name} has no slot "${slot}"`);
  return { o, slot: slot || null };
}

function toEvent(d, t, key, v) {
  const { o, slot } = resolve(d, key);
  const get = s => o.slots[s] ?? slotOf(o.type, s).def;
  if (slot) {
    if (slotOf(o.type, slot).dir === "out") throw new Error(`${key} is an output and cannot be set`);
    if (d.links.some(l => l.dst === o.name && l.dstSlot === slot)) throw new Error(`${key} is wired, so a set value would be overwritten`);
    if (typeof v !== "number" && typeof v !== "boolean") throw new Error(`${key}: needs a number or true/false`);
    return { t, slot: [o.id, slot, v] };
  }
  if (o.type === "UniversalInput") {
    if (v === "fault") return { t, ui: [get("ch"), null] };
    if (typeof v !== "number") throw new Error(`${key}: needs a number or "fault"`);
    let raw = v - get("offset");
    if (inF(get)) raw = (raw - 32) / 1.8;
    const span = get("scaleHigh") - get("scaleLow");
    if (get("sigType") === 3) raw = (raw - get("scaleLow")) / span * 10;
    if (get("sigType") === 4) raw = 4 + (raw - get("scaleLow")) / span * 16;
    if (get("sigType") >= TEMP_ONLY && (raw < -0.01 || raw > (get("sigType") === 3 ? 10 : 20) + 0.01)) throw new Error(`${key}: ${v} is outside the sensor's range`);
    return { t, ui: [get("ch"), raw] };
  }
  if (o.type === "UniversalContact") {
    if (typeof v !== "boolean") throw new Error(`${key}: needs true or false`);
    return { t, contact: [get("ch"), get("invert") ? !v : v] };    // v = what the object should output
  }
  if (o.type === "BinaryInput" && get("pin") >= 0) {
    if (typeof v !== "boolean") throw new Error(`${key}: needs true or false`);
    return { t, pin: [get("pin"), get("invert") ? !v : v] };
  }
  if (REMOTE_IN.has(o.type)) {
    if (v === "lost") return { t, remote: [o.id, null] };
    if (typeof v !== (o.type === "RemoteBinaryInput" ? "boolean" : "number")) throw new Error(`${key}: needs ${o.type === "RemoteBinaryInput" ? "true, false" : "a number"} or "lost" (the other controller cannot be reached)`);
    return { t, remote: [o.id, v] };
  }
  if (o.type === "Supervisor") {
    const inst = get("inst"), pt = valuePoint(o);
    if (v === "lost") return { t, silent: [pt, inst] };
    const mode = typeof v === "boolean" ? (v ? 1 : 2) : typeof v === "string" ? MODES.indexOf(v) + 1 : v;
    if (!(Number.isInteger(mode) && mode >= 1 && mode <= 4) && v !== null) throw new Error(`${key}: use ${MODES.map(m => `"${m}"`).join(", ")} or "lost" (the BMS stops writing)`);
    if (pt === "BV" && mode > 2) throw new Error(`${key}: with binary true the BMS can only write "occupied" or "unoccupied"`);
    return { t, bac: [pt, inst, v === null ? null : pt === "BV" ? mode === 1 : mode] };
  }
  const pt = BACNET_VALUE[o.type] || { AO: "AO", DO: "BO" }[BOARD[o.type]?.term];
  if (pt) {
    const inst = get(BACNET_VALUE[o.type] ? "inst" : BOARD[o.type].inst);
    if (inst < 0) throw new Error(`${key} is not published to BACnet, so the BMS cannot write it`);
    if (v !== null && typeof v !== "number" && typeof v !== "boolean") throw new Error(`${key}: needs a number, true/false or null`);
    return { t, bac: [pt, inst, v] };
  }
  throw new Error(`${key}: ${o.type} is calculated and cannot be set; set one of its inputs`);
}

function matcher(want) {
  if (typeof want === "boolean") return v => (v !== 0) === want;
  if (typeof want === "number") return v => Math.abs(v - want) <= Math.max(0.05, Math.abs(want) * 0.001);
  let m = /^\s*(>=|<=|>|<)\s*(-?\d+(?:\.\d+)?)\s*$/.exec(want);
  if (m) { const n = +m[2]; return { ">": v => v > n, "<": v => v < n, ">=": v => v >= n - 1e-4, "<=": v => v <= n + 1e-4 }[m[1]]; }
  m = /^\s*(-?\d+(?:\.\d+)?)\s*\.\.\s*(-?\d+(?:\.\d+)?)\s*$/.exec(want);
  if (m) return v => v >= +m[1] - 1e-4 && v <= +m[2] + 1e-4;
  throw new Error(`expected value ${JSON.stringify(want)} is not understood; use true, false, 5, ">5", "<5" or "5..10"`);
}

// Why a check failed: the objects behind it and the values they had at that moment, so the
// AI can see for example that a latch is held off by its reset.
function trace(d, program, events, key, t) {
  const top = resolve(d, key).o, seen = new Set([top.name]), order = [top];
  for (let i = 0; i < order.length && order.length < 14; i++)
    for (const l of d.links) if (l.dst === order[i].name && !seen.has(l.src) && order.length < 14) { seen.add(l.src); order.push(find(d, l.src)); }
  const watch = [];
  for (const o of order) for (const s of slotsOf(o.type, "out")) watch.push([o.id, s.name]);
  for (const o of order) for (const l of d.links) if (l.dst === o.name && !seen.has(l.src)) watch.push([find(d, l.src).id, l.srcSlot]);
  const r = callEngine("run", { program, duration: t, every: 1, events, watch });
  if (!r.ok || !r.samples.length) return [];
  const row = r.samples[Math.min(t, r.samples.length - 1)];
  const value = (o, slot) => { const v = row[watch.findIndex(w => w[0] === o.id && w[1] === slot)]; return slotOf(o.type, slot).type === "bool" ? String(v !== 0) : String(+v.toFixed(2)); };
  return order.map(o => {
    const main = mainOut(o.type) || slotsOf(o.type, "out")[0]?.name;
    const ins = d.links.filter(l => l.dst === o.name).map(l => `${l.dstSlot}=${l.src}.${l.srcSlot} (${value(find(d, l.src), l.srcSlot)})`);
    const set = slotsOf(o.type, "in").filter(s => o.slots[s.name] !== undefined && !d.links.some(l => l.dst === o.name && l.dstSlot === s.name)).map(s => `${s.name}=${o.slots[s.name]}`);
    return `${o.name} (${o.type}) is ${value(o, main)}${ins.length + set.length ? ": " + ins.concat(set).join(", ") : ""}`;
  });
}

// {name, pass, error?, failures[], trace[]}. "error" means the scenario itself could not run.
export function runScenario(d, sc) {
  const res = { name: sc?.name || "unnamed", pass: false, failures: [], trace: [] };
  try {
    useScripts(d);
    if (!Array.isArray(sc.steps) || !sc.steps.length) throw new Error('needs a "steps" list');
    if (!Array.isArray(sc.expect) || !sc.expect.length) throw new Error('needs an "expect" list');
    const events = [], first = new Set();
    for (const st of sc.steps) {
      if (typeof st.t !== "number" || st.t < 0) throw new Error("every step needs a time t in seconds");
      for (const [k, v] of Object.entries(st.set || {})) {
        if (st.t === 0) first.add(resolve(d, k).o.name);
        events.push(toEvent(d, st.t, k, v));
      }
    }
    const missing = d.objects.filter(o => o.type === "UniversalInput" && o.slots.ch > 0 && !first.has(o.name) && d.links.some(l => l.src === o.name));
    // A sensor the test does not mention reads something ordinary, not a fault: 22 degrees
    // C or 72 degrees F, or the middle of its scale.
    const usual = missing.map(o => {
      const get = s => o.slots[s] ?? slotOf(o.type, s).def, v = inF(get) ? 72 : get("sigType") < TEMP_ONLY ? 22 : (get("scaleLow") + get("scaleHigh")) / 2;
      events.push(toEvent(d, 0, o.name, v + (get("sigType") < TEMP_ONLY ? get("offset") : 0)));
      return `${o.name} was not given in the test, so it read ${v}`;
    });
    // A schedule the test does not mention is the usual one: the BMS keeps writing "occupied".
    for (const o of d.objects) if (o.type === "Supervisor" && !first.has(o.name)) {
      events.push(toEvent(d, 0, o.name, "occupied"));
      usual.push(`${o.name} was not given in the test at t 0, so the BMS wrote "occupied"`);
    }
    // Another controller the test does not mention is there and sends 0.
    for (const o of d.objects) if (REMOTE_IN.has(o.type) && !first.has(o.name)) events.push(toEvent(d, 0, o.name, o.type === "RemoteBinaryInput" ? false : 0));
    events.sort((a, b) => a.t - b.t);

    const watch = [], index = new Map();
    const checks = sc.expect.map(e => {
      const from = e.t ?? e.from, to = e.t ?? e.to;
      if (typeof from !== "number" || typeof to !== "number" || to < from || from < 0) throw new Error('every expect needs "t", or "from" and "to"');
      if (!e.is || !Object.keys(e.is).length) throw new Error('every expect needs "is"');
      return { from, to, is: Object.entries(e.is).map(([k, want]) => {
        const r = resolve(d, k), slot = r.slot || mainOut(r.o.type);
        if (!slot) throw new Error(`${k}: say which output, for example ${r.o.name}.${slotsOf(r.o.type, "out")[0]?.name}`);
        const id = `${r.o.id}.${slot}`;
        if (!index.has(id)) { index.set(id, watch.length); watch.push([r.o.id, slot]); }
        return { key: k, want, ok: matcher(want), col: index.get(id), bool: slotOf(r.o.type, slot).type === "bool" };
      }) };
    });
    const duration = Math.max(...checks.map(c => c.to));   // nothing after the last check matters
    if (duration > 172800) throw new Error("a scenario is limited to 48 hours");
    const program = toProgram(d), r = callEngine("run", { program, duration, every: 1, events, watch });
    if (!r.ok) throw new Error(r.error);
    if (r.eventError) throw new Error(r.eventError);
    for (const f of r.faults) {
      const o = d.objects.find(x => x.id === f.id), src = d.scripts.find(s => "Script:" + s.name === o.type).src;
      res.failures.push(`${o.name} was stopped: ${o.type} line ${f.line}: ${f.error}; the line is: ${(src.split("\n")[f.line - 1] || "").trim().slice(0, 120)}`);
    }
    let why = null;
    for (const c of checks) for (const q of c.is) {
      for (let i = Math.ceil(c.from); i <= Math.floor(Math.max(c.to, Math.ceil(c.from))) && i < r.samples.length; i++) {
        const v = r.samples[i][q.col];
        if (!q.ok(v)) { res.failures.push(`${q.key} at ${i} s: expected ${JSON.stringify(q.want)}, got ${q.bool ? v !== 0 : +v.toFixed(2)}`); why ||= { key: q.key, t: i }; break; }
      }
    }
    res.pass = !res.failures.length;
    if (why) res.trace = [`At ${why.t} s:`, ...trace(d, program, events, why.key, why.t), ...usual];
  } catch (e) { res.error = e.message; }
  return res;
}
export const runScenarios = (d, list) => (list || []).map(s => runScenario(d, s));
