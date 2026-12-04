// ESP_Engine wiresheet — dependency-free SVG editor.
"use strict";

const SVGNS = "http://www.w3.org/2000/svg";
const NODE_W = 172, HEAD_H = 24, ROW_H = 20, PORT_R = 6, SNAP_R = 26;

const $ = (id) => document.getElementById(id);
const canvas = $("canvas"), layerNodes = $("layerNodes"), layerLinks = $("layerLinks");
const rubber = $("rubber"), tempLink = $("tempLink"), ctxmenu = $("ctxmenu"), statusEl = $("status");

let META = null;
let nodes = [];                 // {id,type,name,order,x,y,vals:{slot:val}}
let links = [];                 // {src,srcSlot,dst,dstSlot}
let nextId = 1;
let sel = new Set();            // selected node ids
let selLink = null;             // selected link (for easy delete)
let clipboard = null;           // {nodes:[...], links:[...]}
let statusTimer = 0;
let dirty = false;              // unsaved structural changes -> Program enabled
let programmed = new Set();     // node ids that exist in the RUNNING engine (safe to live-edit)
let currentView = "wiresheet";  // "wiresheet" | "dashboard"
const liveSubs = new Set();     // dashboard callbacks fed each /ws live frame
const readySubs = new Set();    // callbacks fired once META is loaded

// ---------- meta helpers ----------
const typeDef = (name) => META.types.find(t => t.name === name);
const slotDef = (type, slot) => typeDef(type).slots.find(s => s.name === slot);
// Only linkable slots appear on a node: IN ports on the left, OUT ports on the
// right. CONFIG slots can't be linked, so they're hidden from the wiresheet and
// edited in the property panel instead.
const inSlots    = (t) => typeDef(t).slots.filter(s => s.dir === "in");
const outSlots   = (t) => typeDef(t).slots.filter(s => s.dir === "out");
const nodeById   = (id) => nodes.find(n => n.id === id);
const inLinked = (id, slot) => links.some(l => l.dst === id && l.dstSlot === slot);
// firmware capacity (from /api/meta; fall back to the known ceilings)
const maxObjs  = () => (META && META.maxObjs)  || 128;
const maxLinks = () => (META && META.maxLinks) || 300;

function uniqueName(base) {
  if (!nodes.some(n => n.name === base)) return base;
  let i = 1; while (nodes.some(n => n.name === base + "_" + i)) i++;
  return base + "_" + i;
}
function fmt(v, type) {
  if (type === "bool") return (v === true || v === 1 || v === "true") ? "T" : "F";
  const n = Number(v); if (!isFinite(n)) return "0";
  return (Math.round(n * 100) / 100).toString();
}

// ---------- geometry ----------
function nodeHeight(n) {
  const rows = Math.max(inSlots(n.type).length, outSlots(n.type).length, 1);
  return HEAD_H + rows * ROW_H + 6;
}
function portPos(n, slot) {
  const sd = slotDef(n.type, slot);
  if (sd.dir === "out") {
    const oidx = outSlots(n.type).findIndex(s => s.name === slot);
    return { x: n.x + NODE_W, y: n.y + HEAD_H + oidx * ROW_H + ROW_H / 2 };
  }
  const idx = inSlots(n.type).findIndex(s => s.name === slot);
  return { x: n.x, y: n.y + HEAD_H + idx * ROW_H + ROW_H / 2 };
}
function toLocal(evt) {
  const p = canvas.createSVGPoint(); p.x = evt.clientX; p.y = evt.clientY;
  return p.matrixTransform(canvas.getScreenCTM().inverse());
}
// Nearest VALID input port (matching type, not already linked) within SNAP_R of loc,
// so dropping a link doesn't require pixel precision. Returns {node,slot,x,y} or null.
function nearestInPort(loc, srcType) {
  let best = null, bestD = SNAP_R;
  for (const n of nodes) {
    for (const s of inSlots(n.type)) {
      if (s.type !== srcType) continue;
      if (inLinked(n.id, s.name)) continue;
      const pp = portPos(n, s.name);
      const d = Math.hypot(pp.x - loc.x, pp.y - loc.y);
      if (d < bestD) { bestD = d; best = { node: n.id, slot: s.name, x: pp.x, y: pp.y }; }
    }
  }
  return best;
}
// highlight the currently-snapped target port (and clear the previous one)
function setSnap(snap) {
  if (drag && drag.snapEl) drag.snapEl.classList.remove("snap");
  if (drag) { drag.snap = snap || null; drag.snapEl = null; }
  if (snap) {
    const el = layerNodes.querySelector(`circle.pin[data-node="${snap.node}"][data-slot="${snap.slot}"]`);
    if (el) { el.classList.add("snap"); if (drag) drag.snapEl = el; }
  }
}

// ---------- rendering ----------
let raf = 0;
function redraw() { if (!raf) raf = requestAnimationFrame(() => { raf = 0; draw(); }); }

function mk(tag, attrs, parent) {
  const e = document.createElementNS(SVGNS, tag);
  for (const k in attrs) e.setAttribute(k, attrs[k]);
  if (parent) parent.appendChild(e);
  return e;
}

function draw() {
  // links: a visible thin path + a wide transparent hit-path (easy to click)
  layerLinks.textContent = "";
  for (const l of links) {
    const a = nodeById(l.src), b = nodeById(l.dst);
    if (!a || !b) continue;
    const p1 = portPos(a, l.srcSlot), p2 = portPos(b, l.dstSlot);
    const dx = Math.max(30, Math.abs(p2.x - p1.x) / 2);
    const d = `M ${p1.x} ${p1.y} C ${p1.x + dx} ${p1.y}, ${p2.x - dx} ${p2.y}, ${p2.x} ${p2.y}`;
    const g = mk("g", {}, layerLinks);
    mk("path", { class: "link " + slotDef(a.type, l.srcSlot).type + (l === selLink ? " sel" : ""), d }, g);
    const hit = mk("path", { class: "link-hit", d }, g);
    const del = () => { links = links.filter(x => x !== l); if (selLink === l) selLink = null; setDirty(true); redraw(); };
    hit.addEventListener("pointerdown", (e) => { e.stopPropagation(); selLink = l; selectOnly(null); redraw(); });
    hit.addEventListener("contextmenu", (e) => { e.preventDefault(); e.stopPropagation(); del(); });
    hit.addEventListener("dblclick", (e) => { e.stopPropagation(); del(); });
  }
  // nodes
  layerNodes.textContent = "";
  for (const n of nodes) {
    const t = typeDef(n.type), h = nodeHeight(n);
    const g = mk("g", { class: "node cat-" + t.category + (sel.has(n.id) ? " sel" : ""),
                        transform: `translate(${n.x},${n.y})` }, layerNodes);
    g.dataset.id = n.id;
    mk("rect", { class: "body", x: 0, y: 0, width: NODE_W, height: h, rx: 8 }, g);
    mk("rect", { class: "head", x: 0, y: 0, width: NODE_W, height: HEAD_H, rx: 8 }, g);
    const title = mk("text", { class: "title", x: 8, y: 16 }, g);
    title.textContent = n.name;

    // input slots (left side, linkable). Config slots are hidden here — edit them in the panel.
    inSlots(n.type).forEach((s, i) => {
      const y = HEAD_H + i * ROW_H + ROW_H / 2;
      const c = mk("circle", { class: "port pin " + s.type + (inLinked(n.id, s.name) ? " linked" : ""),
                               cx: 0, cy: y, r: PORT_R }, g);
      c.dataset.node = n.id; c.dataset.slot = s.name;
      const txt = mk("text", { class: "slot", x: 11, y: y + 4 }, g);
      txt.dataset.live = n.id + "/" + s.name;
      txt.dataset.name = s.name;
      txt.textContent = s.name + "=" + fmt(n.vals[s.name], s.type);
    });
    // out slots (right side), one row each
    outSlots(n.type).forEach((os, i) => {
      const y = HEAD_H + i * ROW_H + ROW_H / 2;
      const c = mk("circle", { class: "port pout " + os.type, cx: NODE_W, cy: y, r: PORT_R }, g);
      c.dataset.node = n.id; c.dataset.slot = os.name;
      const txt = mk("text", { class: "val", x: NODE_W - 11, y: y + 4, "text-anchor": "end" }, g);
      txt.dataset.live = n.id + "/" + os.name; txt.dataset.name = os.name;
      txt.textContent = os.name + "=" + fmt(n.vals[os.name] ?? 0, os.type);
    });
  }

  // size the canvas so the stage can scroll to reach off-view content
  const stage = canvas.parentElement;
  let w = stage.clientWidth, h = stage.clientHeight;
  for (const n of nodes) { w = Math.max(w, n.x + NODE_W + 120); h = Math.max(h, n.y + nodeHeight(n) + 120); }
  canvas.setAttribute("width", w); canvas.setAttribute("height", h);
  const bg = $("bg"); if (bg) { bg.setAttribute("width", w); bg.setAttribute("height", h); }
  updateCounts();
  renderMinimap();
}

