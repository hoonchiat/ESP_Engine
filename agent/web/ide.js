// The script editor in the wiresheet, loaded when a script is first opened. It compiles and
// test-runs scripts in the browser with the controller's own engine code (ai_sim.wasm).
import css from "./ide.css";
import { loadEngine, Engine } from "../src/engine.js";
import { tokens, declared, complete, callAt, FUNCTIONS } from "../src/scriptlang.js";

const eng = window.ENG, S = v => v === undefined || v === null ? "" : typeof v === "boolean" ? String(v) : Array.isArray(v) ? "[" + v.slice(0, 8).map(S).join(", ") + (v.length > 8 ? ", …" : "") + "]" : String(Math.round(v * 1000) / 1000);
const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
const esc = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;");
document.head.append(el("style", { textContent: css }));

let engine = null;                                          // for checking; null until loaded
const engineReady = (async () => {
  const r = await fetch("/ai_sim.wasm");
  if (!r.ok) throw new Error("could not load the checker from the controller");
  await loadEngine(await r.arrayBuffer());
  engine = new Engine();
})();

let name = "", id = 0, base = "", mistake = null, shape = null, vars = new Map(), tab = "live", busy = false, note = null;
const drafts = (() => { try { return JSON.parse(localStorage.getItem("eng_drafts") || "{}"); } catch { return {}; } })();
const keepDrafts = () => { try { localStorage.setItem("eng_drafts", JSON.stringify(drafts)); } catch {} };

const ta = el("textarea", { spellcheck: false, wrap: "off", ariaLabel: "Script text" });
ta.setAttribute("autocapitalize", "off"); ta.setAttribute("autocomplete", "off");
const pre = el("pre", { ariaHidden: "true" }), gut = el("div", { className: "ide-gut" }), pop = el("div", { className: "ide-pop", hidden: true }), sig = el("div", { className: "ide-sig", hidden: true }), ruler = el("span", { className: "ide-ruler" });
const pick = el("select", { title: "Script", ariaLabel: "Script" }), state = el("span", { className: "ide-note" }), msg = el("div", { className: "ide-msg" });
const bSave = el("button", { className: "go", textContent: "Save", title: "Check it and put it on the controller (Ctrl+S)", onclick: save });
const bBack = el("button", { textContent: "Discard changes", title: "Back to the saved text", onclick: () => { setText(base); changed(); } });
const bName = el("button", { textContent: "Rename", onclick: rename });
const bAgain = el("button", { textContent: "Restart", title: "Start this script again in every object that uses it", onclick: restart });
const tabs = {}, low = el("div", { className: "ide-low" }), who = el("select", { title: "Whose live values to show", ariaLabel: "Object" });
const tabBar = el("div", { className: "ide-tabs" });
for (const [k, label] of [["live", "Live"], ["test", "Test"], ["ai", "AI"], ["help", "Help"]]) tabBar.append(tabs[k] = el("button", { textContent: label, onclick: () => { tab = k; lowerPart(); } }));
const bAi = el("button", { textContent: "Settings", title: "AI service and key", onclick: () => chats.get(name)?.settings() });
tabs.ai.hidden = !eng.meta().ai; tabs.ai.title = "Let the AI write or change this script";
tabBar.append(el("span", { className: "sp" }), who, bAgain, bAi);
const grip = el("div", { className: "ide-grip", title: "Drag to resize" }), codeBox = el("div", { className: "ide-code" }, pre, ta, ruler, pop, sig);
const root = el("section", { id: "ide", ariaLabel: "Script editor" }, grip,
  el("div", { className: "ide-head" }, pick, state, el("span", { className: "sp" }), bName, bBack, bSave, el("button", { textContent: "✕", title: "Close", ariaLabel: "Close", onclick: close })),
  el("div", { className: "ide-ed" }, gut, codeBox), msg, tabBar, low);
root.addEventListener("keydown", e => e.stopPropagation());                // the sheet's Delete, Ctrl+Z…
document.getElementById("stage").after(root);
try { const w = localStorage.getItem("eng_idew"); if (w) root.style.setProperty("--w", w); } catch {}
grip.onpointerdown = e => {
  grip.setPointerCapture(e.pointerId);
  const right = root.getBoundingClientRect().right, all = root.parentElement.clientWidth;
  grip.onpointermove = m => root.style.setProperty("--w", Math.min(82, Math.max(24, (right - m.clientX) / all * 100)).toFixed(1) + "%");
  grip.onpointerup = () => { grip.onpointermove = grip.onpointerup = null; try { localStorage.setItem("eng_idew", root.style.getPropertyValue("--w")); } catch {} window.dispatchEvent(new Event("resize")); };
};

