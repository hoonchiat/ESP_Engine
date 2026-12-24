// Runs a draft's scenarios on the real engine code and judges the results.
//
// Scenario: {"name":"..","duration":600,
//   "steps":[{"t":0,"set":{"RoomTemp":27,"Occupied":true}},{"t":300,"set":{"RoomTemp":"fault"}}],
//   "expect":[{"t":200,"is":{"CoolValve":">50","FanStart":true}},
//             {"from":310,"to":600,"is":{"CoolValve":0}}]}
// A key is an object name, Object.slot, or a point such as UI1, AO2, DO3, AV0, BV1.
// "set" on a sensor is in its engineering units. On AV, BV, AO or DO it is a BMS write.
import { catalog, callEngine, slotOf, slotsOf, mainOut, BOARD, BACNET_VALUE } from "./catalog.js";
import { find, toProgram } from "./draft.js";

const TEMP_ONLY = 3;   // sigType below this reads degC directly

function resolve(d, key) {
  const m = /^(UI|AO|DO|AV|BV)(\d+)$/.exec(key);
  if (m && !find(d, key)) {
    const n = +m[2];
    const o = d.objects.find(x => BOARD[x.type]?.term === m[1] && x.slots.ch === n
      || BACNET_VALUE[x.type] === m[1] && (x.slots.inst ?? slotOf(x.type, "inst").def) === n);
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

// {name, pass, error?, failures[]}. "error" means the scenario itself could not run.
export function runScenario(d, sc) {
  const res = { name: sc?.name || "unnamed", pass: false, failures: [] };
  try {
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
    if (missing.length) throw new Error(`give a value at t=0 for ${missing.map(o => o.name).join(", ")}`);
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
    const r = callEngine("run", { program: toProgram(d), duration, every: 1, events, watch });
    if (!r.ok) throw new Error(r.error);
    if (r.eventError) throw new Error(r.eventError);
    for (const c of checks) for (const q of c.is) {
      for (let i = Math.ceil(c.from); i <= Math.floor(Math.max(c.to, Math.ceil(c.from))) && i < r.samples.length; i++) {
        const v = r.samples[i][q.col];
        if (!q.ok(v)) { res.failures.push(`${q.key} at ${i} s: expected ${JSON.stringify(q.want)}, got ${q.bool ? v !== 0 : +v.toFixed(2)}`); break; }
      }
    }
    res.pass = !res.failures.length;
  } catch (e) { res.error = e.message; }
  return res;
}
export const runScenarios = (d, list) => (list || []).map(s => runScenario(d, s));