// live value overlay (phase 3 feeds this)
function applyLive(list) {
  for (const it of list) {
    if (it.id === -1 && it.slot === "scan_us") { updateScanTime(it.v); continue; }
    const el = layerNodes.querySelector(`text[data-live="${it.id}/${it.slot}"]`);
    if (!el) continue;
    const n = nodeById(it.id); if (!n) continue;
    const type = slotDef(n.type, it.slot).type;
    el.textContent = el.dataset.name + "=" + fmt(it.v, type);
  }
  // fan the same frame out to the dashboard (dashboard.js), if any
  for (const cb of liveSubs) { try { cb(list); } catch (e) {} }
}

// ---------- floating mini-map ----------
// A scaled overview of the whole sheet (every node + link) plus a rectangle for
// the visible viewport; click/drag it to pan. The svg's viewBox is the full
// canvas, so nodes/links draw in canvas coordinates and SVG scaling does the
// rest. Visibility is user-toggled and persisted; it only shows on the wiresheet.
let minimapOn = true;
try { const v = localStorage.getItem("eng_minimap"); if (v !== null) minimapOn = v === "1"; } catch (e) {}
function renderMinimap() {
  const box = $("minimap"), svg = $("mmsvg");
  if (!box || !svg || box.classList.contains("hidden")) return;
  const cw = Number(canvas.getAttribute("width")) || 1, ch = Number(canvas.getAttribute("height")) || 1;
  svg.setAttribute("viewBox", "0 0 " + cw + " " + ch);
  svg.textContent = "";
  for (const l of links) {
    const a = nodeById(l.src), b = nodeById(l.dst); if (!a || !b) continue;
    const p1 = portPos(a, l.srcSlot), p2 = portPos(b, l.dstSlot);
    mk("line", { class: "mm-link", x1: p1.x, y1: p1.y, x2: p2.x, y2: p2.y }, svg);
  }
  for (const n of nodes)
    mk("rect", { class: "mm-node cat-" + groupOf(typeDef(n.type)), x: n.x, y: n.y, width: NODE_W, height: nodeHeight(n), rx: 6 }, svg);
  const stage = canvas.parentElement;
  mk("rect", { class: "mm-view", x: stage.scrollLeft, y: stage.scrollTop, width: stage.clientWidth, height: stage.clientHeight }, svg);
  positionMinimap();
}
// cheap per-scroll updates: move the viewport rect and re-pin the panel
function updateMinimapView() {
  const box = $("minimap"); if (!box || box.classList.contains("hidden")) return;
  const r = $("mmsvg") && $("mmsvg").querySelector(".mm-view");
  if (r) { const s = canvas.parentElement;
    r.setAttribute("x", s.scrollLeft); r.setAttribute("y", s.scrollTop);
    r.setAttribute("width", s.clientWidth); r.setAttribute("height", s.clientHeight); }
  positionMinimap();
}
function positionMinimap() {
  const box = $("minimap"); if (!box || box.classList.contains("hidden")) return;
  const s = canvas.parentElement, mw = box.offsetWidth || 212, mh = box.offsetHeight || 160;
  box.style.left = Math.max(0, s.scrollLeft + s.clientWidth - mw - 16) + "px";
  box.style.top  = Math.max(0, s.scrollTop + s.clientHeight - mh - 16) + "px";
}
function applyMinimap() {
  const box = $("minimap"), btn = $("btnMinimap"); if (!box) return;
  const show = minimapOn && currentView === "wiresheet";
  box.classList.toggle("hidden", !show);
  if (btn) btn.classList.toggle("primary", minimapOn);
  if (show) renderMinimap();
}
function setMinimap(on) {
  minimapOn = on;
  try { localStorage.setItem("eng_minimap", on ? "1" : "0"); } catch (e) {}
  applyMinimap();
}
function initMinimap() {
  const box = $("minimap"), svg = $("mmsvg"), btn = $("btnMinimap");
  if (btn) btn.addEventListener("click", () => setMinimap(!minimapOn));
  const x = box && box.querySelector(".mm-x");
  if (x) x.addEventListener("click", () => setMinimap(false));
  const stage = canvas.parentElement;
  stage.addEventListener("scroll", updateMinimapView, { passive: true });
  if (svg) {
    let panning = false;
    const pan = (e) => {
      const m = svg.getScreenCTM(); if (!m) return;
      const pt = svg.createSVGPoint(); pt.x = e.clientX; pt.y = e.clientY;
      const loc = pt.matrixTransform(m.inverse());          // -> canvas coords
      stage.scrollLeft = loc.x - stage.clientWidth / 2;
      stage.scrollTop  = loc.y - stage.clientHeight / 2;
      updateMinimapView(); e.preventDefault();
    };
    svg.addEventListener("pointerdown", (e) => { panning = true; try { svg.setPointerCapture(e.pointerId); } catch (err) {} pan(e); });
    svg.addEventListener("pointermove", (e) => { if (panning) pan(e); });
    const stop = () => { panning = false; };
    svg.addEventListener("pointerup", stop);
    svg.addEventListener("pointercancel", stop);
  }
  applyMinimap();
}