// ---------- text ----------
const users = () => eng.nodes().filter(n => n.type === "Script:" + name);
const dirty = () => ta.value !== base;
const saved = n => eng.scripts().get(n)?.replace(/\r\n?/g, "\n");     // as a text box gives it back
function setText(s) { ta.value = s; ta.setSelectionRange(0, 0); ta.scrollTop = 0; hidePop(); }
// Typing through the browser keeps its own undo (Ctrl+Z) working.
function type(text, from = ta.selectionStart, to = ta.selectionEnd) {
  ta.focus(); ta.setSelectionRange(from, to);
  if (!(text ? document.execCommand("insertText", false, text) : from === to || document.execCommand("delete"))) { ta.setRangeText(text, from, to, "end"); ta.dispatchEvent(new Event("input")); }
}
function paint() {
  const src = ta.value, lines = src.split("\n");
  let html = "", line = 1, col = 1, bad = mistake;
  const live = new Map();
  if (tab !== "help" && vars.size) for (const d of declared(src)) if (!d.depth && d.kind !== "function" && d.kind !== "const" && vars.has(d.name)) live.set(d.line, (live.get(d.line) ? live.get(d.line) + "  " : "") + d.name + " = " + S(vars.get(d.name)));
  const tail = () => { const v = live.get(line); return v ? `<span class="live">◂ ${esc(v)}</span>` : ""; };
  const piece = (t, s) => { if (s) html += t === "name" || t === "op" || t === "ws" ? esc(s) : `<span class="t-${t}">${esc(s)}</span>`; };
  for (const k of tokens(src)) k.s.split("\n").forEach((part, i) => {
    if (i) { html += tail() + "\n"; line++; col = 1; }
    if (bad && line === bad.line && bad.col >= col && bad.col < col + part.length && k.t !== "ws") { html += `<span class="t-err t-${k.t}">${esc(part)}</span>`; bad = null; } else piece(k.t, part);
    col += part.length;
  });
  // nosemgrep: insecure-innerhtml -- Every piece of the text went through esc().
  pre.innerHTML = html + (bad && bad.line === line ? '<span class="t-err"> </span>' : "") + tail() + "\n";
  const cur = src.slice(0, ta.selectionStart).split("\n").length;
  // nosemgrep: insecure-innerhtml -- Line numbers only.
  gut.innerHTML = lines.map((_, i) => `<div class="${mistake?.line === i + 1 ? "bad" : i + 1 === cur ? "cur" : ""}">${i + 1}</div>`).join("");
  scrolled();
}
function scrolled() { pre.style.transform = `translate(${-ta.scrollLeft}px,${-ta.scrollTop}px)`; gut.scrollTop = ta.scrollTop; if (gut.firstChild) gut.firstChild.style.marginTop = ""; }
function goTo(line, col = 1) {
  const lines = ta.value.split("\n"), at = lines.slice(0, line - 1).reduce((n, l) => n + l.length + 1, 0) + col - 1;
  ta.focus(); ta.setSelectionRange(at, at);
  const h = parseFloat(getComputedStyle(ta).lineHeight); ta.scrollTop = Math.max(0, line * h - ta.clientHeight / 2);
  paint();
}
let timer = 0, justSaved = 0;                               // the button says "Saved" until then
function changed() {
  if (dirty()) drafts[name] = ta.value; else delete drafts[name];
  keepDrafts(); note = null;
  mistake = null; paint(); header();
  clearTimeout(timer); timer = setTimeout(check, 250);
}
function check() {
  clearTimeout(timer);
  if (!engine) return null;
  let r;
  try { r = engine.call("check", { src: ta.value }); } catch (e) { engine = new Engine(); r = { ok: false, line: 1, col: 1, error: "the checker stopped: " + e.message }; }
  mistake = r.ok ? null : r;
  if (r.ok) shape = r;
  paint(); header();
  if (tab === "test") { trial = null; testTab(); }
  return r;
}
function header() {
  pick.replaceChildren(...[...eng.scripts().keys()].map(n => el("option", { value: n, textContent: n + (drafts[n] !== undefined ? " *" : "") })));
  pick.value = name;
  const n = users().length, d = dirty();
  state.textContent = d ? "not saved" : "saved, " + n + (n === 1 ? " object uses it" : " objects use it"); state.className = "ide-note" + (d ? " mod" : "");
  bAgain.hidden = tab !== "live" || !n; bAgain.disabled = busy || d;
  bSave.disabled = busy || !d || !!mistake; bSave.textContent = busy ? "Wait…" : !d && Date.now() < justSaved ? "Saved ✓" : "Save"; bBack.hidden = !d; bName.disabled = busy || d; bName.title = d ? "Save or discard your changes first" : "Give this script another name";
  const say = (cls, text) => { msg.className = "ide-msg " + cls; msg.textContent = text; };
  if (mistake) say("bad", `Line ${mistake.line}: ${mistake.error}`);
  else if (note) say(note[0], note[1]);
  else if (fault && !d) say("bad", `Stopped at line ${fault.line}: ${fault.fault}. Its outputs are at their start values. Save a corrected text, or press Restart.`);
  else if (!engine) say("", "Loading the checker…");
  else say("ok", d ? "No mistakes found. Save puts it on the controller" + (n ? " and restarts " + (n === 1 ? "the object" : "the " + n + " objects") + " using it." : ".") : "No mistakes found.");
}
msg.onclick = () => { const m = mistake || (fault && !dirty() && !note ? fault : null); if (m) goTo(m.line, m.col || 1); };

