// Puts a correction into the last draft, so that the AI need not write everything again.
// Whatever a correction does not mention stays as it was: something forgotten then fails a
// check or a test, instead of vanishing from the application without a word.
const list = x => Array.isArray(x) ? x : [];
const isObject = x => !!x && typeof x === "object" && !Array.isArray(x);

export const canCorrect = reply => !!reply && !reply.script && !reply.questions?.length && (list(reply.edits).length > 0 || !!reply.src?.length);

// A whole new draft instead of a correction? The AI says so with "correction", or shows it by leaving that out and writing about as much as before.
const isWhole = (last, r) => !r.correction && list(r.tests).length >= list(last.tests).length && (last.src ? !!r.src?.length : list(r.edits).length >= 0.7 * list(last.edits).length);

function mergeEdits(edits, fixes) {
  let out = structuredClone(edits);
  for (const f of fixes) {
    if (!isObject(f)) { out.push(f); continue; }             // the checks report it
    const own = out.filter(e => e?.name === f.name), added = own.some(e => e.op === "add");
    const old = own.findLast(e => e.op === "add" || e.op === "update");
    if (f.op === "remove") {
      out = out.filter(e => e?.name !== f.name);
      if (!added) out.push(f);                               // it is on the user's sheet
    } else if (old && (f.op === "add" || f.op === "update") && !(f.type && old.type && f.type !== old.type)) {
      const set = isObject(f.set) ? f.set : {};
      old.set = { ...old.set, ...set };
      if (old.op === "add") for (const k in set) if (set[k] === null) delete old.set[k];
      if (f.expr !== undefined) old.expr = f.expr;
    } else if (old && f.type) out[out.indexOf(old)] = { ...f, op: old.op === "add" ? "add" : f.op };   // another type of object
    else {
      if (f.op === "update") out = out.filter(e => !(e?.name === f.name && e.op === "remove"));      // it is to stay after all
      if (f.op !== "add" && f.op !== "update") out = out.filter(e => !(e?.name === f.name && e.op === f.op));
      out.push(f);
    }
  }
  return out;
}

// Returns the corrected draft in full. last must pass canCorrect.
export function correct(last, r) {
  if (!isObject(r) || r.script || r.questions?.length || r.io?.length || isWhole(last, r)) return r;
  const drop = new Set(list(r.drop)), out = { ...last };
  delete out.correction; delete out.drop;
  for (const k of ["summary", "assumptions"]) if (r[k]?.length) out[k] = r[k];
  if (last.src) { if (r.src?.length) out.src = r.src; }
  else out.edits = mergeEdits(list(last.edits).filter(e => !drop.has(e?.name)), list(r.edits));
  const tests = list(last.tests).filter(t => !drop.has(t?.name));
  for (const t of list(r.tests)) { const i = tests.findIndex(x => x?.name === t?.name); if (i < 0) tests.push(t); else tests[i] = t; }
  out.tests = tests;
  return out;
}