// ---------- library ----------
const LIB_GROUPS = { input: "Inputs", control: "Control", output: "Outputs", bacnet: "BACnet" };
const groupOf = (t) => t.name.indexOf("BACnet") === 0 ? "bacnet" : t.category;
// collapse state for library sections, persisted per browser
const COLLAPSE_KEY = "eng_libcollapse";
function loadCollapse() { try { const r = localStorage.getItem(COLLAPSE_KEY); if (r) return JSON.parse(r) || {}; } catch (e) {} return {}; }
function saveCollapse(c) { try { localStorage.setItem(COLLAPSE_KEY, JSON.stringify(c)); } catch (e) {} }
// A collapsible section: a clickable header (caret + title + optional right-side
// controls) over a body. Clicking the header toggles, except on the controls.
function makeSection(key, title, headerExtra, onToggle) {
  const col = loadCollapse();
  const sec = document.createElement("div"); sec.className = "lib-sec" + (col[key] ? " collapsed" : "");
  const hdr = document.createElement("div"); hdr.className = "lib-group";
  const car = document.createElement("span"); car.className = "caret"; car.textContent = "▾";
  const lbl = document.createElement("span"); lbl.className = "secname"; lbl.textContent = title;
  hdr.appendChild(car); hdr.appendChild(lbl);
  if (headerExtra) hdr.appendChild(headerExtra);
  const body = document.createElement("div"); body.className = "lib-secbody";
  hdr.addEventListener("click", (e) => {
    if (e.target.closest(".ulbar")) return;             // header controls act, not toggle
    const c = loadCollapse(); const now = !sec.classList.contains("collapsed");
    c[key] = now; sec.classList.toggle("collapsed", now); saveCollapse(c);
    if (onToggle) onToggle(now);
  });
  sec.appendChild(hdr); sec.appendChild(body);
  return { sec, body, hdr };
}
function renderLibrary() {
  const host = $("libTypes"); if (!host) return; host.textContent = "";
  for (const g in LIB_GROUPS) {
    const types = META.types.filter(t => groupOf(t) === g);
    if (!types.length) continue;
    const { sec, body } = makeSection("type_" + g, LIB_GROUPS[g]);
    types.forEach(t => {
      const d = document.createElement("div");
      d.className = "lib-item cat-" + g; d.draggable = true;
      d.innerHTML = `<span class="dot"></span>${t.name}`;
      d.addEventListener("dragstart", (e) => e.dataTransfer.setData("text/type", t.name));
      body.appendChild(d);
    });
    host.appendChild(sec);
  }
  renderUserLib();
}
// Draggable divider between the object-type list and My Library: sets an explicit
// height on #libUser (the types region flexes to fill the rest). Persisted.
const LIBSPLIT_KEY = "eng_libsplit";
function userMax() { const a = $("library"); return a ? Math.max(80, a.getBoundingClientRect().height * 0.62) : 9999; }
function clampUser() {
  const user = $("libUser"); if (!user || !user.style.height) return;
  const h = parseInt(user.style.height, 10), m = userMax();
  if (h > m) user.style.height = Math.round(m) + "px";
}
// Keep the My Library panel height sane vs its collapsed state: collapsed shrinks
// to just the header; expanded restores the stored drag height.
function applyUserHeight(collapsed) {
  const user = $("libUser"); if (!user) return;
  if (collapsed) { user.style.height = ""; return; }
  const stored = parseInt(localStorage.getItem(LIBSPLIT_KEY) || "", 10);
  if (stored > 0) { user.style.height = stored + "px"; clampUser(); }
}
function initLibSplit() {
  const split = $("libSplit"), user = $("libUser"), aside = $("library");
  if (!split || !user || !aside) return;
  if (!loadCollapse().userlib) applyUserHeight(false);     // restore unless My Library is collapsed
  let drag = null;
  split.addEventListener("pointerdown", (e) => {
    if (loadCollapse().userlib) return;                    // nothing to resize while collapsed
    drag = { y: e.clientY, h: user.getBoundingClientRect().height };
    split.setPointerCapture(e.pointerId); e.preventDefault();
  });
  split.addEventListener("pointermove", (e) => {
    if (!drag) return;
    let nh = drag.h + (drag.y - e.clientY);                // drag up grows My Library
    nh = Math.max(60, Math.min(nh, userMax()));
    user.style.height = nh + "px";
  });
  const end = () => {
    if (!drag) return; drag = null;
    try { localStorage.setItem(LIBSPLIT_KEY, String(Math.round(user.getBoundingClientRect().height))); } catch (err) {}
  };
  split.addEventListener("pointerup", end);
  split.addEventListener("pointercancel", end);
  window.addEventListener("resize", clampUser);
}

// ---------- node ops ----------
function addNode(type, x, y) {
  if (nodes.length >= maxObjs()) {
    setStatus("object limit reached (" + maxObjs() + ") — delete some to add more", "err", 4000);
    return null;
  }
  const t = typeDef(type);
  const n = { id: nextId++, type, name: uniqueName(type), order: nodes.length,
              x: Math.round(x), y: Math.round(y), vals: {} };
  t.slots.forEach(s => { if (s.dir !== "out") n.vals[s.name] = (s.type === "bool") ? (s.def !== 0) : s.def; });
  nodes.push(n);
  selectOnly(n.id); setDirty(true); redraw(); return n;
}
function deleteSelected() {
  if (!sel.size) return;
  nodes = nodes.filter(n => !sel.has(n.id));
  links = links.filter(l => !sel.has(l.src) && !sel.has(l.dst));
  sel.clear(); setDirty(true); renderProps(); redraw();
}
function addLink(src, srcSlot, dst, dstSlot) {
  const a = nodeById(src), b = nodeById(dst); if (!a || !b) return "missing node";
  const sdS = slotDef(a.type, srcSlot), sdD = slotDef(b.type, dstSlot);
  if (sdS.dir !== "out") return "source must be an output";
  if (sdD.dir !== "in")  return "target must be an input";
  if (sdS.type !== sdD.type) return "type mismatch (" + sdS.type + " → " + sdD.type + ")";
  if (inLinked(dst, dstSlot)) return "input already linked";
  if (links.length >= maxLinks()) return "link limit reached (" + maxLinks() + ")";
  links.push({ src, srcSlot, dst, dstSlot }); setDirty(true); redraw(); return null;
}

// ---------- selection ----------
function selectOnly(id) { sel = new Set(id != null ? [id] : []); renderProps(); }
function setStatus(msg, cls, autoMs) {
  statusEl.textContent = msg || "";
  statusEl.className = "status " + (cls || "");
  if (statusTimer) { clearTimeout(statusTimer); statusTimer = 0; }
  if (msg && autoMs) statusTimer = setTimeout(() => {
    statusEl.textContent = ""; statusEl.className = "status"; statusTimer = 0;
  }, autoMs);
}

// Program button reflects unsaved STRUCTURAL changes; live slot edits don't count.
function setDirty(v) { dirty = v; const b = $("btnProgram"); if (b) b.disabled = !v; }

// live-edit a slot on the device without reprogramming
function liveSet(id, slot, value) {
  // A newly-added object isn't in the running engine until the user Programs.
  // Writing /api/slot for it would hit "object not found"; the value is already
  // held locally (n.vals) and goes to the device on Program, so just skip.
  if (!programmed.has(id)) { setStatus("edit saved · Program to apply", "", 2500); return; }
  fetch("/api/slot", { method: "POST", headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ id, slot, value }) })
    .then(r => r.json())
    .then(j => setStatus(j.ok ? ("set " + slot + " ✓") : ("set failed: " + (j.error || "")), j.ok ? "ok" : "err", j.ok ? 2000 : 4000))
    .catch(() => setStatus("set failed", "err", 4000));
}