// ---------- save, rename, open ----------
async function save() {
  if (busy || !dirty()) return;
  if (!check()?.ok) return;
  if (saved(name) !== base && !confirm("This script was changed on the controller since you opened it. Replace that text with yours?")) return;
  const src = ta.value, n = users().length, at = name;
  busy = true; note = ["", "Saving…"]; header();
  const r = await eng.saveScript(name, src);
  busy = false;
  if (name !== at) {                                        // closed, or another script opened, meanwhile
    if (r.ok && drafts[at] === src) { delete drafts[at]; keepDrafts(); }
    if (!root.hidden) header();
    if (!r.ok) eng.status(at + " was not saved: " + r.error, "err", 8000);
    return;
  }
  if (!r.ok) { if (r.line) mistake = r; else note = ["bad", "Not saved: " + r.error]; paint(); header(); return; }
  base = src; asked++; fault = null; vars.clear();
  justSaved = Date.now() + 3000; setTimeout(header, 3050);
  if (dirty()) drafts[name] = ta.value; else delete drafts[name];
  keepDrafts();
  note = r.dropped ? ["warn", `Saved. ${r.dropped} wire${r.dropped > 1 ? "s were" : " was"} removed because the slot is gone or has another type.`] : ["ok", "Saved." + (n ? " " + (n === 1 ? "The object runs" : n + " objects run") + " the new text." : "")];
  paint(); header(); poll();
}
async function restart() {
  busy = true; header();
  const r = await eng.saveScript(name, base);
  busy = false; asked++; fault = null; note = r.ok ? ["ok", "Restarted."] : ["bad", "Not restarted: " + r.error];
  header(); poll();
}
async function rename() {
  const to = (prompt("New name for this script:", name) || "").trim();
  if (!to || to === name) return;
  if (!/^[A-Za-z]\w{0,22}$/.test(to)) { note = ["bad", "A name has letters, digits and _, starts with a letter, and is at most 23 long."]; return header(); }
  busy = true; header();
  const was = name; name = to;                              // before the page tells us about it
  const r = await eng.saveScript(was, base, to);
  busy = false;
  if (r.ok && chats.has(was)) { chats.set(to, chats.get(was)); chats.delete(was); }
  if (name !== to) { if (!root.hidden) header(); return; }
  if (!r.ok) { name = was; note = ["bad", "Not renamed: " + r.error]; } else note = ["ok", "Renamed."];
  header(); lowerPart();
}
function open(n, objId, focus = true) {
  const src = saved(n); if (src === undefined) return;
  root.hidden = false;
  const u = eng.nodes().filter(x => x.type === "Script:" + n);
  id = u.some(x => x.id === objId) ? objId : n === name && u.some(x => x.id === id) ? id : u[0]?.id || 0;
  if (n !== name) { runEvery(0); justSaved = 0; name = n; base = src; mistake = null; shape = null; trial = null; typed = null; setText(drafts[n] ?? src); note = drafts[n] !== undefined && drafts[n] !== src ? ["warn", "These are your changes from before; they are not saved."] : null; }
  fault = null; vars = new Map();
  paint(); header(); lowerPart();
  engineReady.then(() => { const m = note; check(); note = m; header(); lowerPart(); }, e => { note = ["bad", e.message]; header(); });
  if (focus) ta.focus();
  window.dispatchEvent(new Event("resize"));
}
function close() {
  if (root.hidden) return;
  if (name && dirty() && saved(name) !== undefined) eng.status(name + " has changes that are not saved; they are kept in this browser", "err", 6000);
  root.contains(document.activeElement) && document.activeElement.blur();
  runEvery(0); root.hidden = true; name = ""; clearTimeout(timer); hidePop(); window.dispatchEvent(new Event("resize"));
}
// The person selected these objects on the sheet: stay with a script among them, else close.
function follow(ids) {
  if (root.hidden) return;
  if (root.contains(document.activeElement)) document.activeElement.blur();   // Delete now means the object
  const of = ids.map(i => eng.nodeById(i)).filter(n => n?.type.startsWith("Script:")), same = of.filter(n => n.type === "Script:" + name);
  if (same.length) { if (!same.some(n => n.id === id)) { id = same[0].id; vars = new Map(); typed = null; lowerPart(); } }
  else if (of.length) open(of[0].type.slice(7), of[0].id, false);
  else close();
}
pick.onchange = () => open(pick.value);

