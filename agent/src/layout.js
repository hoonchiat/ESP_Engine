// Positions objects left to right by signal flow. Objects that are already on the
// sheet keep their place; only new ones are positioned.
import { slotsOf, typeOf, useScripts } from "./catalog.js";

export const NODE_W = 172, HEAD_H = 24, ROW_H = 20;          // same as the wiresheet (app.js)
const COL = 252, GAP = 24, X0 = 40, Y0 = 40;
export const nodeHeight = o => HEAD_H + Math.max(slotsOf(o.type, "in").length, slotsOf(o.type, "out").length, 1) * ROW_H + 6;

function columns(d) {
  const col = new Map(d.objects.map(o => [o.name, 0]));
  // Longest path, ignoring wires that close a loop (found by depth-first search).
  const out = new Map(d.objects.map(o => [o.name, []]));
  for (const l of d.links) out.get(l.src).push(l.dst);
  const state = new Map(), back = new Set(), order = [];
  const visit = n => {
    state.set(n, 1);
    for (const m of out.get(n)) { if (state.get(m) === 1) back.add(n + ">" + m); else if (!state.has(m)) visit(m); }
    state.set(n, 2); order.push(n);
  };
  for (const c of ["input", "output", "control"]) for (const o of d.objects) if (typeOf(o.type).category === c && !state.has(o.name)) visit(o.name);
  for (const n of order.reverse()) for (const m of out.get(n)) if (!back.has(n + ">" + m)) col.set(m, Math.max(col.get(m), col.get(n) + 1));
  const last = Math.max(0, ...col.values());
  for (const o of d.objects) if (BOARD_OUT.has(o.type)) col.set(o.name, last);
  return col;
}
const BOARD_OUT = new Set(["BoardAnalogOutput", "BoardBinaryOutput", "AnalogOutput", "BinaryOutput"]);

export function layout(d) {
  useScripts(d);
  const fresh = d.objects.filter(o => o.isNew || o.x === undefined);
  if (!fresh.length) return d;
  const kept = d.objects.filter(o => !fresh.includes(o));
  const col = columns(d), byName = new Map(d.objects.map(o => [o.name, o]));
  const near = new Map(d.objects.map(o => [o.name, []]));
  for (const l of d.links) { near.get(l.src).push(l.dst); near.get(l.dst).push(l.src); }
  const placed = new Set(kept);
  const free = (x, y, h) => ![...placed].some(p => x < p.x + NODE_W + GAP && p.x < x + NODE_W + GAP && y < p.y + nodeHeight(p) + GAP && p.y < y + h + GAP);
  const middle = o => {
    const ys = near.get(o.name).map(n => byName.get(n)).filter(p => placed.has(p)).map(p => p.y + nodeHeight(p) / 2);
    return ys.length ? ys.reduce((a, b) => a + b) / ys.length - nodeHeight(o) / 2 : null;
  };
  const put = (o, x, y) => {
    let best = Y0;
    const h = nodeHeight(o), start = Math.max(Y0, Math.round((y ?? Y0) / 10) * 10);
    for (let k = 0; k < 2000; k++) {                          // nearest free spot above or below
      if (free(x, start + k * 10, h)) { best = start + k * 10; break; }
      if (start - k * 10 >= Y0 && free(x, start - k * 10, h)) { best = start - k * 10; break; }
    }
    o.x = x; o.y = best; placed.add(o);
  };

  if (!kept.length) {
    const n = Math.max(...col.values()) + 1;
    for (let c = 0; c < n; c++) {
      const list = d.objects.filter(o => col.get(o.name) === c).map((o, i) => ({ o, i, y: middle(o) }));
      list.sort((a, b) => (a.y ?? 1e9) - (b.y ?? 1e9) || a.i - b.i);
      for (const { o, y } of list) put(o, X0 + c * COL, y ?? undefined);
    }
  } else {
    // Beside the neighbours: right of its sources, or left of what it feeds.
    for (const o of [...fresh].sort((a, b) => col.get(a.name) - col.get(b.name))) {
      const src = d.links.filter(l => l.dst === o.name).map(l => byName.get(l.src)).filter(p => placed.has(p));
      const dst = d.links.filter(l => l.src === o.name).map(l => byName.get(l.dst)).filter(p => placed.has(p));
      const x = src.length ? Math.max(...src.map(p => p.x)) + COL : dst.length ? Math.max(X0, Math.min(...dst.map(p => p.x)) - COL) : X0;
      put(o, x, middle(o) ?? Math.max(...kept.map(p => p.y + nodeHeight(p))) + GAP);
    }
  }
  for (const o of fresh) delete o.isNew;
  return d;
}