// A dashboard widget just wrote a slot live (via ENG.slotWrite). Mirror the new
// value into the wiresheet's in-memory model, exactly as the property panel does
// on its own edits (n.vals, coerced to the slot's type). Without this the two
// views disagree -- the dashboard shows the new value but the wiresheet keeps the
// old one -- and a later Program from the wiresheet would clobber the device with
// the stale value. The slot may belong to an object not yet Programmed; n.vals is
// still the right place for it (it ships on the next Program, like a panel edit).
function syncVal(id, slot, value) {
  const n = nodeById(id); if (!n) return;
  const td = typeDef(n.type), sd = td && td.slots.find(x => x.name === slot);
  if (!sd || sd.dir === "out") return;          // out slots aren't held in n.vals
  n.vals[slot] = (sd.type === "bool") ? !!value : Number(value);
}

// actual scan-cycle time readout (vs the configured period)
function updateScanTime(us) {
  const el = $("scanActual"); if (!el) return;
  const ms = us / 1000, period = Number($("scanMs").value) || 50;
  el.textContent = "actual " + ms.toFixed(ms < 10 ? 2 : 1) + " ms";
  el.className = "scanact" + (ms > period ? " over" : (ms > period * 0.8 ? " warn" : ""));
}

// objects/links in use vs the firmware capacity (beside the scan readout) so an
// engineer can see how close a sheet is to the MAX_OBJS / MAX_LINKS ceilings.
function updateCounts() {
  const el = $("countReadout"); if (!el) return;
  const oMax = maxObjs(), lMax = maxLinks();
  const cls = (n, max) => n >= max ? "over" : (n >= max * 0.8 ? "warn" : "");
  const part = (label, n, max) => {
    const s = document.createElement("span");
    s.className = "cn " + cls(n, max);
    s.textContent = label + " " + n + "/" + max;
    return s;
  };
  el.textContent = "";
  el.appendChild(part("obj", nodes.length, oMax));
  el.appendChild(document.createTextNode(" · "));
  el.appendChild(part("links", links.length, lMax));
}

// ---------- property panel ----------
function renderProps() {
  const p = $("props");
  if (sel.size !== 1) { p.classList.add("hidden"); redraw(); return; }
  const n = nodeById([...sel][0]); if (!n) { p.classList.add("hidden"); return; }
  const t = typeDef(n.type);
  p.classList.remove("hidden");
  p.innerHTML = `<h3 id="pn"></h3><div class="ptype"></div>`;
  p.querySelector("#pn").textContent = n.name;
  p.querySelector(".ptype").textContent = t.name + " · " + t.category;

  const nameL = document.createElement("label"); nameL.textContent = "name"; p.appendChild(nameL);
  const nameI = document.createElement("input"); nameI.type = "text"; nameI.value = n.name;
  nameI.addEventListener("change", () => {
    const v = nameI.value.trim();
    if (!v) { nameI.value = n.name; return; }
    if (nodes.some(o => o !== n && o.name === v)) { setStatus("name '" + v + "' already used", "err"); nameI.value = n.name; return; }
    n.name = v; setStatus(""); setDirty(true); p.querySelector("#pn").textContent = v; redraw();
  });
  p.appendChild(nameI);

  t.slots.forEach(s => {
    if (s.dir === "out") return;
    const lab = document.createElement("label"); lab.textContent = s.name + " (" + s.dir + ", " + s.type + ")"; p.appendChild(lab);
    if (s.dir === "in" && inLinked(n.id, s.name)) {
      const d = document.createElement("div"); d.className = "linked"; d.textContent = "driven by a link"; p.appendChild(d); return;
    }
    if (s.name === "pin") {
      const selEl = document.createElement("select");
      const pins = (n.type === "AnalogInput") ? META.adcPins : META.dioPins;
      [-1, ...pins].forEach(pn => { const o = document.createElement("option"); o.value = pn;
        o.textContent = pn < 0 ? "(none)" : "GPIO" + pn; selEl.appendChild(o); });
      selEl.value = n.vals[s.name];
      selEl.addEventListener("change", () => { n.vals[s.name] = Number(selEl.value); liveSet(n.id, s.name, Number(selEl.value)); redraw(); });
      p.appendChild(selEl); return;
    }
    if (s.type === "bool") {
      const wrap = document.createElement("div"); wrap.className = "chk";
      const cb = document.createElement("input"); cb.type = "checkbox"; cb.checked = !!n.vals[s.name];
      cb.addEventListener("change", () => { n.vals[s.name] = cb.checked; liveSet(n.id, s.name, cb.checked); redraw(); });
      const sp = document.createElement("span"); sp.textContent = s.name;
      wrap.appendChild(cb); wrap.appendChild(sp); p.appendChild(wrap);
    } else {
      const inp = document.createElement("input"); inp.type = "number"; inp.step = "any"; inp.value = n.vals[s.name];
      inp.addEventListener("change", () => { n.vals[s.name] = Number(inp.value); liveSet(n.id, s.name, Number(inp.value)); redraw(); });
      p.appendChild(inp);
    }
  });

  if (n.type === "BACnetServer") {
    const box = document.createElement("div"); box.className = "hint"; box.textContent = "loading status…"; p.appendChild(box);
    fetch("/api/bacnet").then(r => r.json()).then(j => {
      box.innerHTML = "<b>Server status</b><br>state: " + (j.running ? "running ✓" : "stopped") +
        "<br>ip:port: " + j.ip + ":" + j.port + "<br>device: " + j.instance + "<br>objects: " + j.objects;
    }).catch(() => { box.textContent = "status unavailable"; });
  }

  const del = document.createElement("button"); del.className = "del"; del.textContent = "Delete object";
  del.addEventListener("click", deleteSelected); p.appendChild(del);

  const hint = document.createElement("div"); hint.className = "hint";
  hint.innerHTML = "Drag a <b>right</b> port to a <b>left</b> port to link.<br>" +
    "Right-click canvas to add · right-click a link to delete.<br>" +
    "Drag-select, then <code>Ctrl+C</code>/<code>Ctrl+V</code> to duplicate · <code>Del</code> to remove.";
  p.appendChild(hint);
}

// ---------- pointer interaction ----------
let drag = null;  // {mode, ...}

canvas.addEventListener("pointerdown", (e) => {
  hideMenu();
  if (selLink) { selLink = null; redraw(); }
  const port = e.target.closest(".port");
  const nodeG = e.target.closest(".node");
  const loc = toLocal(e);
  if (port && port.classList.contains("pout")) {           // start a link from an output
    drag = { mode: "link", src: +port.dataset.node, srcSlot: port.dataset.slot };
    const pp = portPos(nodeById(drag.src), drag.srcSlot);
    tempLink.classList.remove("hidden");
    tempLink.setAttribute("d", `M ${pp.x} ${pp.y} L ${loc.x} ${loc.y}`);
    canvas.classList.add("linking");
    canvas.setPointerCapture(e.pointerId); e.preventDefault(); return;
  }
  if (nodeG) {                                             // select / move node(s)
    const id = +nodeG.dataset.id;
    if (e.shiftKey) { sel.has(id) ? sel.delete(id) : sel.add(id); renderProps(); }
    else if (!sel.has(id)) selectOnly(id);
    const offs = [...sel].map(i => { const n = nodeById(i); return { n, dx: loc.x - n.x, dy: loc.y - n.y }; });
    drag = { mode: "move", offs };
    canvas.setPointerCapture(e.pointerId); e.preventDefault(); return;
  }
  // empty canvas -> rubber-band
  if (!e.shiftKey) selectOnly(null);
  drag = { mode: "rubber", x0: loc.x, y0: loc.y };
  rubber.classList.remove("hidden");
  rubber.setAttribute("x", loc.x); rubber.setAttribute("y", loc.y);
  rubber.setAttribute("width", 0); rubber.setAttribute("height", 0);
  canvas.setPointerCapture(e.pointerId);
});