// ---------- live values ----------
let fault = null, polling = 0, usedBy = "";
let asked = 0;                 // a save or restart makes an answer that is still on its way out of date
async function poll() {
  clearTimeout(polling);
  if (root.hidden || !name) return;
  const now = users().map(n => n.id + n.name).join();
  if (now !== usedBy) { usedBy = now; header(); lowerPart(); return; }
  if (tab === "live" && id && !document.hidden) {
    const at = id, ask = asked, r = await fetch("/api/script?id=" + id).then(x => x.json()).catch(() => null);
    if (at === id && ask === asked && tab === "live" && r?.ok) {
      vars = new Map(r.vars.map(v => [v.name, v.v]));
      const n = eng.nodeById(id), t = n && eng.typeDef(n.type);
      if (t) for (const s of t.slots) if (s.name !== "fault") vars.set(s.name, n.vals[s.name]);
      const was = fault; fault = r.fault ? r : null;
      if (!!was !== !!fault) { if (fault) note = null; header(); }
      liveTab(r); if (!mouse) paint();
    }
  }
  clearTimeout(polling); polling = setTimeout(poll, 1000);
}
let mouse = false; ta.addEventListener("pointerdown", () => { mouse = true; }); window.addEventListener("pointerup", () => { mouse = false; });
const row = (a, b) => el("tr", {}, el("td", {}, a), el("td", {}, b));
const list = (title, rows) => el("div", {}, el("h4", { textContent: title }), rows.length ? el("table", {}, ...rows) : el("span", { className: "ide-note", textContent: "none" }));
function values(slots, val, vs) {
  const of = dir => list({ in: "Inputs", out: "Outputs", config: "Settings" }[dir], slots.filter(s => s.dir === dir).map(s => row(s.name, S(val(s)))));
  return el("div", { className: "ide-cols" }, of("in"), of("out"), of("config"), list("Variables", vs.filter(v => !slots.some(s => s.name === v.name)).map(v => row(v.name + (v.retain ? " (saved)" : ""), S(v.v)))));
}
const logBox = text => el("div", { className: "ide-log", textContent: text || "Nothing printed yet. print(\"text\", value) in the script writes here." });
function liveTab(r) {
  const n = eng.nodeById(id), t = n && eng.typeDef(n.type);
  if (!r || !t) { low.replaceChildren(el("p", { className: "ide-note", textContent: users().length ? "Reading…" : "No object uses this script yet. Drag it from the Scripts list onto the sheet." })); return; }
  low.replaceChildren(values(t.slots, s => n.vals[s.name], r.vars), logBox(r.log), el("p", { className: "ide-note", textContent: `Last loop used ${r.steps} of ${r.maxSteps} steps.` }));
}

