// A draft is a program addressed by object name. Nothing here touches a controller.
//
// Edits:
//   {"op":"add","name":"CoolPID","type":"PID","set":{"Kp":10,"sp":"@RoomTemp"}}
//   {"op":"update","name":"CoolPID","set":{"Kp":12,"enable":"@FanOn.out"}}
//   {"op":"script","name":"Hours","src":["input bool Run;", ..]}   {"op":"removeScript","name":"Hours"}
//   {"op":"remove","name":"Old"}      {"op":"rename","name":"A","to":"B"}
// In "set", "@Object.slot" wires an input, null removes its wire, anything else is a value.
import { catalog, typeOf, slotOf, slotsOf, mainOut, useScripts, compileScript, isScript } from "./catalog.js";

export const emptyDraft = () => ({ scan_ms: 50, scripts: [], objects: [], links: [] });
export const cloneDraft = d => structuredClone(d);
export const find = (d, name) => d.objects.find(o => o.name === name);

export function fromProgram(p) {
  if (!p || !Array.isArray(p.objects)) throw new Error("not an ESP_Engine program: no \"objects\" list");
  const d = emptyDraft();
  d.scan_ms = p.scan_ms ?? 50;
  d.scripts = (p.scripts || []).map(({ name, src }) => ({ name, src }));
  const byId = new Map();
  for (const o of p.objects) {
    const n = { id: o.id, name: o.name, type: o.type, x: o.x ?? 0, y: o.y ?? 0, order: o.order ?? 0, slots: { ...o.slots } };
    if (o.expr) n.expr = o.expr;
    byId.set(o.id, n);
    d.objects.push(n);
  }
  for (const l of p.links || []) {
    const s = byId.get(l.src), t = byId.get(l.dst);
    if (!s || !t) throw new Error("the program has a link to a missing object");
    d.links.push({ src: s.name, srcSlot: l.srcSlot, dst: t.name, dstSlot: l.dstSlot });
  }
  return d;
}

export function toProgram(d) {
  const id = new Map(d.objects.map(o => [o.name, o.id]));
  return {
    scan_ms: d.scan_ms,
    ...(d.scripts?.length ? { scripts: d.scripts } : {}),
    objects: d.objects.map(o => ({ id: o.id, type: o.type, name: o.name, order: o.order ?? 0,
      x: Math.round(o.x ?? 0), y: Math.round(o.y ?? 0), slots: o.slots, ...(o.expr ? { expr: o.expr } : {}) })),
    links: d.links.map(l => ({ src: id.get(l.src), srcSlot: l.srcSlot, dst: id.get(l.dst), dstSlot: l.dstSlot })),
  };
}

const near = (word, list) => {
  const w = String(word).toLowerCase();
  const hit = list.find(x => x.toLowerCase() === w) || list.find(x => x.toLowerCase().includes(w) || w.includes(x.toLowerCase()));
  return hit ? `; did you mean "${hit}"?` : `; valid: ${list.join(", ")}`;
};

// Signals that did something before and, still being there, now reach nothing: usually an
// alarm or interlock that a change overwrote instead of combining with its own signal.
export function orphans(before, after) {
  useScripts(after);
  const name = new Map(before.objects.map(o => [o.name, after.objects.find(x => x.id === o.id)])), found = new Map();
  for (const l of before.links) {
    const src = name.get(l.src), dst = name.get(l.dst);
    if (!src || !dst || !slotOf(src.type, l.srcSlot) || after.links.some(x => x.src === src.name && x.srcSlot === l.srcSlot)) continue;
    const key = `${src.name}.${l.srcSlot}`;
    if (!found.has(key)) found.set(key, { key, was: `${dst.name}.${l.dstSlot}`, input: typeOf(src.type).category !== "control" && l.srcSlot === mainOut(src.type) });
  }
  return [...found.values()];
}