canvas.addEventListener("pointermove", (e) => {
  if (!drag) return;
  const loc = toLocal(e);
  if (drag.mode === "move") {
    for (const o of drag.offs) { o.n.x = Math.round(loc.x - o.dx); o.n.y = Math.round(loc.y - o.dy); }
    drag.moved = true; redraw();
  } else if (drag.mode === "link") {
    const pp = portPos(nodeById(drag.src), drag.srcSlot);
    const srcType = slotDef(nodeById(drag.src).type, drag.srcSlot).type;
    const snap = nearestInPort(loc, srcType);     // snap to a valid target port when close
    setSnap(snap);
    canvas.classList.toggle("link-ok", !!snap);
    const end = snap ? { x: snap.x, y: snap.y } : loc;
    const dx = Math.max(30, Math.abs(end.x - pp.x) / 2);
    tempLink.setAttribute("d", `M ${pp.x} ${pp.y} C ${pp.x + dx} ${pp.y}, ${end.x - dx} ${end.y}, ${end.x} ${end.y}`);
  } else if (drag.mode === "rubber") {
    const x = Math.min(drag.x0, loc.x), y = Math.min(drag.y0, loc.y);
    const w = Math.abs(loc.x - drag.x0), h = Math.abs(loc.y - drag.y0);
    rubber.setAttribute("x", x); rubber.setAttribute("y", y);
    rubber.setAttribute("width", w); rubber.setAttribute("height", h);
    drag.rect = { x, y, w, h };
  }
});

canvas.addEventListener("pointerup", (e) => {
  if (!drag) return;
  if (drag.mode === "link") {
    tempLink.classList.add("hidden");
    canvas.classList.remove("linking", "link-ok");
    if (drag.snapEl) drag.snapEl.classList.remove("snap");
    let tgt = drag.snap;                                  // snapped target (forgiving)
    if (!tgt) {                                           // fallback: exact release on a port
      const el = document.elementFromPoint(e.clientX, e.clientY);
      if (el && el.classList.contains("pin")) tgt = { node: +el.dataset.node, slot: el.dataset.slot };
    }
    if (tgt) {
      const err = addLink(drag.src, drag.srcSlot, tgt.node, tgt.slot);
      setStatus(err ? ("link rejected: " + err) : "linked ✓", err ? "err" : "ok", 2000);
    }
  } else if (drag.mode === "rubber") {
    rubber.classList.add("hidden");
    if (drag.rect && (drag.rect.w > 3 || drag.rect.h > 3)) {
      const r = drag.rect;
      for (const n of nodes) {
        const h = nodeHeight(n);
        if (n.x + NODE_W >= r.x && n.x <= r.x + r.w && n.y + h >= r.y && n.y <= r.y + r.h) sel.add(n.id);
      }
      renderProps(); redraw();
    }
  }
  if (drag.mode === "move" && drag.moved) setDirty(true);
  drag = null;
});

// ---------- drag & drop from library ----------
canvas.addEventListener("dragover", (e) => e.preventDefault());
canvas.addEventListener("drop", (e) => {
  e.preventDefault();
  const type = e.dataTransfer.getData("text/type");
  if (type && typeDef(type)) { const loc = toLocal(e); addNode(type, loc.x - NODE_W / 2, loc.y - HEAD_H / 2); return; }
  const gi = e.dataTransfer.getData("text/group");
  if (gi !== "") {
    const g = loadUserLib().groups[Number(gi)];
    if (g) { const loc = toLocal(e); instantiateGroup(g, loc.x - NODE_W / 2, loc.y - HEAD_H / 2); }
  }
});

// ---------- context menu (add object) ----------
canvas.addEventListener("contextmenu", (e) => {
  if (e.target.closest(".link")) return;   // link has its own handler
  e.preventDefault();
  const loc = toLocal(e);
  ctxmenu.innerHTML = "";
  for (const g in LIB_GROUPS) {
    const types = META.types.filter(t => groupOf(t) === g);
    if (!types.length) continue;
    const h = document.createElement("div"); h.className = "mh"; h.textContent = LIB_GROUPS[g]; ctxmenu.appendChild(h);
    types.forEach(t => {
      const mi = document.createElement("div"); mi.className = "mi"; mi.textContent = t.name;
      mi.addEventListener("click", () => { addNode(t.name, loc.x, loc.y); hideMenu(); });
      ctxmenu.appendChild(mi);
    });
  }
  const stg = $("stage"), wrap = stg.getBoundingClientRect();
  ctxmenu.style.left = (e.clientX - wrap.left + stg.scrollLeft) + "px";
  ctxmenu.style.top = (e.clientY - wrap.top + stg.scrollTop) + "px";
  ctxmenu.classList.remove("hidden");
});
function hideMenu() { ctxmenu.classList.add("hidden"); }
document.addEventListener("pointerdown", (e) => { if (!ctxmenu.contains(e.target)) hideMenu(); });

// ---------- keyboard: delete / copy / paste ----------
document.addEventListener("keydown", (e) => {
  if (/^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement.tagName)) return;
  if (e.key === "Delete" || e.key === "Backspace") {
    e.preventDefault();
    if (selLink) { links = links.filter(x => x !== selLink); selLink = null; setDirty(true); redraw(); }
    else deleteSelected();
  }
  else if ((e.ctrlKey || e.metaKey) && e.key === "c") { copySel(); }
  else if ((e.ctrlKey || e.metaKey) && e.key === "v") { pasteClip(); }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "g") { e.preventDefault(); saveSelectionAsGroup(); }
});
function copySel() {
  if (!sel.size) return;
  const ns = nodes.filter(n => sel.has(n.id));
  const ls = links.filter(l => sel.has(l.src) && sel.has(l.dst));
  clipboard = JSON.parse(JSON.stringify({ nodes: ns, links: ls }));
  setStatus(ns.length + " copied", "");
}
// Clone a cluster (nodes + the links whose both ends are in the cluster) onto the
// sheet with fresh ids, unique names and remapped links. `place(srcNode)` returns
// the {x,y} for each new node. All-or-nothing on the limits: if the cluster won't
// fit, nothing is added. Shared by paste and by stamping a User Library group.
function stampCluster(srcNodes, srcLinks, place) {
  if (nodes.length + srcNodes.length > maxObjs()) {
    setStatus("would exceed the object limit (" + maxObjs() + ")", "err", 4000); return false;
  }
  if (links.length + srcLinks.length > maxLinks()) {
    setStatus("would exceed the link limit (" + maxLinks() + ")", "err", 4000); return false;
  }
  const idMap = {}; sel = new Set();
  for (const c of srcNodes) {
    const pos = place(c);
    const n = { id: nextId++, type: c.type, name: uniqueName(c.name), order: nodes.length,
                x: Math.round(pos.x), y: Math.round(pos.y), vals: JSON.parse(JSON.stringify(c.vals)) };
    idMap[c.id] = n.id; nodes.push(n); sel.add(n.id);
  }
  for (const l of srcLinks)
    if (idMap[l.src] && idMap[l.dst]) links.push({ src: idMap[l.src], srcSlot: l.srcSlot, dst: idMap[l.dst], dstSlot: l.dstSlot });
  setDirty(true); renderProps(); redraw();
  return true;
}
function pasteClip() {
  if (!clipboard) return;
  stampCluster(clipboard.nodes, clipboard.links, (n) => ({ x: n.x + 24, y: n.y + 24 }));
}