// ---------- test: runs the text in the editor, in this browser only ----------
let trial = null, typed = null;                             // typed: name -> value the person gave
let every = 0, ticking = 0;                                 // seconds between two loops that run by themselves; 0 = off
const setScan = ms => { if (trial.scan !== ms) { trial.e.call("edit", { body: { op: "scan", ms } }); trial.scan = ms; } };
function runEvery(s) {
  every = s; clearInterval(ticking); ticking = 0;
  if (s) { ticking = setInterval(tick, s * 1000); tick(); }
  testTab();
}
// One loop, for which `every` seconds pass, so timers in the script keep real time.
function tick() {
  if (mistake || !shape || trial?.running) return;          // goes on when the text is right again
  try {
    trial ||= startTrial();
    setScan(every * 1000); trial.e.call("step", { seconds: every }); trial.seconds += every;
    if (trial.e.call("scriptlive", { id: 1 }).fault) { clearInterval(ticking); every = ticking = 0; testTab(); return; }
  } catch (e) { clearInterval(ticking); every = ticking = 0; trial = null; note = ["bad", "Test: " + e.message]; header(); testTab(); return; }
  testValues();
}
function startTrial() {
  const e = new Engine(), slots = {};
  e.call("init");
  for (const s of shape.slots) if (s.dir !== "out" && typed.has(s.name)) slots[s.name] = typed.get(s.name);
  const r = e.call("apply", { program: { scan_ms: eng.scanMs(), scripts: [{ name: "Test", src: ta.value }], objects: [{ id: 1, type: "Script:Test", name: "Test", slots }], links: [] } });
  if (!r.ok) throw new Error(r.error);
  return { e, seconds: 0, running: false, scan: eng.scanMs() };
}
async function runTrial(seconds) {
  if (trial?.running) return;
  try {
    trial ||= startTrial();
    const t = trial, scan = eng.scanMs() / 1000; let left = Math.max(1, Math.round(seconds / scan));
    setScan(eng.scanMs()); t.running = true; testTab();
    while (left > 0 && trial === t && t.running) {          // in short pieces, so the page stays usable
      const until = performance.now() + 40;
      while (left > 0 && performance.now() < until) { const k = Math.min(left, 20); t.e.call("step", { seconds: k * scan }); left -= k; t.seconds += k * scan; }
      if (left > 0) { testValues(); await new Promise(r => setTimeout(r)); }
    }
    t.running = false;
  } catch (e) { trial = null; note = ["bad", "Test: " + e.message]; header(); }
  testTab();
}
const clock = s => s < 60 ? S(s) + " s" : (s >= 3600 ? Math.floor(s / 3600) + " h " : "") + Math.floor(s % 3600 / 60) + " min " + S(s % 60) + " s";
function testTab() {
  if (tab !== "test") return;
  if (mistake || !shape) { low.replaceChildren(el("p", { className: "ide-note", textContent: mistake ? "Correct the mistake first." : "Loading…" })); return; }
  if (!typed) { typed = new Map(); const n = eng.nodeById(id); if (n) for (const s of shape.slots) if (s.dir !== "out" && n.vals[s.name] !== undefined) typed.set(s.name, n.vals[s.name]); }
  const field = s => {
    const v = typed.has(s.name) ? typed.get(s.name) : s.type === "bool" ? !!s.def : s.def;
    const i = s.type === "bool" ? el("input", { type: "checkbox", checked: !!v }) : el("input", { type: "number", step: s.int ? "1" : "any", value: v });
    i.dataset.slot = s.name;
    let wait = 0;
    const put = () => { clearTimeout(wait); const x = s.type === "bool" ? i.checked : Number(i.value) || 0; if (typed.get(s.name) === x) return; typed.set(s.name, x); if (trial) trial.e.call("event", { slot: [1, s.name, x] }); };
    i.onchange = put;
    if (s.type !== "bool") i.oninput = () => { clearTimeout(wait); if (i.value !== "") wait = setTimeout(put, 500); };       // without Enter; not after every digit
    return row(s.name + (s.dir === "config" ? " (setting)" : ""), i);
  };
  const act = low.contains(document.activeElement) && document.activeElement.dataset, focus = act && (act.slot || act.run), busy = !!trial?.running;
  const go = (label, title, f, on) => { const b = el("button", { textContent: label, title, onclick: f, disabled: busy, className: on ? "go" : "" }); b.dataset.run = label; if (on !== undefined) b.ariaPressed = String(on); return b; };
  const jump = (label, s) => go(label, "Let this much time pass at once", () => runTrial(s));
  const scroll = low.scrollTop;
  low.replaceChildren(
    el("div", { className: "ide-row" }, "Run", go("1 loop", "Run loop() once", () => { runEvery(0); runTrial(0); }), "or a loop every",
      ...[0.5, 1, 2, 5, 10].map(s => go(s + " s", `Keep running: one loop every ${s} s`, () => runEvery(s), every === s)),
      el("button", { textContent: "Stop", disabled: !every && !busy, onclick: () => { if (trial) trial.running = false; runEvery(0); } })),
    el("div", { className: "ide-row" }, "Jump ahead", jump("+1 s", 1), jump("+10 s", 10), jump("+1 min", 60), jump("+10 min", 600), jump("+1 h", 3600),
      el("button", { textContent: "Start over", disabled: !trial, onclick: () => { trial = null; testTab(); } })),
    el("p", { className: "ide-note ide-clock" }),
    el("div", { className: "ide-cols" }, list("Type in the inputs", shape.slots.filter(s => s.dir !== "out").map(field)), el("div", { className: "ide-out" }), el("div", { className: "ide-var" })),
    el("div", { className: "ide-foot" }),
    el("p", { className: "ide-note", textContent: "This runs the text above in your browser, saved or not. The controller and the equipment are not touched." }));
  testValues();
  low.scrollTop = scroll;
  if (focus) [...low.querySelectorAll("input,button")].find(x => x.dataset.slot === focus || x.dataset.run === focus)?.focus();
}
// What changes while it runs. The inputs and buttons stay, so that nobody is interrupted while typing.
function testValues() {
  const box = c => low.querySelector(".ide-" + c);
  if (tab !== "test" || !shape || !box("out")) return;
  const live = trial ? trial.e.call("live") : [], r = trial ? trial.e.call("scriptlive", { id: 1 }) : null;
  const out = s => { const x = live.find(l => l.id === 1 && l.slot === s.name); return x ? (s.type === "bool" ? !!x.v : x.v) : undefined; };
  box("clock").textContent = "Time in the test: " + clock(trial?.seconds || 0) + (every ? `. Running, one loop every ${every} s.` : "");
  box("out").replaceChildren(list("Outputs", shape.slots.filter(s => s.dir === "out" && s.name !== "fault").map(s => row(s.name, S(out(s))))));
  box("var").replaceChildren(list("Variables", (r?.vars || shape.vars).filter(v => !shape.slots.some(s => s.name === v.name)).map(v => row(v.name, S(v.v)))));
  box("foot").replaceChildren(...(r?.fault ? [el("p", { className: "ide-msg bad", textContent: `Stopped at line ${r.line}: ${r.fault}`, onclick: () => goTo(r.line) })] : []),
    ...(r ? [logBox(r.log), el("p", { className: "ide-note", textContent: `Last loop used ${r.steps} of ${r.maxSteps} steps.` })] : []));
  vars = new Map((r?.vars || []).map(v => [v.name, v.v])); if (trial) for (const s of shape.slots) if (s.name !== "fault") vars.set(s.name, s.dir === "out" ? out(s) : typed.get(s.name) ?? s.def);
  if (!mouse) paint();
}
function helpTab() {
  const line = (a, b, put) => { const r = row(a, b); r.title = "Click to put it at the cursor"; r.onclick = () => type(put); return r; };
  low.replaceChildren(el("div", { className: "ide-help" },
    el("h4", { textContent: "Slots and variables" }), el("table", {}, line("input float Temp = 20 \"note\";", "a slot on the left", "input float Temp = 20;\n"), line("output bool Fan;", "a slot on the right", "output bool Fan;\n"), line("config float Limit = 25;", "a setting; each object has its own, always saved", "config float Limit = 25;\n"),
      line("retain float hours;", "a variable that survives a power cut (saved every 5 minutes)", "retain float hours;\n"), line("float x;  timer t;  int n[10];", "variables that start fresh", "float x;\n")),
    el("h4", { textContent: "Parts" }), el("table", {}, line("start() { }", "runs once", "start() {\n}\n"), line("change() { }", "runs once when an input or a setting changes; changed(Name) tells which", "change() {\n}\n"), line("loop() { }", "runs every scan", "loop() {\n}\n")),
    el("h4", { textContent: "Functions" }), el("table", {}, ...Object.entries(FUNCTIONS).map(([f, [a, d]]) => line(`${f}(${a})`, d, f + "()"))),
    el("h4", { textContent: "Keys" }), el("table", {}, row("Ctrl+Space", "suggestions"), row("Ctrl+S", "save"), row("Ctrl+/", "comment lines in or out"), row("Tab, Shift+Tab", "move lines in or out; press Esc first to leave the text with Tab"))));
}
// ---------- AI: writes the text of this script, nothing else ----------
const chats = new Map();                                    // script name -> its conversation
function aiTab(ask) {
  if (!window.AI) {
    low.replaceChildren(el("p", { className: "ide-note", textContent: "Loading…" }));
    eng.loadAi(() => { if (tab === "ai" && !root.hidden) aiTab(ask); });
    return;
  }
  if (!chats.has(name)) {
    const mine = {};                                        // found again after a rename
    chats.set(name, Object.assign(mine, window.AI.script({ script: () => aboutScript(mine), use: src => { if (chats.get(name) !== mine) return; type(src, 0, ta.value.length); ta.setSelectionRange(0, 0); ta.scrollTop = 0; hidePop(); paint(); } })));
  }
  const c = chats.get(name);
  if (low.firstChild !== c.node) low.replaceChildren(c.node);
  if (ask) c.write(ask);
}
function aboutScript(mine) {
  const n = [...chats].find(([, c]) => c === mine)[0], u = eng.nodes().filter(x => x.type === "Script:" + n), wired = new Map();
  const slot = s => eng.slotDef("Script:" + n, s), at = (i, s) => (eng.nodeById(i)?.name || "?") + "." + s;
  for (const l of eng.links()) for (const [i, s, w] of [[l.src, l.srcSlot, at(l.dst, l.dstSlot)], [l.dst, l.dstSlot, at(l.src, l.srcSlot)]])
    if (u.some(x => x.id === i) && slot(s) && s !== "fault") { const k = wired.get(s); k ? k.with += ", " + w : wired.set(s, { slot: s, dir: slot(s).dir, type: slot(s).type, with: w }); }
  return { name: n, src: n === name ? ta.value : drafts[n] ?? saved(n) ?? "", users: u.length, wired: [...wired.values()] };
}
function lowerPart() {
  if (tab !== "test" && every) runEvery(0);
  for (const k in tabs) tabs[k].className = k === tab ? "on" : "";
  const u = users();
  if (!u.some(n => n.id === id)) id = u[0]?.id || 0;
  who.hidden = tab !== "live" || u.length < 2; who.replaceChildren(...u.map(n => el("option", { value: n.id, textContent: n.name }))); who.value = id;
  if (tab !== "live" || !id) vars = new Map();
  bAi.hidden = tab !== "ai"; low.classList.toggle("ai", tab === "ai");
  if (tab === "live") { liveTab(null); poll(); } else if (tab === "test") testTab(); else if (tab === "ai") aiTab(); else helpTab();
  paint(); header();
}
who.onchange = () => { id = +who.value; vars = new Map(); typed = null; lowerPart(); };