// Applies every edit to a copy. Returns {draft, errors}; if errors is not empty the
// draft must not be used. All edits are read before wires are resolved, so an edit may
// refer to an object that a later edit adds.
export function applyEdits(base, edits) {
  const d = cloneDraft(base), errors = [], wires = [], lost = [];
  const maxName = catalog().maxName;
  if (!Array.isArray(edits)) return { draft: d, errors: ["edits must be a list"] };
  d.scripts ||= [];
  useScripts(d);
  let nextId = d.objects.reduce((m, o) => Math.max(m, o.id), 0) + 1;

  const badName = n => typeof n !== "string" || !/^[A-Za-z][A-Za-z0-9_]*$/.test(n) ? `"${n}" is not a valid name; use letters, digits and _`
    : n.length > maxName ? `name "${n}" is longer than ${maxName} characters` : find(d, n) ? `an object named "${n}" already exists` : null;

  const setSlots = (o, set, where) => {
    if (set === undefined) return;
    if (typeof set !== "object" || set === null || Array.isArray(set)) { errors.push(`${where}: "set" must be an object`); return; }
    for (const [k, v] of Object.entries(set)) {
      for (let i = lost.length; i--;) if (lost[i].to === o && lost[i].dstSlot === k) lost.splice(i, 1);   // decided by this edit
      const sd = slotOf(o.type, k);
      if (!sd) { errors.push(`${where}: ${o.type} has no slot "${k}"${near(k, [...slotsOf(o.type, "config"), ...slotsOf(o.type, "in")].map(s => s.name))}`); continue; }
      if (sd.dir === "out") { errors.push(`${where}: "${k}" is an output and cannot be set`); continue; }
      if (typeof v === "string" && v.startsWith("@")) {
        if (sd.dir !== "in") errors.push(`${where}: "${k}" is a setting and cannot be wired; give it a ${sd.type === "bool" ? "true/false" : "number"}`);
        else wires.push({ o, slot: sd, ref: v.slice(1), where });
        continue;
      }
      if (v === null) {
        if (sd.dir !== "in") { errors.push(`${where}: "${k}" is a setting, so it needs a value, not null`); continue; }
        d.links = d.links.filter(l => !(l.dst === o.name && l.dstSlot === k));
        o.slots[k] = sd.type === "bool" ? !!sd.def : sd.def;
        continue;
      }
      if (sd.type === "bool" ? typeof v !== "boolean" : typeof v !== "number" || !Number.isFinite(v)) {
        errors.push(`${where}: "${k}" needs ${sd.type === "bool" ? "true or false" : "a number"}, got ${JSON.stringify(v)}`); continue;
      }
      if (sd.int && !Number.isInteger(v)) { errors.push(`${where}: "${k}" needs a whole number, got ${v}`); continue; }
      if (sd.dir === "in") d.links = d.links.filter(l => !(l.dst === o.name && l.dstSlot === k));
      o.slots[k] = v;
    }
  };
  const setExpr = (o, e, where) => {
    if (e.expr === undefined) return;
    if (o.type !== "Formula") errors.push(`${where}: only Formula has an "expr"`);
    else if (typeof e.expr !== "string" || !e.expr.trim()) errors.push(`${where}: "expr" must be text`);
    else o.expr = e.expr.trim();
  };

  // Scripts first: other edits use the slots they declare.
  const doomed = [];
  edits.forEach((e, i) => {
    if (e?.op !== "script" && e?.op !== "removeScript") return;
    const where = `edit ${i + 1} (${e.op} ${e.name})`, name = String(e.name ?? "").replace(/^Script:/, "");
    const was = d.scripts.find(s => s.name === name);
    if (e.op === "removeScript") { was ? doomed.push([was, where]) : errors.push(`${where}: no script named "${name}"`); return; }
    if (!/^[A-Za-z]\w{0,22}$/.test(name)) { errors.push(`${where}: a script name has letters, digits and _, starts with a letter, and is at most 23 long`); return; }
    const src = (Array.isArray(e.src) ? e.src.join("\n") : typeof e.src === "string" ? e.src : "").replace(/\r\n?/g, "\n").trimEnd() + "\n";
    if (!src.trim()) { errors.push(`${where}: "src" must be the text of the script, as a list of lines`); return; }
    const r = compileScript(src);
    if (!r.ok) { errors.push(`${where}: line ${r.line}: ${r.error}; the line is: ${(src.split("\n")[r.line - 1] || "").trim().slice(0, 120)}`); return; }
    if (was) was.src = src; else d.scripts.push({ name, src });
  });
  const failed = errors.length > 0;                         // then objects of that script would only add noise
  const skipped = new Set();
  const oldSlots = new Map(d.objects.map(o => [o, typeOf(o.type)?.slots]));
  useScripts(d);
  for (const o of d.objects.filter(o => isScript(o.type))) for (const s of oldSlots.get(o) || []) {
    const now = slotOf(o.type, s.name);
    if (now && now.dir === s.dir && now.type === s.type) continue;
    if (now?.type !== s.type || now?.dir === "out") delete o.slots[s.name];
    d.links = d.links.filter(l => !(l.dst === o.name && l.dstSlot === s.name));
    for (const l of d.links) if (l.src === o.name && l.srcSlot === s.name) lost.push({ ...l, to: find(d, l.dst) });
    d.links = d.links.filter(l => !(l.src === o.name && l.srcSlot === s.name));
  }

  edits.forEach((e, i) => {
    const where = `edit ${i + 1} (${e?.op} ${e?.name})`;
    if (!e || typeof e !== "object") { errors.push(`edit ${i + 1}: must be an object`); return; }
    if (e.op === "script" || e.op === "removeScript") return;
    if (e.op === "add") {
      const bad = badName(e.name);
      if (bad) { errors.push(`${where}: ${bad}`); return; }
      if (!typeOf(e.type) && d.scripts.some(s => s.name === e.type)) e = { ...e, type: "Script:" + e.type };
      if (!typeOf(e.type) && failed && isScript(e.type)) { skipped.add(e.name); return; }
      if (!typeOf(e.type)) { errors.push(`${where}: unknown type "${e.type}"${near(e.type, [...catalog().types.map(t => t.name), ...d.scripts.map(s => "Script:" + s.name)])}`); return; }
      const o = { id: nextId++, name: e.name, type: e.type, order: 0, slots: {}, isNew: true };
      d.objects.push(o);
      setSlots(o, e.set, where);
      setExpr(o, e, where);
      return;
    }
    const o = find(d, e.name);
    if (!["update", "remove", "rename"].includes(e.op)) { errors.push(`${where}: unknown op; use add, update, remove, rename, script or removeScript`); return; }
    if (!o && skipped.has(e.name)) return;
    if (!o) { errors.push(`${where}: no object named "${e.name}"`); return; }
    if (e.op === "update") {
      if (e.type !== undefined && e.type !== o.type) errors.push(`${where}: a type cannot be changed; remove the object and add a new one`);
      setSlots(o, e.set, where);
      setExpr(o, e, where);
    } else if (e.op === "remove") {
      d.objects = d.objects.filter(x => x !== o);
      for (const l of d.links) if (l.src === o.name && l.dst !== o.name) lost.push({ ...l, to: find(d, l.dst) });
      d.links = d.links.filter(l => l.src !== o.name && l.dst !== o.name);
    } else {
      const bad = badName(e.to);
      if (bad) { errors.push(`${where}: ${bad}`); return; }
      for (const l of d.links) { if (l.src === o.name) l.src = e.to; if (l.dst === o.name) l.dst = e.to; }
      o.name = e.to;
    }
  });

  for (const [s, where] of doomed) {
    const user = d.objects.find(o => o.type === "Script:" + s.name);
    if (user) errors.push(`${where}: ${user.name} still uses this script; remove ${user.name} too`);
    else d.scripts = d.scripts.filter(x => x !== s);
  }

  // An input that lost its source must not go dead in silence. A block replaced under the
  // same name keeps its wires; any other loss has to be settled by the edits.
  for (const l of lost) {
    if (!d.objects.includes(l.to) || wires.some(w => w.o === l.to && w.slot.name === l.dstSlot)) continue;
    const src = find(d, l.src), out = src && slotOf(src.type, l.srcSlot);
    if (out?.dir === "out" && out.type === slotOf(l.to.type, l.dstSlot)?.type) d.links.push({ src: l.src, srcSlot: l.srcSlot, dst: l.to.name, dstSlot: l.dstSlot });
    else errors.push(`${l.to.name}.${l.dstSlot} was wired to ${l.src}.${l.srcSlot}, which your edits remove; wire it to something else, give it a value, or remove ${l.to.name} too`);
  }
  for (const w of wires) {
    if (!d.objects.includes(w.o)) continue;                     // removed by a later edit
    // A name made on the wiresheet may itself contain a dot, so try the whole text first.
    const dot = find(d, w.ref) ? -1 : w.ref.lastIndexOf(".");
    const srcName = dot < 0 ? w.ref : w.ref.slice(0, dot), src = find(d, srcName);
    if (!src && skipped.has(srcName)) continue;
    if (!src) { errors.push(`${w.where}: "${w.slot.name}" is wired to "${srcName}", which does not exist`); continue; }
    const outs = slotsOf(src.type, "out").map(s => s.name);
    const slot = dot < 0 ? mainOut(src.type) : w.ref.slice(dot + 1);
    const sd = outs.includes(slot) ? slotOf(src.type, slot) : null;
    if (!sd) { errors.push(`${w.where}: "${srcName}" has no output "${slot ?? ""}"; its outputs are ${outs.join(", ") || "none"}`); continue; }
    if (sd.type !== w.slot.type) {
      errors.push(`${w.where}: "${w.slot.name}" takes ${w.slot.type === "bool" ? "true/false" : "a number"} but ${srcName}.${slot} gives ${sd.type === "bool" ? "true/false" : "a number"}`); continue;
    }
    d.links = d.links.filter(l => !(l.dst === w.o.name && l.dstSlot === w.slot.name));
    d.links.push({ src: src.name, srcSlot: slot, dst: w.o.name, dstSlot: w.slot.name });
  }
  return { draft: d, errors };
}