// ---------- program / clear / scan ----------
function serialize() {
  return {
    scan_ms: Number($("scanMs").value) || 50,
    objects: nodes.map((n, i) => ({ id: n.id, type: n.type, name: n.name, order: i, x: n.x, y: n.y, slots: n.vals })),
    links: links.map(l => ({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot })),
  };
}
$("btnProgram").addEventListener("click", async () => {
  setStatus("programming…", "");
  try {
    const r = await fetch("/api/program", { method: "POST", headers: { "Content-Type": "application/json" },
                                             body: JSON.stringify(serialize()) });
    const j = await r.json().catch(() => ({}));
    if (r.ok && j.ok) {
      setStatus("programmed ✓", "ok", 5000); setDirty(false);
      programmed = new Set(nodes.map(n => n.id));   // these objects are now in the engine
    }
    else setStatus("rejected: " + (j.error || r.status), "err");
  } catch (e) { setStatus("error: " + e.message, "err"); }
});
$("btnClear").addEventListener("click", () => {
  if (!nodes.length || confirm("Clear the wiresheet? (the device keeps running until you Program)")) {
    nodes = []; links = []; sel.clear(); nextId = 1; programmed = new Set(); setDirty(true); renderProps(); redraw(); setStatus("cleared", "");
  }
});
$("scanMs").addEventListener("change", () => {
  let v = Number($("scanMs").value); if (v < 10) v = 10; if (v > 60000) v = 60000; $("scanMs").value = v;
  setDirty(true);
});