// ---------- suggestions ----------
let sug = null, on = 0, tabOut = false;
function where(at) {                                        // pixel position of a place in the text
  const before = ta.value.slice(0, at), nl = before.lastIndexOf("\n");
  ruler.textContent = before.slice(nl + 1);
  const h = parseFloat(getComputedStyle(ta).lineHeight);
  return { x: 10 + ruler.getBoundingClientRect().width - ta.scrollLeft, y: 8 + before.split("\n").length * h - ta.scrollTop, h };
}
function place(box, at) {
  const p = where(at), w = codeBox.clientWidth, h = codeBox.clientHeight;
  box.hidden = false;
  box.style.left = Math.max(4, Math.min(p.x, w - box.offsetWidth - 8)) + "px";
  box.style.top = (p.y + box.offsetHeight > h && p.y - p.h > box.offsetHeight ? p.y - p.h - box.offsetHeight : p.y) + "px";
}
function hidePop() { sug = null; pop.hidden = true; sig.hidden = true; }
function suggest(forced) {
  const at = ta.selectionStart;
  const s = at === ta.selectionEnd ? complete(ta.value, at, forced) : { items: [] };
  sug = s.items.length ? s : null; on = 0; pop.hidden = true; sig.hidden = true;
  if (sug) showPop();
  else {
    const c = callAt(ta.value, at);
    if (c && at === ta.selectionEnd) {
      // nosemgrep: insecure-innerhtml -- Names and texts go through esc().
      sig.innerHTML = esc(c.name) + "(" + c.args.map((a, i) => i === Math.min(c.index, c.args.length - 1) ? `<b>${esc(a)}</b>` : esc(a)).join(", ") + ")" + (c.info ? "<br>" + esc(c.info) : "");
      place(sig, at);
    }
  }
}
function showPop() {
  pop.replaceChildren(...sug.items.map((it, i) => el("div", { className: "it" + (i === on ? " on" : ""), onpointerdown: e => { e.preventDefault(); on = i; accept(); } }, it.label, el("i", { textContent: it.kind }))));
  if (sug.items[on].info) pop.append(el("div", { className: "info", textContent: sug.items[on].info }));
  place(pop, sug.from); pop.children[on].scrollIntoView({ block: "nearest" });
}
function accept() {
  const it = sug.items[on], from = sug.from, indent = /[ \t]*$/.exec(ta.value.slice(0, from).split("\n").pop())[0];
  let text = it.insert.replace(/\n/g, "\n" + (/\n/.test(it.insert) ? indent : ""));
  const cur = text.indexOf("|"), end = ta.selectionStart;
  if (cur >= 0) text = text.slice(0, cur) + text.slice(cur + 1);
  if (/^\w+\(\)?;?$/.test(text) && ta.value[end] === "(") text = it.label;
  hidePop(); type(text, from, end);
  if (cur >= 0 && text !== it.label) ta.setSelectionRange(from + cur, from + cur);
  hidePop(); if (!/ $/.test(text)) suggest(false); else suggest(true);
}
function shiftLines(change) {
  const s = ta.value, a = s.lastIndexOf("\n", ta.selectionStart - 1) + 1; let b = s.indexOf("\n", Math.max(ta.selectionStart, ta.selectionEnd - 1)); if (b < 0) b = s.length;
  const text = change(s.slice(a, b).split("\n")).join("\n");
  const one = ta.selectionStart === ta.selectionEnd, p = ta.selectionStart + text.length - (b - a);
  type(text, a, b);
  one ? ta.setSelectionRange(Math.max(a, p), Math.max(a, p)) : ta.setSelectionRange(a, a + text.length);
  hidePop();
}
ta.addEventListener("keydown", e => {
  const mod = e.ctrlKey || e.metaKey, k = e.key;
  if (mod && k.toLowerCase() === "s") { e.preventDefault(); save(); return; }
  if (mod && k === " ") { e.preventDefault(); suggest(true); return; }
  if (mod && k === "/") { e.preventDefault(); shiftLines(l => l.every(x => /^\s*(\/\/|$)/.test(x)) ? l.map(x => x.replace(/\/\/ ?/, "")) : l.map(x => x.trim() ? x.replace(/^\s*/, "$&// ") : x)); return; }
  if (sug && !mod) {
    if (k === "ArrowDown" || k === "ArrowUp") { e.preventDefault(); on = (on + (k === "ArrowDown" ? 1 : -1) + sug.items.length) % sug.items.length; showPop(); return; }
    if ((k === "Enter" || k === "Tab") && !e.shiftKey) { e.preventDefault(); accept(); return; }
    if (k === "Escape") { e.preventDefault(); hidePop(); return; }
  }
  if (k === "Escape") { hidePop(); tabOut = true; return; }
  if (k === "Tab" && !tabOut) {
    e.preventDefault();
    if (e.shiftKey) shiftLines(l => l.map(x => x.replace(/^ {1,2}|^\t/, "")));
    else if (ta.selectionStart !== ta.selectionEnd) shiftLines(l => l.map(x => x ? "  " + x : x));
    else type("  ");
  } else if (k === "Enter" && !mod) {
    e.preventDefault();
    const before = ta.value.slice(0, ta.selectionStart), after = ta.value.slice(ta.selectionEnd), pad = /^[ \t]*/.exec(before.split("\n").pop())[0];
    const open = /\{[ \t]*$/.test(before), count = c => tokens(ta.value).reduce((n, t) => t.t === "op" ? n + t.s.split(c).length - 1 : n, 0);
    const shut = open && (/^[ \t]*\}/.test(after) || count("{") > count("}") && /^[ \t]*(\n|$)/.test(after));
    type("\n" + pad + (open ? "  " : "") + (shut ? "\n" + pad + (/^[ \t]*\}/.test(after) ? "" : "}") : ""));
    if (shut) { const at = before.length + 1 + pad.length + 2; ta.setSelectionRange(at, at); }
    hidePop();
  } else if (k === "}" && /(^|\n)[ \t]*  $/.test(ta.value.slice(0, ta.selectionStart)) && ta.selectionStart === ta.selectionEnd) {
    e.preventDefault(); type("}", ta.selectionStart - 2, ta.selectionStart);
  }
  if (k !== "Shift" && k !== "Tab") tabOut = false;
});
ta.addEventListener("input", e => { changed(); if (/^insert(Text|Composition)|^delete/.test(e.inputType || "")) suggest(false); else hidePop(); });
ta.addEventListener("scroll", () => { scrolled(); hidePop(); });
ta.addEventListener("click", hidePop);
ta.addEventListener("blur", hidePop);
ta.addEventListener("keyup", e => { if (/^(Arrow|Home|End|Page)/.test(e.key) && !sug) { paint(); suggestSig(); } });
const suggestSig = () => { const s = sug; suggest(false); if (!s && sug) hidePop(); };

window.IDE = {
  open, close, follow,
  ask(text) { if (root.hidden) return; tab = "ai"; lowerPart(); aiTab(text); },
  // the controller's scripts were read again: another text, a new name, or gone
  changed() {
    if (root.hidden || !name || busy) return;
    const src = saved(name);
    if (src === undefined) { close(); return; }
    if (src !== base) { const mine = dirty(); base = src; if (!mine) { setText(src); note = ["warn", "The text was changed on the controller."]; const m = note; check(); note = m; } }
    header(); setTimeout(lowerPart);
  },
  gone(n) { chats.delete(n); delete drafts[n]; keepDrafts(); if (n === name) close(); },
};