const sameValue = (a, b) => typeof a === "number" && typeof b === "number" ? Math.fround(a) === Math.fround(b) : a === b;
// One compact entry per object: its non-default values, with wires as "@Object.slot".
export function describe(d, o) {
  useScripts(d);
  const set = {};
  for (const s of typeOf(o.type)?.slots || []) {
    if (s.dir === "out") continue;
    const l = d.links.find(x => x.dst === o.name && x.dstSlot === s.name);
    const v = o.slots[s.name];
    if (l) set[s.name] = "@" + l.src + "." + l.srcSlot;
    else if (v !== undefined && !sameValue(v, s.type === "bool" ? !!s.def : s.def)) set[s.name] = v;
  }
  return { name: o.name, type: o.type, ...(o.expr ? { expr: o.expr } : {}), ...(Object.keys(set).length ? { set } : {}) };
}
export const describeAll = d => d.objects.map(o => describe(d, o));

// [{name, was?, src?}] of the scripts that differ
export function scriptChanges(before, after) {
  const a = new Map((before.scripts || []).map(s => [s.name, s.src])), b = new Map((after.scripts || []).map(s => [s.name, s.src]));
  return [...new Set([...a.keys(), ...b.keys()])].filter(n => a.get(n) !== b.get(n)).map(name => ({ name, was: a.get(name), src: b.get(name) }));
}