// ---------- backup / restore ----------
function doBackup() {
  const data = serialize();
  if (window.DASH && window.DASH.serialize) data.dashboard = window.DASH.serialize();
  data.meta = { chip: (META && META.chip) || "?", version: (META && META.version) || "", savedAt: new Date().toISOString() };
  const blob = new Blob([JSON.stringify(data, null, 2)], { type: "application/json" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = "esp_engine_logic_" + Date.now() + ".json";
  a.click(); URL.revokeObjectURL(a.href);
  setStatus("backed up ✓", "ok", 3000);
}
function restoreFrom(text) {
  let p; try { p = JSON.parse(text); } catch (e) { setStatus("restore: invalid JSON", "err", 5000); return; }
  const adc = new Set(META.adcPins), dio = new Set(META.dioPins), issues = [];
  for (const o of (p.objects || [])) {
    if (!typeDef(o.type)) { issues.push((o.name || "?") + ": type '" + o.type + "' not on this " + META.chip); continue; }
    const sl = o.slots || {};
    if ("pin" in sl && sl.pin >= 0 && o.type !== "AnalogOutput") {  // AO pin is a DAC channel / inert, not a generic GPIO
      const ok = (o.type === "AnalogInput") ? adc.has(sl.pin) : dio.has(sl.pin);
      if (!ok) issues.push((o.name || "?") + ": GPIO" + sl.pin + " invalid on this " + META.chip);
    }
  }
  const src = (p.meta && p.meta.chip) || "?";
  const srcVer = (p.meta && p.meta.version) ? " v" + p.meta.version : "";
  let msg = "Restore this logic (saved from " + src + srcVer + ") onto this " +
    META.chip + " v" + (META.version || "?") + "?";
  if (issues.length) msg += "\n\nNot supported here:\n- " + issues.slice(0, 12).join("\n- ") +
    (issues.length > 12 ? "\n…and " + (issues.length - 12) + " more" : "") + "\n\nLoad anyway (fix before Program)?";
  if (!confirm(msg)) return;
  loadProgram(p, true);
  if (p.dashboard) ensureDashboard().then(() => { if (window.DASH && window.DASH.load) window.DASH.load(p.dashboard); });
  setStatus(issues.length ? ("restored, " + issues.length + " issue(s)") : "restored ✓", issues.length ? "err" : "ok", 5000);
}
$("btnBackup").addEventListener("click", doBackup);
$("btnRestore").addEventListener("click", () => $("restoreFile").click());
$("restoreFile").addEventListener("change", (e) => {
  const f = e.target.files[0]; if (!f) return;
  const rd = new FileReader(); rd.onload = () => restoreFrom(rd.result); rd.readAsText(f);
  e.target.value = "";
});
$("libImportFile").addEventListener("change", (e) => {
  const f = e.target.files[0]; if (!f) return;
  const rd = new FileReader(); rd.onload = () => importUserLib(rd.result); rd.readAsText(f);
  e.target.value = "";
});

// ---------- user library (reusable object/link groups) ----------
// A cross-controller, design-time asset owned by the browser (localStorage), not
// by any one device. Export/Import moves it between machines. No firmware state.
function loadUserLib() {
  try {
    const raw = localStorage.getItem("eng_userlib");
    if (raw) { const o = JSON.parse(raw); if (o && Array.isArray(o.groups)) return o; }
  } catch (e) {}
  return { version: 1, groups: [] };
}
function saveUserLib(lib) {
  try { localStorage.setItem("eng_userlib", JSON.stringify(lib)); return true; }
  catch (e) { setStatus("could not save library (storage full?)", "err", 4000); return false; }
}
// major.minor.patch compare, ignoring any -dev/-rc suffix. >0 => a is newer than b.
function cmpVer(a, b) {
  const parse = (s) => String(s || "0").split("-")[0].split(".").map(x => parseInt(x, 10) || 0);
  const A = parse(a), B = parse(b);
  for (let i = 0; i < 3; i++) { const d = (A[i] || 0) - (B[i] || 0); if (d) return d < 0 ? -1 : 1; }
  return 0;
}
// Capture the current selection as a group payload (nodes + internal links),
// same rule as copySelection: only links whose BOTH ends are selected.
function captureGroup() {
  const ns = nodes.filter(n => sel.has(n.id));
  const ls = links.filter(l => sel.has(l.src) && sel.has(l.dst));
  return JSON.parse(JSON.stringify({
    nodes: ns.map(n => ({ id: n.id, type: n.type, name: n.name, x: n.x, y: n.y, vals: n.vals })),
    links: ls.map(l => ({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot })),
  }));
}
function saveSelectionAsGroup() {
  if (!sel.size) { setStatus("select objects first", "err", 3000); return; }
  const name = (prompt("Group name:") || "").trim();
  if (!name) return;
  const lib = loadUserLib(), cap = captureGroup();
  const grp = { name, savedAt: new Date().toISOString(),
                chip: (META && META.chip) || "?", fwVersion: (META && META.version) || "",
                nodes: cap.nodes, links: cap.links };
  const i = lib.groups.findIndex(g => g.name === name);
  if (i >= 0) { if (!confirm("A group named \"" + name + "\" exists. Overwrite it?")) return; lib.groups[i] = grp; }
  else lib.groups.push(grp);
  if (saveUserLib(lib)) { renderUserLib(); setStatus("saved \"" + name + "\" (" + cap.nodes.length + " obj / " + cap.links.length + " links)", "ok", 3000); }
}
// Stamp a saved group onto the sheet at (originX, originY) = the group's top-left.
// Every check is done BEFORE anything is placed (no incomplete paste); relative
// positions are preserved by translating the whole cluster as a rigid unit.
function instantiateGroup(grp, originX, originY) {
  if (!grp || !grp.nodes || !grp.nodes.length) return;
  const links0 = Array.isArray(grp.links) ? grp.links : [];
  // 1. limit pre-check (whole group)
  const freeO = maxObjs() - nodes.length, freeL = maxLinks() - links.length;
  if (grp.nodes.length > freeO || links0.length > freeL) {
    setStatus("group needs " + grp.nodes.length + " obj / " + links0.length +
              " links — only " + freeO + " / " + freeL + " free", "err", 5000);
    return;
  }
  // 2. type pre-check — any unsupported type refuses the whole stamp
  const missing = [...new Set(grp.nodes.map(n => n.type).filter(t => !typeDef(t)))];
  if (missing.length) {
    setStatus("group not loaded — type(s) not on this " + META.chip + ": " + missing.join(", "), "err", 6000);
    return;
  }
  // 3. compatibility warnings -> one soft confirm (cancel = add nothing)
  const warns = [];
  if (cmpVer(grp.fwVersion, META.version) > 0)
    warns.push("saved on v" + grp.fwVersion + "; this controller runs v" + (META.version || "?") +
               " (older) — some objects/slots may behave differently.");
  if (grp.chip && META.chip && grp.chip !== META.chip) {
    const adc = new Set(META.adcPins), dio = new Set(META.dioPins);
    for (const o of grp.nodes) {
      const sl = o.vals || {};
      if ("pin" in sl && sl.pin >= 0 && o.type !== "AnalogOutput") {
        const ok = (o.type === "AnalogInput") ? adc.has(sl.pin) : dio.has(sl.pin);
        if (!ok) warns.push((o.name || "?") + ": GPIO" + sl.pin + " invalid on this " + META.chip + " — reassign before Program.");
      }
    }
  }
  if (warns.length && !confirm("Load group \"" + grp.name + "\" (from " + (grp.chip || "?") +
      " v" + (grp.fwVersion || "?") + ")?\n\n- " + warns.slice(0, 12).join("\n- ") +
      (warns.length > 12 ? "\n…and " + (warns.length - 12) + " more" : ""))) return;
  // 4. stamp with relative positions preserved (rigid translate to the drop point)
  let minX = Infinity, minY = Infinity;
  for (const n of grp.nodes) { if (n.x < minX) minX = n.x; if (n.y < minY) minY = n.y; }
  const ok = stampCluster(grp.nodes, links0, (n) => ({ x: originX + (n.x - minX), y: originY + (n.y - minY) }));
  if (ok) setStatus("placed \"" + grp.name + "\" (" + grp.nodes.length + " obj)", "ok", 3000);
}
function renameGroup(idx) {
  const lib = loadUserLib(), g = lib.groups[idx]; if (!g) return;
  const name = (prompt("Rename group:", g.name) || "").trim();
  if (!name || name === g.name) return;
  if (lib.groups.some((x, i) => i !== idx && x.name === name)) { setStatus("a group with that name exists", "err", 3000); return; }
  g.name = name; if (saveUserLib(lib)) renderUserLib();
}
function deleteGroup(idx) {
  const lib = loadUserLib(), g = lib.groups[idx]; if (!g) return;
  if (!confirm("Delete group \"" + g.name + "\"?")) return;
  lib.groups.splice(idx, 1); if (saveUserLib(lib)) { renderUserLib(); setStatus("deleted \"" + g.name + "\"", "", 2500); }
}
function exportUserLib() {
  const lib = loadUserLib();
  if (!lib.groups.length) { setStatus("library is empty", "err", 3000); return; }
  const blob = new Blob([JSON.stringify(lib, null, 2)], { type: "application/json" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = "user_library_" + Date.now() + ".json";
  a.click(); URL.revokeObjectURL(a.href);
  setStatus("library exported ✓", "ok", 3000);
}
function importUserLib(text) {
  let p; try { p = JSON.parse(text); } catch (e) { setStatus("import: invalid JSON", "err", 5000); return; }
  if (!p || !Array.isArray(p.groups)) { setStatus("import: not a library file", "err", 5000); return; }
  const lib = loadUserLib(); let added = 0;
  for (const g of p.groups) {
    if (!g || !g.name || !Array.isArray(g.nodes)) continue;
    let name = g.name;
    while (lib.groups.some(x => x.name === name)) name += "_2";
    lib.groups.push({ name, savedAt: g.savedAt || new Date().toISOString(),
                      chip: g.chip || "?", fwVersion: g.fwVersion || "",
                      nodes: g.nodes, links: Array.isArray(g.links) ? g.links : [] });
    added++;
  }
  if (saveUserLib(lib)) { renderUserLib(); setStatus("imported " + added + " group(s)", "ok", 3000); }
}
// "My Library" section appended to the object library (#library), below the types.
// icons for the My Library action bar (currentColor = follow theme)
const UL_ICONS = {
  save:     '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M19 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l5 5v11a2 2 0 0 1-2 2z"/><path d="M17 21v-8H7v8"/><path d="M7 3v5h8"/></svg>',
  download: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 3v12"/><path d="M7 10l5 5 5-5"/><path d="M4 21h16"/></svg>',
  upload:   '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 21V9"/><path d="M7 14l5-5 5 5"/><path d="M4 3h16"/></svg>',
};
function renderUserLib() {
  const host = $("libUser"); if (!host) return; host.textContent = "";
  const store = loadUserLib();
  const bar = document.createElement("div"); bar.className = "ulbar";
  const mkbtn = (aria, title, svg, fn) => {
    const b = document.createElement("button"); b.className = "iconbtn-sm"; b.title = title;
    b.setAttribute("aria-label", aria); b.innerHTML = svg;
    b.addEventListener("click", (e) => { e.stopPropagation(); fn(); });
    return b;
  };
  bar.appendChild(mkbtn("Save selection as group", "Save the selected objects + links as a reusable group (Ctrl+G)", UL_ICONS.save, saveSelectionAsGroup));
  bar.appendChild(mkbtn("Export library", "Download the whole library as a .json file", UL_ICONS.download, exportUserLib));
  bar.appendChild(mkbtn("Import library", "Merge a library .json file into this browser", UL_ICONS.upload, () => $("libImportFile").click()));
  const { sec, body } = makeSection("userlib", "My Library", bar, applyUserHeight);
  if (!store.groups.length) {
    const e = document.createElement("div"); e.className = "ulempty";
    e.textContent = "Select objects on the sheet, then Save.";
    body.appendChild(e);
  }
  store.groups.forEach((g, idx) => {
    const d = document.createElement("div"); d.className = "lib-item grp"; d.draggable = true;
    d.title = g.name + " — " + g.nodes.length + " obj / " + ((g.links && g.links.length) || 0) +
              " links\nsaved on " + (g.chip || "?") + " v" + (g.fwVersion || "?") +
              "\ndrag onto the sheet · double-click to rename";
    const nm = document.createElement("span"); nm.className = "glabel"; nm.textContent = g.name;
    const x = document.createElement("span"); x.className = "gdel"; x.textContent = "✕"; x.title = "Delete this group";
    d.appendChild(nm); d.appendChild(x);
    d.addEventListener("dragstart", (e) => e.dataTransfer.setData("text/group", String(idx)));
    d.addEventListener("dblclick", (e) => { if (e.target === x) return; renameGroup(idx); });
    x.addEventListener("click", (e) => { e.stopPropagation(); deleteGroup(idx); });
    body.appendChild(d);
  });
  host.appendChild(sec);
}

// ---------- load ----------
function loadProgram(p, markDirty) {
  nodes = []; links = [];
  $("scanMs").value = p.scan_ms || 50;
  for (const o of (p.objects || [])) {
    if (!typeDef(o.type)) continue;
    const n = { id: o.id, type: o.type, name: o.name || o.type, order: o.order || 0,
                x: o.x || 20, y: o.y || 20, vals: {} };
    typeDef(o.type).slots.forEach(s => { if (s.dir !== "out") {
      const v = o.slots ? o.slots[s.name] : undefined;
      n.vals[s.name] = (v !== undefined) ? v : (s.type === "bool" ? (s.def !== 0) : s.def);
    }});
    nodes.push(n);
  }
  for (const l of (p.links || [])) links.push({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot });
  nextId = nodes.reduce((m, n) => Math.max(m, n.id), 0) + 1;
  // Loaded from the device (markDirty falsy) => these objects are live in the
  // engine. A restore (markDirty true) is not applied until the user Programs.
  programmed = markDirty ? new Set() : new Set(nodes.map(n => n.id));
  sel.clear(); setDirty(!!markDirty); renderProps(); redraw();
}

// ---------- view switch (wiresheet <-> dashboard) ----------
// dashboard.js is loaded on demand (not from index.html) so it never competes
// with app.js / style.css / the first API calls for the device's handful of HTTP
// sockets at startup -- that race could reset its connection and leave the
// dashboard blank while the wiresheet (app.js) still worked. Loads once; a failed
// load is retried on the next open, and warmed in the background after startup.
let dashLoad = null;
function ensureDashboard() {
  if (window.DASH) return Promise.resolve(true);
  if (dashLoad) return dashLoad;
  dashLoad = new Promise((resolve) => {
    const s = document.createElement("script"); s.src = "/dashboard.js";
    s.onload  = () => resolve(!!window.DASH);
    s.onerror = () => { dashLoad = null; s.remove(); resolve(false); };   // allow a retry
    document.body.appendChild(s);
  });
  return dashLoad;
}
function setView(v) {
  if (v !== "wiresheet" && v !== "dashboard") return;
  currentView = v;
  const app = $("app"), dash = $("dashStage");
  if (app)  app.classList.toggle("hidden",  v !== "wiresheet");
  if (dash) dash.classList.toggle("hidden", v !== "dashboard");
  document.querySelectorAll("[data-only]").forEach(e =>
    e.classList.toggle("hidden", e.dataset.only !== v));
  document.querySelectorAll("#viewSwitch .seg").forEach(b =>
    b.classList.toggle("on", b.dataset.v === v));
  try { localStorage.setItem("eng_view", v); } catch (e) {}
  if (v === "dashboard") ensureDashboard().then((ok) => {
    if (ok && window.DASH) window.DASH.activate();
    else { const e = $("dashEmpty"); if (e) { e.classList.remove("hidden"); e.textContent = "Couldn't load the dashboard — check the connection and open it again."; } }
  });
  // redraw the canvas and refresh the property panel so any slot a dashboard
  // widget changed while we were away shows its current value on return.
  if (v === "wiresheet") { redraw(); renderProps(); }
  applyMinimap();                         // hide on dashboard, restore on wiresheet
}
function initViewSwitch() {
  document.querySelectorAll("#viewSwitch .seg").forEach(b =>
    b.addEventListener("click", () => setView(b.dataset.v)));
  let last = "wiresheet";
  try { last = localStorage.getItem("eng_view") || "wiresheet"; } catch (e) {}
  setView(last);
}

// ---------- bridge consumed by the dashboard (dashboard.js) ----------
window.ENG = {
  meta:        () => META,
  ready:       () => !!META,
  types:       () => (META ? META.types : []),
  typeDef:     (t) => (META ? META.types.find(x => x.name === t) : null),
  slotDef:     (t, s) => { const td = META && META.types.find(x => x.name === t);
                           return td ? td.slots.find(x => x.name === s) : null; },
  nodes:       () => nodes.map(n => ({ id: n.id, name: n.name, type: n.type })),
  nodeById:    (id) => nodeById(id),
  isProgrammed:(id) => programmed.has(id),
  slotWrite:   (id, slot, value) => { syncVal(id, slot, value); liveSet(id, slot, value); },
  onLive:      (cb) => liveSubs.add(cb),
  offLive:     (cb) => liveSubs.delete(cb),
  onReady:     (cb) => { if (META) { try { cb(); } catch (e) {} } else readySubs.add(cb); },
  setView:     (v) => setView(v),
  getView:     () => currentView,
};

async function fetchJSON(url, tries) {
  for (let i = 0; i < tries; i++) {
    try { const r = await fetch(url); if (r.ok) return await r.json(); } catch (e) {}
    await new Promise(r => setTimeout(r, 600));
  }
  return null;
}
async function finishInit() {
  const ver = $("ver"); if (ver) ver.textContent = META.version ? "v" + META.version : "";
  renderLibrary();
  initLibSplit();
  initMinimap();
  const p = await fetchJSON("/api/program", 3);
  if (p) loadProgram(p); else redraw();
  openLive();
  for (const cb of readySubs) { try { cb(); } catch (e) {} }
  readySubs.clear();
  initViewSwitch();
  setTimeout(ensureDashboard, 1500);      // warm dashboard.js once the load burst is over
}
async function init() {
  // Meta drives the whole UI; a transient failure (e.g. a fetch that races a
  // Program apply) must not leave a blank page -- retry, then keep healing.
  META = await fetchJSON("/api/meta", 6);
  if (META) { finishInit(); return; }
  setStatus("cannot reach device API — retrying…", "err");
  const t = setInterval(async () => {
    META = await fetchJSON("/api/meta", 1);
    if (META) { clearInterval(t); setStatus("", ""); finishInit(); }
  }, 2000);
}

// ---------- live monitor (WebSocket) ----------
function openLive() {
  let ws, wd;
  // Watchdog: live frames arrive ~every 250 ms. If none arrives for 4 s the
  // link has stalled (a half-dead TCP socket won't fire onclose for a long
  // time), so force-close and let onclose reconnect -- bounds any freeze to
  // a few seconds instead of a full TCP timeout.
  const kick = () => { clearTimeout(wd); wd = setTimeout(() => { try { ws.close(); } catch (e) {} }, 4000); };
  try { ws = new WebSocket("ws://" + location.host + "/ws"); }
  catch (e) { setTimeout(openLive, 3000); return; }
  ws.onopen = kick;
  ws.onmessage = (ev) => { kick(); try { applyLive(JSON.parse(ev.data)); } catch (e) {} };
  ws.onerror = () => { try { ws.close(); } catch (e) {} };
  ws.onclose = () => { clearTimeout(wd); setTimeout(openLive, 2000); };   // auto-reconnect
}

window.addEventListener("resize", redraw);   // re-fit the canvas to the viewport

init();