// What changed, in terms of object ids so that a rename is not a remove plus an add.
export function diff(before, after) {
  const a = new Map(before.objects.map(o => [o.id, o])), b = new Map(after.objects.map(o => [o.id, o]));
  const out = { added: [], removed: [], changed: [] };
  for (const [id, o] of b) {
    if (!a.has(id)) { out.added.push(`${o.name} (${o.type})`); continue; }
    const was = describe(before, a.get(id)), now = describe(after, o), parts = [];
    if (was.name !== now.name) parts.push(`renamed from ${was.name}`);
    if (was.expr !== now.expr) parts.push(`expr: ${was.expr ?? "none"} -> ${now.expr ?? "none"}`);
    for (const k of new Set([...Object.keys(was.set || {}), ...Object.keys(now.set || {})])) {
      const show = x => x?.set?.[k] ?? "default";
      let w = show(was);
      if (typeof w === "string" && w.startsWith("@")) {          // follow renames of the source
        const dot = w.lastIndexOf("."), src = find(before, w.slice(1, dot));
        const cur = src && b.get(src.id); if (cur) w = "@" + cur.name + w.slice(dot);
      }
      if (w !== show(now)) parts.push(`${k}: ${w} -> ${show(now)}`);
    }
    if (parts.length) out.changed.push(`${now.name}: ${parts.join("; ")}`);
  }
  for (const [id, o] of a) if (!b.has(id)) out.removed.push(`${o.name} (${o.type})`);
  for (const s of scriptChanges(before, after)) {
    const n = after.objects.filter(o => o.type === "Script:" + s.name).length;
    out[s.was === undefined ? "added" : s.src === undefined ? "removed" : "changed"].push(`script ${s.name}` + (s.was !== undefined && s.src !== undefined ? `: new text; ${n} object${n === 1 ? " restarts" : "s restart"}` : ""));
  }
  return out;
}
