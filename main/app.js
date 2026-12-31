// ESP_Engine wiresheet — dependency-free SVG editor.
"use strict";

// ---------- v1.7 auth: shared bearer token on same-origin writes ----------
// Once a token is provisioned on the device (serial `auth set`, or the batch
// flasher), state-changing requests need "Authorization: Bearer <token>". We attach
// it to SAME-ORIGIN requests only — never to cross-origin peer reads, where a
// non-safelisted header would force a CORS preflight the device can't answer.
// Reads stay open, so the UI still loads without a token; a write that gets 401
// opens the login box.
let authToken = "";
let authState = "open";                  // "open" | "needs" | "locked" — drives the lock icon
try { authToken = localStorage.getItem("eng_token") || ""; } catch (e) {}
function setAuthToken(t) {
  authToken = (t || "").trim();
  try { authToken ? localStorage.setItem("eng_token", authToken)
                  : localStorage.removeItem("eng_token"); } catch (e) {}
  verifyAuth();                          // re-check against the device and refresh the lock icon
}
const ORIG_FETCH = window.fetch.bind(window);   // unwrapped fetch (never auto-adds the token)
(function wrapFetchForAuth() {
  window.fetch = function (input, init) {
    const url = (typeof input === "string") ? input : (input && input.url) || "";
    const sameOrigin = url.charAt(0) === "/" || url.indexOf(location.origin + "/") === 0;
    if (sameOrigin && authToken) {
      init = init || {};
      const h = new Headers(init.headers || (typeof input !== "string" && input.headers) || undefined);
      if (!h.has("Authorization")) h.set("Authorization", "Bearer " + authToken);
      init.headers = h;
    }
    return ORIG_FETCH(input, init).then((res) => {
      if (res && res.status === 401 && sameOrigin) { authState = "needs"; updateAuthIcon(); promptForToken(); }
      return res;
    });
  };
})();
function promptForToken() {
  if (document.getElementById("authbox")) return;
  const ov = document.createElement("div");
  ov.id = "authbox";
  ov.setAttribute("style",
    "position:fixed;inset:0;background:rgba(0,0,0,.55);display:flex;align-items:center;" +
    "justify-content:center;z-index:99999");
  ov.innerHTML =
    '<div style="background:var(--panel);color:var(--ink);padding:18px 20px;border-radius:10px;' +
    'min-width:300px;font:calc(14px*var(--fs)) system-ui,sans-serif;box-shadow:0 8px 40px rgba(0,0,0,.5)">' +
    '<div style="font-weight:600;margin-bottom:6px">Device access token</div>' +
    '<div style="font-size:calc(12px*var(--fs));opacity:.75;margin-bottom:12px">This unit requires its token ' +
    'for changes. Reads stay visible without it.</div>' +
    '<input id="authtok" type="password" autocomplete="off" placeholder="paste token" ' +
    'style="width:100%;box-sizing:border-box;padding:7px 8px;border-radius:6px;border:1px solid var(--line);' +
    'background:var(--bg);color:var(--ink);margin-bottom:12px">' +
    '<div style="display:flex;justify-content:flex-end;gap:8px">' +
    '<button id="authclear" style="padding:6px 10px">Clear</button>' +
    '<button id="authcancel" style="padding:6px 10px">Cancel</button>' +
    '<button id="authsave" style="padding:6px 12px;background:var(--accent2);color:#fff;border:none;' +
    'border-radius:6px">Save</button></div></div>';
  document.body.appendChild(ov);
  const inp = ov.querySelector("#authtok");
  inp.value = authToken || "";
  inp.focus();
  const close = () => ov.remove();
  const save = () => { setAuthToken(inp.value); close(); };
  ov.querySelector("#authsave").onclick = save;
  ov.querySelector("#authcancel").onclick = close;
  ov.querySelector("#authclear").onclick = () => { setAuthToken(""); inp.value = ""; };
  inp.addEventListener("keydown", (e) => {
    if (e.key === "Enter") save();
    if (e.key === "Escape") close();
  });
  ov.addEventListener("click", (e) => { if (e.target === ov) close(); });
}

// ---- lock-icon state: reflect the DEVICE's auth posture, verified live --------
// open   = device has no token (writes open)            -> open padlock (neutral)
// needs  = device requires a token we don't hold/valid  -> open padlock (amber)
// locked = device requires a token and ours is valid    -> closed padlock (green)
// The token is never exposed, so we PROBE: an unauthenticated POST /api/slot with a
// junk body is rejected by the auth gate with 401 BEFORE the body is parsed when a
// token is set; when open it just 400s (bad body, no state change).
function authIconSvg(open) {
  // closed = symmetric shackle sitting on the body; open = shackle swung up and
  // detached on the right (clearly "ajar") so the two states read very differently.
  const shackle = open ? "M8 11V8a4 4 0 0 1 7.6-1.8" : "M8 11V7a4 4 0 0 1 8 0v4";
  return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" ' +
         'stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' +
         '<rect x="4" y="11" width="16" height="10" rx="2"/><path d="' + shackle + '"/></svg>';
}
function updateAuthIcon() {
  const b = document.getElementById("btnAuth");
  if (!b) return;
  b.onclick = promptForToken;
  let open, color, title;
  if (authState === "locked")     { open = false; color = "var(--good)"; title = "Device token set — you’re authorized (click to change)"; }
  else if (authState === "needs") { open = true;  color = "var(--out)"; title = "Token required for changes — click to enter"; }
  else                            { open = true;  color = "";        title = "No device token (open) — click to set one"; }
  // nosemgrep: insecure-innerhtml -- Our own drawing.
  b.innerHTML = authIconSvg(open);
  b.style.color = color;
  b.title = title;
}
// Return the HTTP status of a junk write (0 on network error). Uses ORIG_FETCH so the
// wrapper never auto-adds the token and never pops the login box for a probe.
async function authProbe(withToken) {
  try {
    const headers = { "Content-Type": "application/json" };
    if (withToken && authToken) headers["Authorization"] = "Bearer " + authToken;
    const r = await ORIG_FETCH("/api/slot", { method: "POST", headers: headers, body: "{}" });
    return r.status;
  } catch (e) { return 0; }
}
let authVerifyBusy = false;
async function verifyAuth() {
  if (authVerifyBusy) return;
  authVerifyBusy = true;
  try {
    const bare = await authProbe(false);
    if (bare !== 401) authState = "open";                 // not enforcing (open) or unreachable
    else if (!authToken) authState = "needs";             // enforced, but we hold no token
    else authState = (await authProbe(true)) === 401 ? "needs" : "locked";
  } finally {
    authVerifyBusy = false;
    updateAuthIcon();
  }
}
if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", verifyAuth, { once: true });
else verifyAuth();

const SVGNS = "http://www.w3.org/2000/svg";
// Text size. The sheet is drawn larger or smaller as a whole, in its own coordinates, so
// objects keep their saved positions; stage scroll distances are sheet units times zoom().
const zoom = () => Number(document.documentElement.style.getPropertyValue("--fs")) || 1;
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
let marks = new Map();          // node id -> "ai-new" | "ai-chg": what the last AI change touched
// Wiresheet edits apply LIVE to the running engine (POST /api/edit) between scan
// cycles -- there is no Program button. The device is the source of truth; on a
// rejected edit we revert the optimistic local change and re-sync from /api/program.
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

// ---------- scripts ----------
// Every script of the program is an object type of its own, "Script:<name>", with the slots
// its text declares. The device compiles it, so the slots come from there (/api/scripts).
let scripts = new Map();        // name -> text
const typeLabel = (type) => type.startsWith("Script:") ? type.slice(7) : type;
const isScript = (type) => type.startsWith("Script:");
async function syncScripts(p) {
  const list = p.scripts || [];
  if (!list.length && !scripts.size) return;
  const slots = list.length ? await fetchJSON("/api/scripts", 3) : [];
  if (!slots) return;
  scripts = new Map(list.map(s => [s.name, s.src]));
  META.types = META.types.filter(t => !isScript(t.name)).concat(slots.map(s => ({ name: "Script:" + s.name, category: "control", slots: s.slots })));
  renderLibrary();
  if (window.IDE) window.IDE.changed();
}
async function postScript(body) {
  try {
    const r = await fetch("/api/script", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    const j = await r.json().catch(() => ({}));
    return r.ok && j.ok ? j : { ...j, ok: false, error: j.error || ("HTTP " + r.status) };
  } catch (e) { return { ok: false, error: e.message }; }
}
// Changes a script on the device: every object that uses it restarts with the new text, and
// wires stay where the slot still exists. Undo puts the old text and wires back.
async function saveScript(name, src, rename) {
  const before = await fetchJSON("/api/program", 3);
  if (!before) return { ok: false, error: "cannot reach the controller" };
  const r = await postScript({ name, src, ...(rename && rename !== name ? { rename } : {}) });
  if (!r.ok) return r;
  const after = await fetchJSON("/api/program", 3);
  if (!after) return { ok: true, dropped: r.dropped };
  const keep = [...sel];
  await syncScripts(after); loadProgram(after);
  sel = new Set(keep.filter(id => nodeById(id))); renderProps(); redraw();
  if ((before.scripts || []).some(s => s.name === name && s.src === src) && (!rename || rename === name)) return { ok: true, dropped: 0 };
  if ((before.scripts || []).some(s => s.name === name) && (!rename || rename === name)) {
    wsUndo.push({ from: before, to: after }); if (wsUndo.length > WS_UNDO_MAX) wsUndo.shift();
    wsRedo = [];
  } else if (rename && rename !== name) wsUndo = wsRedo = [];              // older steps know it by its old name
  refreshUndoBtns();
  return { ok: true, dropped: r.dropped };
}
const freeScriptName = (base) => { let n = base, i = 2; while (scripts.has(n)) n = base.slice(0, 20) + "_" + i++; return n; };
const NEW_SCRIPT = `// Inputs, outputs and settings of this object
input  bool  Request "Call for the fan";
input  float RoomTemp = 22 "Room temperature";
output bool  Fan;
config float Limit = 25 "Fan runs above this temperature";

float seconds;             // kept between loops

// Runs once, when the script starts
start() {
  seconds = 0;
}

// Runs once every scan
loop() {
  Fan = Request && RoomTemp > Limit;
  if (Fan) {
    seconds = seconds + dt;    // dt = seconds since the last loop
  } else {
    seconds = 0;
  }
}
`;
async function newScript(x, y, ask) {
  if (nodes.length >= maxObjs()) { setStatus("object limit reached (" + maxObjs() + ")", "err", 4000); return; }
  const name = freeScriptName("Script1".replace(/1$/, String(scripts.size + 1)));
  const r = await saveScript(name, NEW_SCRIPT);
  if (!r.ok) { setStatus("new script: " + r.error, "err", 5000); return; }
  const n = addNode("Script:" + name, x, y);
  if (n) openScript(name, n.id, ask);
}
const newScriptHere = (ask) => {
  const s = canvas.parentElement, k = zoom(), x = s.scrollLeft / k + 60; let y = s.scrollTop / k + 60, o;
  while ((o = nodes.find(n => Math.abs(n.x - x) < NODE_W && n.y < y + 100 && y < n.y + nodeHeight(n) + 10))) y = o.y + nodeHeight(o) + 20;   // below what is there
  return newScript(x, y, ask);
};
async function deleteScript(name) {
  const used = nodes.filter(n => n.type === "Script:" + name).length;
  if (used) { setStatus(used + (used === 1 ? " object uses " : " objects use ") + name + "; delete " + (used === 1 ? "it" : "them") + " first", "err", 5000); return; }
  if (!confirm('Delete the script "' + name + '"?')) return;
  const r = await postScript({ name, delete: true });
  if (!r.ok) { setStatus("delete failed: " + r.error, "err", 5000); return; }
  if (window.IDE) window.IDE.gone(name);
  await resyncFromDevice();
}
// A saved group brings its scripts along. Returns type -> type to use here, or null.
async function bringScripts(texts) {
  const map = new Map(); let added = false;
  for (const name in texts || {}) {
    const same = scripts.get(name) === texts[name], as = same ? name : freeScriptName(name);
    if (!same) {
      const r = await postScript({ name: as, src: texts[name] });
      if (!r.ok) { setStatus("script " + name + ": " + r.error, "err", 6000); return null; }
      added = true;
    }
    map.set("Script:" + name, "Script:" + as);
    scripts.set(as, texts[name]);
  }
  if (added) { const p = await fetchJSON("/api/program", 3); if (p) await syncScripts(p); }
  return map;
}
let ideLoad = null;
// ask: a request for the AI tab of the script editor
function openScript(name, id, ask) {
  const go = () => { window.IDE.open(name, id, !ask); if (ask) window.IDE.ask(ask); };
  if (window.IDE) { go(); return; }
  if (ideLoad) return;
  ideLoad = document.createElement("script");
  ideLoad.src = "/ide.js";
  ideLoad.onload = () => { if (window.IDE) go(); };
  ideLoad.onerror = () => { ideLoad.remove(); ideLoad = null; setStatus("could not load the script editor; try again", "err", 4000); };
  document.body.appendChild(ideLoad);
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
// Transient DOM handles for incremental repaint during a drag. A WeakMap keyed by the
// model object, so JSON.stringify of nodes/links (save/clipboard/export) never sees
// them and stale entries are GC'd when a node/link is removed.
const nodeEls = new WeakMap();   // node obj -> its <g>
const linkEls = new WeakMap();   // link obj -> { path, hit }
function redraw() { if (!raf) raf = requestAnimationFrame(() => { raf = 0; draw(); }); }

function mk(tag, attrs, parent) {
  const e = document.createElementNS(SVGNS, tag);
  for (const k in attrs) e.setAttribute(k, attrs[k]);
  if (parent) parent.appendChild(e);
  return e;
}

// ---------- link routing (route.js) ----------
// Every link goes around the objects. Routes are kept until an object or link changes, so
// a redraw for a selection or a live value costs nothing. While objects are dragged the
// routes follow live as long as that is quick; on a big sheet the moving links are plain
// curves until the drop.
const LIVE_ROUTE_MS = 12;
let routeSig = "", routes = new Map(), routeMs = 0;       // link object -> SVG path data
function updateRoutes() {
  const boxes = nodes.map(n => ({ x: n.x, y: n.y, w: NODE_W, h: nodeHeight(n) })), list = [];
  let sig = boxes.map(b => b.x + "," + b.y + "," + b.h).join(";");
  for (const l of links) {
    const a = nodeById(l.src), b = nodeById(l.dst);
    if (!a || !b) continue;
    const p1 = portPos(a, l.srcSlot), p2 = portPos(b, l.dstSlot);
    const net = l.src + "." + l.srcSlot, key = net + ">" + l.dst + "." + l.dstSlot;
    list.push({ key, link: l, net, x1: p1.x, y1: p1.y, x2: p2.x, y2: p2.y });
    sig += "|" + key;
  }
  if (sig === routeSig && list.every(e => routes.has(e.link))) return;
  const t0 = performance.now(), found = ROUTE.routeAll(boxes, list);
  routes = new Map(list.map(e => [e.link, found.has(e.key) ? ROUTE.path(found.get(e.key)) : ROUTE.curve(e.x1, e.y1, e.x2, e.y2)]));
  routeSig = sig;
  routeMs = performance.now() - t0;
}

function draw() {
  updateRoutes();
  // links: a visible thin path + a wide transparent hit-path (easy to click)
  layerLinks.textContent = "";
  for (const l of links) {
    const a = nodeById(l.src), b = nodeById(l.dst);
    if (!a || !b) continue;
    const d = routes.get(l);
    const g = mk("g", {}, layerLinks);
    const pth = mk("path", { class: "link " + slotDef(a.type, l.srcSlot).type + (l === selLink ? " sel" : ""), d }, g);
    const hit = mk("path", { class: "link-hit", d }, g);
    linkEls.set(l, { path: pth, hit, d });
    const del = () => commitDelLink(l);
    hit.addEventListener("pointerdown", (e) => { e.stopPropagation(); selLink = l; selectOnly(null); redraw(); });
    hit.addEventListener("contextmenu", (e) => { e.preventDefault(); e.stopPropagation(); del(); });
    hit.addEventListener("dblclick", (e) => { e.stopPropagation(); del(); });
  }
  // nodes
  layerNodes.textContent = "";
  for (const n of nodes) {
    const t = typeDef(n.type), h = nodeHeight(n);
    const g = mk("g", { class: "node cat-" + t.category + (sel.has(n.id) ? " sel" : "") + (marks.has(n.id) ? " " + marks.get(n.id) : "") + (isScript(n.type) && n.vals.fault ? " fault" : "") + (isTodo(n) ? " todo" : ""),
                        transform: `translate(${n.x},${n.y})` }, layerNodes);
    g.dataset.id = n.id;
    nodeEls.set(n, g);
    mk("rect", { class: "body", x: 0, y: 0, width: NODE_W, height: h, rx: 8 }, g);
    mk("rect", { class: "head", x: 0, y: 0, width: NODE_W, height: HEAD_H, rx: 8 }, g);
    const title = mk("text", { class: "title", x: 8, y: 16 }, g);
    title.textContent = (isTodo(n) ? "\u26a0 " : "") + n.name;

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
  const k = zoom();
  let w = stage.clientWidth / k, h = stage.clientHeight / k;
  for (const n of nodes) { w = Math.max(w, n.x + NODE_W + 120); h = Math.max(h, n.y + nodeHeight(n) + 120); }
  canvas.setAttribute("width", w * k); canvas.setAttribute("height", h * k);
  canvas.setAttribute("viewBox", "0 0 " + w + " " + h);
  const bg = $("bg"); if (bg) { bg.setAttribute("width", w); bg.setAttribute("height", h); }
  updateCounts();
  renderMinimap();
}

// Incremental repaint used DURING a node drag: reposition only the dragged nodes'
// groups and re-path only the links touching them, instead of tearing down and
// rebuilding the whole SVG scene (every node + link + the minimap) each frame -- on a
// large sheet, thousands fewer DOM ops per frame. Falls back to a full redraw() if a
// handle is missing (a node/link added since the last full draw). The minimap's node
// rects refresh at drag end (pointerup calls draw()); the cheap viewport-rect move
// keeps it roughly live meanwhile.
function moveRepaint(moving) {
  for (const n of nodes) {
    if (!moving.has(n.id)) continue;
    const g = nodeEls.get(n);
    if (!g) { redraw(); return; }
    g.setAttribute("transform", `translate(${n.x},${n.y})`);
  }
  const live = routeMs < LIVE_ROUTE_MS;
  if (live) updateRoutes();
  for (const l of links) {
    if (!live && !moving.has(l.src) && !moving.has(l.dst)) continue;
    const le = linkEls.get(l), a = nodeById(l.src), b = nodeById(l.dst);
    if (!le || !a || !b) { redraw(); return; }
    const p1 = portPos(a, l.srcSlot), p2 = portPos(b, l.dstSlot);
    const d = live ? routes.get(l) : ROUTE.curve(p1.x, p1.y, p2.x, p2.y);
    if (le.d === d) continue;
    le.d = d;
    le.path.setAttribute("d", d);
    le.hit.setAttribute("d", d);
  }
  updateMinimapView();
}

// live value overlay (phase 3 feeds this)
function applyLive(list) {
  for (const it of list) {
    if (it.id === -1 && it.slot === "scan_us") { updateScanTime(it.v); continue; }
    const n = nodeById(it.id); if (!n) continue;   // skips scan/peer-mirror ids (-1/-2)
    const sd = slotDef(n.type, it.slot); if (!sd) continue;
    // Mirror the live value into the local model BEFORE painting the DOM, so a
    // redraw() during a drag repaints the latest live value instead of the stale
    // program-load seed. Without this, every drag frame rebuilds nodes from the
    // seed values (prio->0, outputs->default) and only the next ~4 Hz /ws frame
    // corrects them -- the "other objects' values change while moving" flicker.
    n.vals[sd.name] = (sd.type === "bool") ? !!it.v : it.v;
    const el = layerNodes.querySelector(`text[data-live="${it.id}/${it.slot}"]`);
    if (el) el.textContent = el.dataset.name + "=" + fmt(it.v, sd.type);
    if (it.slot === "fault" && isScript(n.type) && nodeEls.get(n)) nodeEls.get(n).classList.toggle("fault", !!it.v);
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
  svg.setAttribute("viewBox", canvas.getAttribute("viewBox") || "0 0 1 1");
  svg.textContent = "";
  for (const l of links) {
    const a = nodeById(l.src), b = nodeById(l.dst); if (!a || !b) continue;
    const p1 = portPos(a, l.srcSlot), p2 = portPos(b, l.dstSlot);
    mk("line", { class: "mm-link", x1: p1.x, y1: p1.y, x2: p2.x, y2: p2.y }, svg);
  }
  for (const n of nodes)
    mk("rect", { class: "mm-node cat-" + groupOf(typeDef(n.type)), x: n.x, y: n.y, width: NODE_W, height: nodeHeight(n), rx: 6 }, svg);
  mk("rect", { class: "mm-view" }, svg);
  updateMinimapView();
}
// cheap per-scroll updates: move the viewport rect and re-pin the panel
function updateMinimapView() {
  const box = $("minimap"); if (!box || box.classList.contains("hidden")) return;
  const r = $("mmsvg") && $("mmsvg").querySelector(".mm-view");
  if (r) { const s = canvas.parentElement, k = zoom();
    r.setAttribute("x", s.scrollLeft / k); r.setAttribute("y", s.scrollTop / k);
    r.setAttribute("width", s.clientWidth / k); r.setAttribute("height", s.clientHeight / k); }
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
      stage.scrollLeft = loc.x * zoom() - stage.clientWidth / 2;
      stage.scrollTop  = loc.y * zoom() - stage.clientHeight / 2;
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
const LIB_GROUPS = { script: "Scripts", input: "Inputs", control: "Control", output: "Outputs", bacnet: "BACnet" };
const groupOf = (t) => t.name.indexOf("BACnet") === 0 ? "bacnet" : isScript(t.name) ? "script" : t.category;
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
    if (!types.length && g !== "script") continue;
    const { sec, body } = makeSection("type_" + g, LIB_GROUPS[g]);
    if (g === "script") { renderScriptItems(body, types); host.appendChild(sec); continue; }
    types.forEach(t => {
      const d = document.createElement("div");
      d.className = "lib-item cat-" + g; d.draggable = true;
      d.innerHTML = `<span class="dot"></span>`; d.append(t.name);
      d.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/type", t.name); e.dataTransfer.effectAllowed = "copy"; });
      body.appendChild(d);
    });
    host.appendChild(sec);
  }
  renderUserLib();
}
function renderScriptItems(body, types) {
  const item = (label, type, title) => {
    const d = document.createElement("div"); d.className = "lib-item cat-script"; d.draggable = true; d.title = title;
    d.appendChild(Object.assign(document.createElement("span"), { className: "dot" }));
    d.appendChild(Object.assign(document.createElement("span"), { className: "glabel", textContent: label }));
    d.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/type", type); e.dataTransfer.effectAllowed = "copy"; });
    body.appendChild(d); return d;
  };
  const add = item("+ New script", "new-script", "Drag onto the sheet or click: an object you write yourself");
  add.addEventListener("click", () => newScriptHere());
  for (const t of types) {
    const name = typeLabel(t.name), d = item(name, t.name, "Drag onto the sheet to use it again; double-click to edit");
    const x = Object.assign(document.createElement("span"), { className: "gdel", textContent: "✕", title: "Delete this script" });
    d.appendChild(x);
    d.addEventListener("dblclick", (e) => { if (e.target !== x) openScript(name); });
    x.addEventListener("click", (e) => { e.stopPropagation(); deleteScript(name); });
  }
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
  pushUndo();
  const t = typeDef(type);
  const n = { id: nextId++, type, name: uniqueName(typeLabel(type)), order: nodes.length,
              x: Math.round(x), y: Math.round(y), vals: {}, expr: "" };
  t.slots.forEach(s => { if (s.dir !== "out") n.vals[s.name] = (s.type === "bool") ? (s.def !== 0) : s.def; });
  nodes.push(n);
  selectOnly(n.id); redraw(); commitAddObj(n); return n;   // apply live; reverts on reject
}
function deleteSelected() {
  if (!sel.size) return;
  pushUndo();
  const ids = [...sel];
  nodes = nodes.filter(n => !sel.has(n.id));
  links = links.filter(l => !sel.has(l.src) && !sel.has(l.dst));   // device drops these too
  sel.clear(); renderProps(); redraw(); ideFollows();
  (async () => {
    for (const id of ids) {
      const r = await apiEdit({ op: "delObj", id });
      if (!r.ok) { setStatus("delete failed: " + r.error, "err", 5000); await resyncFromDevice(); return; }
    }
    setStatus("deleted ✓", "ok", 1500);
  })();
}
function addLink(src, srcSlot, dst, dstSlot) {
  const a = nodeById(src), b = nodeById(dst); if (!a || !b) return "missing node";
  const sdS = slotDef(a.type, srcSlot), sdD = slotDef(b.type, dstSlot);
  if (sdS.dir !== "out") return "source must be an output";
  if (sdD.dir !== "in")  return "target must be an input";
  if (sdS.type !== sdD.type) return "type mismatch (" + sdS.type + " → " + sdD.type + ")";
  if (inLinked(dst, dstSlot)) return "input already linked";
  if (links.length >= maxLinks()) return "link limit reached (" + maxLinks() + ")";
  const l = { src, srcSlot, dst, dstSlot };
  pushUndo();
  links.push(l); redraw(); commitAddLink(l); return null;   // apply live; reverts on reject
}

// ---------- selection ----------
function selectOnly(id) { sel = new Set(id != null ? [id] : []); renderProps(); redraw(); ideFollows(); }
// The script editor goes with what a person selects; during a drag it waits for the end.
function ideFollows() { setTimeout(() => { if (window.IDE && !drag) window.IDE.follow([...sel]); }); }
function setStatus(msg, cls, autoMs) {
  statusEl.textContent = msg || "";
  statusEl.className = "status " + (cls || "");
  if (statusTimer) { clearTimeout(statusTimer); statusTimer = 0; }
  if (msg && autoMs) statusTimer = setTimeout(() => {
    statusEl.textContent = ""; statusEl.className = "status"; statusTimer = 0;
  }, autoMs);
}

// ---------- live structural edits (POST /api/edit, applied between scans) ----------
const objForDevice = (n, order) => ({ id: n.id, type: n.type, name: n.name,
  order: order != null ? order : n.order, x: n.x, y: n.y, slots: n.vals,
  ...(n.expr ? { expr: n.expr } : {}) });
async function apiEdit(body) {
  try {
    const r = await fetch("/api/edit", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    const j = await r.json().catch(() => ({}));
    return (r.ok && j.ok) ? { ok: true } : { ok: false, error: j.error || ("HTTP " + r.status) };
  } catch (e) { return { ok: false, error: e.message }; }
}
// On a rejected edit, pull the authoritative program back so the sheet never drifts
// from what's actually running on the device.
async function resyncFromDevice() {
  const p = await fetchJSON("/api/program", 3);
  if (p) { await syncScripts(p); loadProgram(p); }
}
async function commitAddObj(n) {
  const r = await apiEdit({ op: "addObj", obj: objForDevice(n) });
  if (r.ok) { setStatus("added " + n.name + " ✓", "ok", 1500); return; }
  setStatus("add rejected: " + r.error, "err", 5000);
  nodes = nodes.filter(x => x !== n); sel.delete(n.id); renderProps(); redraw();   // revert
}
async function commitAddLink(l) {
  const r = await apiEdit({ op: "addLink", link: { src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot } });
  if (r.ok) { setStatus("linked ✓", "ok", 1500); return; }
  setStatus("link rejected: " + r.error, "err", 5000);
  links = links.filter(x => x !== l); redraw();   // revert
}
async function commitDelLink(l) {
  pushUndo();
  links = links.filter(x => x !== l); if (selLink === l) selLink = null; redraw();
  const r = await apiEdit({ op: "delLink", link: { dst: l.dst, dstSlot: l.dstSlot } });
  if (!r.ok) { setStatus("unlink failed: " + r.error, "err", 5000); await resyncFromDevice(); }
}

// live-edit a slot on the device (every object is live now, so always send)
function liveSet(id, slot, value) {
  fetch("/api/slot", { method: "POST", headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ id, slot, value }) })
    .then(r => r.json())
    .then(j => setStatus(j.ok ? ("set " + slot + " ✓") : ("set failed: " + (j.error || "")), j.ok ? "ok" : "err", j.ok ? 2000 : 4000))
    .catch(() => setStatus("set failed", "err", 4000));
}

// live-edit a Formula object's expression on the device (no reprogram). Returns the
// device's {ok, error} so the property panel can show a validity badge + the column.
async function liveSetExpr(id, expr) {
  try {
    const r = await fetch("/api/expr", { method: "POST", headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ id, expr }) });
    return await r.json();
  } catch (e) { return { ok: false, error: "network" }; }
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
  const todo = nodes.filter(isTodo);
  $("btnTodo").hidden = !todo.length;
  $("btnTodo").onclick = () => { selLink = null; selectOnly(todo[0].id); renderProps(); };
}

// ---------- property panel ----------
// BACnet engineering Units (ASHRAE 135 clause 21 EngineeringUnits) offered on the
// AnalogInput/AnalogOutput/BACnetAV "units" slot. Grouped by domain for the dropdown
// (HVAC / chillers / BMS, metric + imperial); the stored slot value is the numeric
// enum. Both the metric (SI) and imperial (IP) member of each pair is listed so a site
// can label points in whichever system it runs in.
const BACNET_UNITS = [
  ["Dimensionless / control", [[95,"No units"],[98,"Percent %"],[96,"ppm"],[97,"ppb"],[15,"Power factor"],[99,"%/s"]]],
  ["Temperature", [[62,"°C"],[64,"°F"],[63,"K"],[91,"°C/hr"],[93,"°F/hr"]]],
  ["Humidity / enthalpy", [[29,"%RH"],[28,"g-water/kg-dry-air"],[149,"kJ/kg-dry-air"],[23,"J/kg-dry-air"],[24,"BTU/lb-dry-air"]]],
  ["Pressure", [[53,"Pa"],[54,"kPa"],[55,"bar"],[56,"psi"],[58,"in. w.c."],[57,"cm-water"],[61,"in. Hg"],[59,"mm Hg"]]],
  ["Air / water flow", [[87,"L/s"],[88,"L/min"],[135,"m³/h"],[85,"m³/s"],[84,"CFM"],[89,"GPM (US)"],[86,"GPM (imperial)"]]],
  ["Air velocity", [[74,"m/s"],[77,"ft/min"],[76,"ft/s"]]],
  ["Energy & power", [[47,"W"],[48,"kW"],[49,"MW"],[18,"Wh"],[19,"kWh"],[20,"BTU"],[50,"BTU/hr"],[52,"tons refrigeration"],[22,"ton-hours"],[51,"horsepower"],[17,"kJ"]]],
  ["Electrical", [[5,"V"],[6,"kV"],[3,"A"],[2,"mA"],[27,"Hz"],[8,"VA"],[9,"kVA"],[12,"kVAR"]]],
  ["Rotation / lighting / time", [[104,"RPM"],[37,"lux"],[38,"foot-candles"],[73,"seconds"],[72,"minutes"],[71,"hours"],[70,"days"],[90,"degrees angular"]]],
];

// Psychrometric: what each slot is in, [metric, imperial]
const MODES = ["occupied", "unoccupied", "warm-up", "cool-down"];   // of a Supervisor object, from 1
const AIR_UNITS = { Psychrometric: { temp: ["°C", "°F"], rh: ["%", "%"], altitude: ["m", "ft"], dewPoint: ["°C", "°F"], wetBulb: ["°C", "°F"],
  enthalpy: ["kJ/kg", "BTU/lb"], humRatio: ["g/kg", "gr/lb"], density: ["kg/m³", "lb/ft³"] },
  Ventilation: { designPos: ["%", "%"], co2: ["ppm", "ppm"], area: ["m²", "ft²"], people: ["people", "people"], perPerson: ["L/s per person", "CFM per person"], perArea: ["L/s per m²", "CFM per ft²"],
    givenFlow: ["L/s, 0 = calculate", "CFM, 0 = calculate"], areaPos: ["%, 0 = not measured", "%, 0 = not measured"], co2Low: ["ppm", "ppm"], co2High: ["ppm, 0 = no CO2 control", "ppm, 0 = no CO2 control"],
    flow: ["L/s", "CFM"], position: ["%", "%"], designFlow: ["L/s", "CFM"], areaFlow: ["L/s", "CFM"] } };
// What people still have to do before a Ventilation object gives the right outdoor air. Empty = done.
function ventTodo(n) {
  const v = n.vals, todo = [];
  if (!(v.givenFlow > 0 || v.area * v.perArea + v.people * v.perPerson > 0)) todo.push("The engineer enters the airflow (givenFlow), or area, people, perPerson, perArea and ez from the standard that applies.");
  if (!v.measured) todo.push("The balancing contractor measures the damper position that gives designFlow, enters it as designPos and ticks measured.");
  return todo;
}
const isTodo = n => n.type === "Ventilation" && ventTodo(n).length > 0;

function renderProps() {
  const p = $("props");
  if (sel.size !== 1) { p.classList.add("hidden"); redraw(); return; }
  const n = nodeById([...sel][0]); if (!n) { p.classList.add("hidden"); return; }
  const t = typeDef(n.type);
  p.classList.remove("hidden");
  p.innerHTML = `<h3 id="pn"></h3><div class="ptype"></div>`;
  p.querySelector("#pn").textContent = n.name;
  p.querySelector(".ptype").textContent = isScript(t.name) ? "Script " + typeLabel(t.name) : t.name + " · " + t.category;

  const nameL = document.createElement("label"); nameL.textContent = "name"; p.appendChild(nameL);
  const nameI = document.createElement("input"); nameI.type = "text"; nameI.value = n.name;
  nameI.addEventListener("change", () => {
    const v = nameI.value.trim();
    if (!v) { nameI.value = n.name; return; }
    if (nodes.some(o => o !== n && o.name === v)) { setStatus("name '" + v + "' already used", "err"); nameI.value = n.name; return; }
    const old = n.name; n.name = v; p.querySelector("#pn").textContent = v; redraw();
    apiEdit({ op: "rename", id: n.id, name: v }).then(r => {
      if (r.ok) setStatus("renamed ✓", "ok", 1500);
      else { setStatus("rename rejected: " + r.error, "err", 5000); n.name = old; nameI.value = old; renderProps(); redraw(); }
    });
  });
  p.appendChild(nameI);

  if (isTodo(n)) p.appendChild(Object.assign(document.createElement("div"), { className: "hint todo", textContent: "\u26a0 Outdoor air is not set up yet. " + ventTodo(n).join(" ") }));

  // Formula: a free-text expression over X/Y/Z, compiled live on the device via
  // POST /api/expr. The device keeps its last-accepted expression on a rejection,
  // so n.expr (the model) is updated only when the device accepts the new text.
  if (n.type === "Formula") {
    const fl = document.createElement("label"); fl.textContent = "formula   out = f(X, Y, Z, W)"; p.appendChild(fl);
    const fi = document.createElement("input"); fi.type = "text"; fi.className = "formula"; fi.value = n.expr || "";
    fi.placeholder = "e.g.  X*Y + Z"; fi.spellcheck = false; fi.autocapitalize = "off"; fi.autocomplete = "off";
    p.appendChild(fi);
    const badge = document.createElement("div"); badge.className = "fbadge"; p.appendChild(badge);
    const setBadge = (ok, msg) => { badge.textContent = msg; badge.className = "fbadge " + (ok ? "ok" : "err"); };
    if (n.expr) setBadge(true, "compiled ✓");
    fi.addEventListener("change", () => {
      const v = fi.value.trim();
      if (v === (n.expr || "")) return;
      liveSetExpr(n.id, v).then(r => {
        if (r.ok) { n.expr = v; setBadge(true, v ? "compiled ✓" : "cleared"); redraw(); }
        else setBadge(false, r.error || "rejected");
      });
    });
    const fh = document.createElement("div"); fh.className = "hint";
    fh.innerHTML = "Vars <code>X Y Z W</code> &middot; params <code>a b c d</code> (set below) · ops <code>+ - * / % ^</code> · compare <code>&lt; &gt; &lt;= &gt;= == !=</code> (→1/0)<br>" +
      "funcs: <code>abs sqrt sin cos tan asin acos atan exp ln log10 floor ceil round sign " +
      "min max pow atan2 mod clamp(v,lo,hi) if(c,a,b)</code> · consts <code>pi e</code><br>" +
      "guards: ÷0 and mod 0 → 0 · recomputes when X/Y/Z/W change";
    p.appendChild(fh);
  }

  if (isScript(n.type)) {
    const name = typeLabel(n.type), copies = nodes.filter(x => x.type === n.type).length;
    const b = document.createElement("button"); b.className = "edscript"; b.textContent = "Edit script";
    b.addEventListener("click", () => openScript(name, n.id)); p.appendChild(b);
    if (copies > 1) p.appendChild(Object.assign(document.createElement("div"), { className: "hint", textContent: copies + " objects use this script. Each has its own settings below." }));
  }

  // RemoteInput/RemoteOutput: a Device -> Object -> Slot picker drives the hidden
  // ip1..4 / remId / remIdx slots, so the engineer never types raw octets.
  const isRemote = (n.type === "RemoteAnalogInput" || n.type === "RemoteAnalogOutput" ||
                    n.type === "RemoteBinaryInput" || n.type === "RemoteBinaryOutput");
  if (isRemote) renderRemoteBinding(p, n);
  const REMOTE_HIDDEN = ["ip1", "ip2", "ip3", "ip4", "remId", "remIdx"];

  const air = AIR_UNITS[n.type];
  t.slots.forEach(s => {
    if (s.dir === "out") return;
    if (isRemote && REMOTE_HIDDEN.includes(s.name)) return;   // set via the picker above
    const lab = document.createElement("label"); lab.textContent = (s.doc ? s.name + ": " + s.doc : s.name) + " (" + s.dir + ", " + (air?.[s.name]?.[+!!n.vals.imperial] || (s.int ? "int" : s.type)) + ")"; p.appendChild(lab);
    if (s.dir === "in" && inLinked(n.id, s.name)) {
      const d = document.createElement("div"); d.className = "linked"; d.textContent = "driven by a link"; p.appendChild(d); return;
    }
    if (s.name === "pin" && !isScript(n.type)) {
      const selEl = document.createElement("select");
      const pins = (n.type === "AnalogInput") ? META.adcPins : META.dioPins;
      [-1, ...pins].forEach(pn => { const o = document.createElement("option"); o.value = pn;
        o.textContent = pn < 0 ? "(none)" : "GPIO" + pn; selEl.appendChild(o); });
      selEl.value = n.vals[s.name];
      selEl.addEventListener("change", () => { n.vals[s.name] = Number(selEl.value); liveSet(n.id, s.name, Number(selEl.value)); redraw(); });
      p.appendChild(selEl); return;
    }
    if (s.name === "units" && !isScript(n.type)) {
      // BACnet engineering Units: a grouped dropdown over BACNET_UNITS; the stored
      // slot value stays the numeric ASHRAE enum.
      const selEl = document.createElement("select");
      const cur = Number(n.vals[s.name]);
      let found = false;
      BACNET_UNITS.forEach(([grp, items]) => {
        const og = document.createElement("optgroup"); og.label = grp;
        items.forEach(([val, labtxt]) => {
          const o = document.createElement("option"); o.value = val;
          o.textContent = labtxt + " (" + val + ")";
          if (val === cur) found = true;
          og.appendChild(o);
        });
        selEl.appendChild(og);
      });
      if (!found) {   // legacy/unknown enum -> keep it as a selectable fallback
        const og = document.createElement("optgroup"); og.label = "Other";
        const o = document.createElement("option"); o.value = cur; o.textContent = "enum " + cur;
        og.appendChild(o); selEl.appendChild(og);
      }
      selEl.value = cur;
      selEl.addEventListener("change", () => { n.vals[s.name] = Number(selEl.value); liveSet(n.id, s.name, Number(selEl.value)); if (n.type === "UniversalInput") renderProps(); else redraw(); });
      p.appendChild(selEl); return;
    }
    if (n.type === "Supervisor" && s.name === "fallback") {
      const selEl = document.createElement("select");
      MODES.forEach((m, i) => selEl.appendChild(Object.assign(document.createElement("option"), { value: i + 1, textContent: (i + 1) + " " + m })));
      selEl.value = n.vals[s.name];
      selEl.addEventListener("change", () => { n.vals[s.name] = Number(selEl.value); liveSet(n.id, s.name, Number(selEl.value)); redraw(); });
      p.appendChild(selEl); return;
    }
    if (s.type === "bool") {
      const wrap = document.createElement("div"); wrap.className = "chk";
      const cb = document.createElement("input"); cb.type = "checkbox"; cb.checked = !!n.vals[s.name];
      cb.addEventListener("change", () => { n.vals[s.name] = cb.checked; liveSet(n.id, s.name, cb.checked); redraw(); if (air || n.type === "Supervisor") renderProps(); });
      const sp = document.createElement("span"); sp.textContent = s.name;
      wrap.appendChild(cb); wrap.appendChild(sp); p.appendChild(wrap);
    } else {
      const inp = document.createElement("input"); inp.type = "number"; inp.step = s.int ? "1" : "any"; inp.value = n.vals[s.name];
      inp.addEventListener("change", () => { n.vals[s.name] = Number(inp.value); liveSet(n.id, s.name, Number(inp.value)); redraw(); if (n.type === "Ventilation") renderProps(); });
      p.appendChild(inp);
    }
  });

  if (air) p.appendChild(Object.assign(document.createElement("div"), { className: "hint",
    textContent: "Outputs: " + t.slots.filter(s => s.dir === "out" && air[s.name]).map(s => s.name + " " + air[s.name][+!!n.vals.imperial]).join(", ") + (n.type === "Psychrometric" ? ". Enthalpy, humRatio: per kg or lb of dry air." : ".") }));

  if (n.type === "Supervisor") p.appendChild(Object.assign(document.createElement("div"), { className: "hint",
    textContent: "The BMS writes " + (n.vals.binary ? "Binary Value BV" + n.vals.inst + ": active = occupied, inactive = unoccupied"
      : "Multi-state Value MSV" + n.vals.inst + ": " + MODES.map((m, i) => (i + 1) + " " + m).join(", ")) +
      ". It has to write again within timeoutMin minutes, also without a change (0 = not watched). If it does not, fault is on and fallback is used. afterMin: minutes of occupied after each press on afterHours." }));

  // No board yet: say what this terminal reads.
  if (META.bench && (n.type === "UniversalInput" || n.type === "UniversalContact")) {
    const send = (body) => fetch("/api/board", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
      .then(r => { if (!r.ok) setStatus("bench value rejected; check the terminal number", "err", 4000); }).catch(e => setStatus("bench value failed: " + e.message, "err", 4000));
    const lab = document.createElement("label"), i = document.createElement("input"), ch = () => Number(n.vals.ch);
    if (n.type === "UniversalInput") {
      // The terminal itself reads °C; an object with units 64 (°F) shows and takes °F.
      const inF = () => !(n.vals.sigType > 2) && Number(n.vals.units) === 64;
      lab.textContent = "bench reading in " + (inF() ? "°F" : ["°C", "°C", "°C", "V", "mA"][n.vals.sigType] || "°C") + " (empty = sensor fault)";
      i.type = "number"; i.step = "any";
      i.addEventListener("change", () => send({ ui: [ch(), i.value === "" ? null : inF() ? (Number(i.value) - 32) / 1.8 : Number(i.value)] }));
      p.append(lab, i);
    } else {
      const wrap = document.createElement("div"); wrap.className = "chk";
      i.type = "checkbox"; i.addEventListener("change", () => send({ contact: [ch(), i.checked] }));
      lab.textContent = "bench contact";
      wrap.append(i, Object.assign(document.createElement("span"), { textContent: "closed" }));
      p.append(lab, wrap);
    }
  }

  if (n.type === "BACnetServer") {
    const box = document.createElement("div"); box.className = "hint"; box.textContent = "loading status…"; p.appendChild(box);
    fetch("/api/bacnet").then(r => r.json()).then(j => {
      box.innerText = "Server status\nstate: " + (j.running ? "running ✓" : "stopped") +
        "\nip:port: " + j.ip + ":" + j.port + "\ndevice: " + j.instance + "\nobjects: " + j.objects;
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

// Current peer IP for a RemoteInput/RemoteOutput object ("" when unset).
function remoteIp(n) {
  const o = [n.vals.ip1 | 0, n.vals.ip2 | 0, n.vals.ip3 | 0, n.vals.ip4 | 0];
  return (o[0] || o[1] || o[2] || o[3]) ? o.join(".") : "";
}
// Write the hidden binding slots (octets / remId / remIdx) and push them live.
function remoteSetBind(n, octets, remId, remIdx) {
  const set = (slot, val) => { n.vals[slot] = val; liveSet(n.id, slot, val); };
  if (octets) { set("ip1", octets[0] | 0); set("ip2", octets[1] | 0); set("ip3", octets[2] | 0); set("ip4", octets[3] | 0); }
  if (remId  != null) set("remId", remId);
  if (remIdx != null) set("remIdx", remIdx);
  redraw();   // each slot was pushed live via liveSet (/api/slot persists)
}

// Device -> Object -> Slot picker for a RemoteInput (read) / RemoteOutput (write).
// Builds the controls synchronously, then fills them from the peer asynchronously.
function renderRemoteBinding(p, n) {
  const mode = (n.type === "RemoteAnalogOutput" || n.type === "RemoteBinaryOutput") ? "write" : "read";
  // Binary variants bind only to bool peer slots, analog only to float, so the
  // local out/in slot type always matches the remote point (and can link cleanly).
  const valType = (n.type === "RemoteBinaryInput" || n.type === "RemoteBinaryOutput") ? "bool" : "float";
  const box = document.createElement("div"); box.className = "remote";
  const title = document.createElement("div"); title.className = "rtitle";
  title.textContent = mode === "write" ? "Remote target (write)" : "Remote source (read)";
  box.appendChild(title);

  const devLab = document.createElement("label"); devLab.textContent = "device"; box.appendChild(devLab);
  const devSel = document.createElement("select"); box.appendChild(devSel);

  const addRow = document.createElement("div"); addRow.className = "rowadd";
  const addIp = document.createElement("input"); addIp.type = "text"; addIp.placeholder = "add IP e.g. 10.172.1.42";
  const addBtn = document.createElement("button"); addBtn.className = "mini"; addBtn.textContent = "Add";
  const delBtn = document.createElement("button"); delBtn.className = "mini del"; delBtn.textContent = "Forget"; delBtn.style.display = "none";
  addRow.appendChild(addIp); addRow.appendChild(addBtn); addRow.appendChild(delBtn); box.appendChild(addRow);

  const objLab = document.createElement("label"); objLab.textContent = "object"; box.appendChild(objLab);
  const objSel = document.createElement("select"); box.appendChild(objSel);
  const slotLab = document.createElement("label"); slotLab.textContent = "slot"; box.appendChild(slotLab);
  const slotSel = document.createElement("select"); box.appendChild(slotSel);

  const badge = document.createElement("div"); badge.className = "rbadge"; box.appendChild(badge);
  p.appendChild(box);

  let curIp = remoteIp(n);
  let manualIps = new Set();
  let peerProg = null;   // the peer's program (for detecting link-driven target slots)
  let peerMeta = null;   // the peer's /api/meta (slot catalogue) -- cached per device

  function addOpt(sel, value, text) { const o = document.createElement("option"); o.value = value; o.textContent = text; sel.appendChild(o); return o; }

  async function fillDevices() {
    const peers = await ENG.listPeers();
    manualIps = new Set(peers.filter(pr => pr.source === "manual").map(pr => pr.ip));
    devSel.innerHTML = "";
    addOpt(devSel, "", "(select device)");
    let have = false;
    peers.forEach(pr => {
      const label = (pr.name ? pr.name + " · " : "") + pr.ip + (pr.source === "manual" ? " ⚲" : "");
      addOpt(devSel, pr.ip, label);
      if (pr.ip === curIp) have = true;
    });
    if (curIp && !have) addOpt(devSel, curIp, curIp + " (saved on object)");
    devSel.value = curIp || "";
    delBtn.style.display = (curIp && manualIps.has(curIp)) ? "" : "none";
  }

  async function fillObjects() {
    objSel.innerHTML = ""; slotSel.innerHTML = "";
    addOpt(objSel, "", "(select object)");
    if (!curIp) { badge.textContent = "no device selected"; badge.className = "rbadge warn"; return; }
    badge.textContent = "loading peer…"; badge.className = "rbadge";
    // Fetch the program AND the slot catalogue up front, so picking an object fills
    // its slots immediately instead of racing a not-yet-cached meta fetch (#7).
    const [prog, meta] = await Promise.all([ENG.peerProgram(curIp), ENG.peerMeta(curIp)]);
    if (!prog || !prog.objects) { badge.textContent = "peer unreachable"; badge.className = "rbadge off"; return; }
    peerProg = prog; peerMeta = meta || null;
    prog.objects.forEach(o => { const opt = addOpt(objSel, o.id, o.name + " · " + o.type); opt.dataset.type = o.type; });
    objSel.value = String(n.vals.remId);
    await fillSlots();
  }

  // Names of slots on peer object objId that already have an incoming link -> an
  // external write to them is rejected (the link wins every scan), so for a write
  // target we flag/disable them in the picker.
  function linkedDstNames(objId) {
    const s = new Set();
    if (peerProg && peerProg.links)
      for (const l of peerProg.links) if (l.dst === objId) s.add(l.dstSlot);
    return s;
  }

  async function fillSlots() {
    slotSel.innerHTML = "";
    addOpt(slotSel, "", "(select slot)");
    const opt = objSel.selectedOptions[0];
    const typeName = (opt && objSel.value) ? opt.dataset.type : "";
    if (!typeName) { updateBadge(); return; }
    const meta = peerMeta || (peerMeta = await ENG.peerMeta(curIp));   // use the prefetched catalogue
    if (!meta) { badge.textContent = "peer meta unavailable — reselect the device"; badge.className = "rbadge off"; return; }
    const linked = (mode === "write") ? linkedDstNames(Number(objSel.value)) : null;
    ENG.peerSlotsFor(meta, typeName, mode, valType).forEach(s => {
      const linkDriven = linked && linked.has(s.name);
      const o = addOpt(slotSel, s.idx,
        s.name + " (" + s.dir + " " + s.type + ")" + (linkDriven ? " — link-driven" : ""));
      o.dataset.name = s.name;
      if (linkDriven) { o.disabled = true; o.dataset.linkDriven = "1"; }   // can't command a link-driven slot
    });
    slotSel.value = String(n.vals.remIdx);
    updateBadge();
  }

  async function updateBadge() {
    if (!curIp || objSel.value === "" || slotSel.value === "") {
      badge.textContent = "binding incomplete"; badge.className = "rbadge warn"; return;
    }
    const sel = slotSel.selectedOptions[0];
    if (mode === "write" && sel && sel.dataset.linkDriven) {
      badge.textContent = "⚠ target is driven by a link on the peer — writes will be rejected";
      badge.className = "rbadge off"; return;
    }
    const probe = await ENG.peerSlotval(curIp, Number(objSel.value), Number(slotSel.value));
    if (probe && probe.ok) {
      const val = probe.type === "bool" ? (probe.b ? "true" : "false") : probe.v;
      badge.textContent = (mode === "write" ? "→ " : "✓ ") + probe.obj + "." + probe.slot + " = " + val;
      badge.className = "rbadge ok";
    } else { badge.textContent = "bound · peer offline"; badge.className = "rbadge off"; }
  }

  devSel.addEventListener("change", () => {
    curIp = devSel.value;
    remoteSetBind(n, curIp ? curIp.split(".").map(Number) : [0, 0, 0, 0], -1, -1);
    delBtn.style.display = (curIp && manualIps.has(curIp)) ? "" : "none";
    fillObjects();
  });
  addBtn.addEventListener("click", async () => {
    const ip = addIp.value.trim();
    if (!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)) { setStatus("enter a valid IPv4 address", "err"); return; }
    if (await ENG.addPeer(ip, "")) {
      addIp.value = ""; curIp = ip;
      remoteSetBind(n, ip.split(".").map(Number), -1, -1);
      await fillDevices(); devSel.value = ip; fillObjects();
      setStatus("peer " + ip + " saved ✓", "ok");
    } else setStatus("could not save peer", "err");
  });
  delBtn.addEventListener("click", async () => {
    if (!curIp) return;
    if (await ENG.delPeer(curIp)) { await fillDevices(); setStatus("removed from saved list", "ok"); }
    else setStatus("could not remove peer", "err");
  });
  objSel.addEventListener("change", () => { remoteSetBind(n, null, Number(objSel.value) || -1, -1); fillSlots(); });
  slotSel.addEventListener("change", () => { remoteSetBind(n, null, null, slotSel.value === "" ? -1 : Number(slotSel.value)); updateBadge(); });

  fillDevices().then(fillObjects);
}

// ---------- pointer interaction ----------
let drag = null;  // {mode, ...}

canvas.addEventListener("pointerdown", (e) => {
  hideMenu();
  if (marks.size) { marks.clear(); redraw(); }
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
    if (e.shiftKey) { sel.has(id) ? sel.delete(id) : sel.add(id); renderProps(); redraw(); }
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
    // clamp to the top-left origin so a node can't be dragged into the negative
    // region, where the stage can't scroll to reach it (#8).
    for (const o of drag.offs) { o.n.x = Math.max(0, Math.round(loc.x - o.dx)); o.n.y = Math.max(0, Math.round(loc.y - o.dy)); }
    drag.moved = true;
    if (!raf) raf = requestAnimationFrame(() => { raf = 0; moveRepaint(sel); });   // incremental, not a full draw
  } else if (drag.mode === "link") {
    const pp = portPos(nodeById(drag.src), drag.srcSlot);
    const srcType = slotDef(nodeById(drag.src).type, drag.srcSlot).type;
    const snap = nearestInPort(loc, srcType);     // snap to a valid target port when close
    setSnap(snap);
    canvas.classList.toggle("link-ok", !!snap);
    const end = snap ? { x: snap.x, y: snap.y } : loc;
    tempLink.setAttribute("d", ROUTE.curve(pp.x, pp.y, end.x, end.y));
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
      const err = addLink(drag.src, drag.srcSlot, tgt.node, tgt.slot);   // commits live; toasts on device result
      if (err) setStatus("link rejected: " + err, "err", 2000);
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
  if (drag.mode === "move" && drag.moved) {  // persist the new position(s) of every moved node
    for (const n of nodes) if (sel.has(n.id)) apiEdit({ op: "move", id: n.id, x: n.x, y: n.y });
    if (raf) cancelAnimationFrame(raf);
    raf = 0; draw();                         // one full repaint (also refreshes the minimap node rects)
  }
  if (drag.mode !== "link") ideFollows();
  drag = null;
});

// ---------- drag & drop from library ----------
// Bind the drop target to the HTML stage (the scroll container), NOT the SVG canvas:
// HTML5 drop onto an SVG element is unreliable across browsers, which left library
// drags doing nothing (#1). The stage is a plain div and receives drops reliably;
// toLocal() maps the pointer into canvas coordinates regardless of the target.
const dropZone = $("stage") || canvas.parentElement || canvas;
dropZone.addEventListener("dragover", (e) => { e.preventDefault(); if (e.dataTransfer) e.dataTransfer.dropEffect = "copy"; });
dropZone.addEventListener("drop", (e) => {
  e.preventDefault();
  const type = e.dataTransfer.getData("text/type");
  if (type === "new-script") { const loc = toLocal(e); newScript(loc.x - NODE_W / 2, loc.y - HEAD_H / 2); return; }
  if (type && typeDef(type)) { const loc = toLocal(e); addNode(type, loc.x - NODE_W / 2, loc.y - HEAD_H / 2); return; }
  const gi = e.dataTransfer.getData("text/group");
  if (gi !== "") {
    const g = loadUserLib().groups[Number(gi)];
    if (g) { const loc = toLocal(e); instantiateGroup(g, loc.x - NODE_W / 2, loc.y - HEAD_H / 2); }
  }
});

// ---------- context menu (edit actions + add object / library) ----------
// Two layers: clipboard actions (Cut/Copy/Paste/Duplicate) and the object + user
// library pickers as fly-out submenus (#9a). Actions act on the whole selection.
function mkMenuItem(label, enabled, onClick) {
  const mi = document.createElement("div");
  mi.className = "mi" + (enabled ? "" : " disabled");
  mi.textContent = label;
  if (enabled && onClick) mi.addEventListener("click", (ev) => { ev.stopPropagation(); onClick(); });
  return mi;
}
function mkSubmenu(label) {
  const mi = document.createElement("div"); mi.className = "mi has-sub"; mi.textContent = label;
  const sub = document.createElement("div"); sub.className = "submenu"; mi.appendChild(sub);
  // click the row to expand/collapse its items inline (the menu scrolls if long)
  mi.addEventListener("click", (ev) => {
    if (ev.target !== mi) return;              // a click on a child item handles itself
    ev.stopPropagation(); mi.classList.toggle("open");
  });
  return { mi, sub };
}
// Paste the clipboard anchored at a drop point, preserving the cluster's layout.
function pasteAt(loc) {
  if (!clipboard || !clipboard.nodes.length) return;
  const minX = Math.min(...clipboard.nodes.map(n => n.x)), minY = Math.min(...clipboard.nodes.map(n => n.y));
  stampCluster(clipboard.nodes, clipboard.links, (n) => ({ x: loc.x + (n.x - minX), y: loc.y + (n.y - minY) }));
}
canvas.addEventListener("contextmenu", (e) => {
  if (e.target.closest(".link")) return;   // link has its own handler
  e.preventDefault();
  const loc = toLocal(e);
  // right-clicking a node that isn't selected selects it, so the actions target it
  const overNode = e.target.closest(".node");
  if (overNode) { const id = +overNode.dataset.id; if (!sel.has(id)) selectOnly(id); }
  const hasSel = sel.size > 0, hasClip = !!(clipboard && clipboard.nodes.length);

  ctxmenu.innerHTML = "";
  const over = overNode && nodeById(+overNode.dataset.id);
  if (over && isScript(over.type)) ctxmenu.appendChild(mkMenuItem("Edit script", true, () => { openScript(typeLabel(over.type), over.id); hideMenu(); }));
  ctxmenu.appendChild(mkMenuItem("Cut", hasSel, () => { cutSel(); hideMenu(); }));
  ctxmenu.appendChild(mkMenuItem("Copy", hasSel, () => { copySel(); hideMenu(); }));
  ctxmenu.appendChild(mkMenuItem("Paste", hasClip, () => { pasteAt(loc); hideMenu(); }));
  ctxmenu.appendChild(mkMenuItem("Duplicate", hasSel, () => { duplicateSel(); hideMenu(); }));
  const sep = document.createElement("div"); sep.className = "msep"; ctxmenu.appendChild(sep);

  // Objects ▸ (grouped type palette)
  const objs = mkSubmenu("Objects");
  for (const g in LIB_GROUPS) {
    const types = META.types.filter(t => groupOf(t) === g);
    if (!types.length && g !== "script") continue;
    const h = document.createElement("div"); h.className = "mh"; h.textContent = LIB_GROUPS[g]; objs.sub.appendChild(h);
    if (g === "script") objs.sub.appendChild(mkMenuItem("New script", true, () => { newScript(loc.x, loc.y); hideMenu(); }));
    types.forEach(t => objs.sub.appendChild(mkMenuItem(typeLabel(t.name), true, () => { addNode(t.name, loc.x, loc.y); hideMenu(); })));
  }
  ctxmenu.appendChild(objs.mi);

  // My Library ▸ (reusable groups)
  const libs = mkSubmenu("My Library");
  const groups = loadUserLib().groups;
  if (!groups.length) libs.sub.appendChild(mkMenuItem("(empty — select objects, Ctrl+G)", false, null));
  else groups.forEach((grp) => libs.sub.appendChild(mkMenuItem(grp.name, true, () => { instantiateGroup(grp, loc.x, loc.y); hideMenu(); })));
  ctxmenu.appendChild(libs.mi);

  const stg = $("stage"), wrap = stg.getBoundingClientRect();
  ctxmenu.style.left = (e.clientX - wrap.left + stg.scrollLeft) + "px";
  ctxmenu.style.top = (e.clientY - wrap.top + stg.scrollTop) + "px";
  ctxmenu.classList.remove("hidden");
});
canvas.addEventListener("dblclick", (e) => {
  // by position: the first click draws the sheet again, so the event has lost its node
  const p = toLocal(e), n = nodes.findLast(n => p.x >= n.x && p.x <= n.x + NODE_W && p.y >= n.y && p.y <= n.y + nodeHeight(n));
  if (n && isScript(n.type)) openScript(typeLabel(n.type), n.id);
});
function hideMenu() { ctxmenu.classList.add("hidden"); }
document.addEventListener("pointerdown", (e) => { if (!ctxmenu.contains(e.target)) hideMenu(); });

// ---------- keyboard: delete / copy / paste ----------
document.addEventListener("keydown", (e) => {
  if (/^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement.tagName)) return;
  if (e.key === "Delete" || e.key === "Backspace") {
    e.preventDefault();
    if (selLink) commitDelLink(selLink);
    else deleteSelected();
  }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "c") { e.preventDefault(); copySel(); }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "x") { e.preventDefault(); cutSel(); }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "v") { e.preventDefault(); pasteClip(); }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "d") { e.preventDefault(); duplicateSel(); }
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "g") { e.preventDefault(); saveSelectionAsGroup(); }
  else if ((e.ctrlKey || e.metaKey) && !e.shiftKey && e.key.toLowerCase() === "z") { e.preventDefault(); doUndo(); }
  else if ((e.ctrlKey || e.metaKey) && (e.key.toLowerCase() === "y" || (e.shiftKey && e.key.toLowerCase() === "z"))) { e.preventDefault(); doRedo(); }
});
function copySel() {
  if (!sel.size) return;
  const ns = nodes.filter(n => sel.has(n.id));
  const ls = links.filter(l => sel.has(l.src) && sel.has(l.dst));
  clipboard = JSON.parse(JSON.stringify({ nodes: ns, links: ls }));
  setStatus(ns.length + " copied", "");
}
// Cut = copy the selection then delete it (Ctrl+X / menu). Works on a group.
function cutSel() { if (!sel.size) return; copySel(); deleteSelected(); }
// Duplicate = copy + paste in one action (Ctrl+D / menu), offset slightly. Works on a group.
function duplicateSel() {
  if (!sel.size) return;
  const ns = nodes.filter(n => sel.has(n.id));
  const ls = links.filter(l => sel.has(l.src) && sel.has(l.dst));
  stampCluster(ns, ls, (n) => ({ x: n.x + 24, y: n.y + 24 }));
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
  pushUndo();
  const idMap = {}; sel = new Set();
  const newNodes = [], newLinks = [];
  for (const c of srcNodes) {
    const pos = place(c);
    const vals = JSON.parse(JSON.stringify(c.vals));
    // A clone must not inherit the source's hardware/BACnet identity, or the device
    // rejects it as a duplicate pin / instance. Reset those to -1 (= unassigned /
    // disabled); the user picks a free pin or instance after pasting (#12).
    if (!isScript(c.type)) for (const k of ["pin", "inst", "aiInst", "biInst", "boInst", "aoInst"]) if (k in vals) vals[k] = -1;
    const n = { id: nextId++, type: c.type, name: uniqueName(c.name), order: nodes.length,
                x: Math.round(pos.x), y: Math.round(pos.y), vals, expr: c.expr || "" };
    idMap[c.id] = n.id; nodes.push(n); newNodes.push(n); sel.add(n.id);
  }
  for (const l of srcLinks)
    if (idMap[l.src] && idMap[l.dst]) {
      const nl = { src: idMap[l.src], srcSlot: l.srcSlot, dst: idMap[l.dst], dstSlot: l.dstSlot };
      links.push(nl); newLinks.push(nl);
    }
  renderProps(); redraw();
  // Commit the cluster to the device one object then one link at a time (objects
  // first so the links resolve); on any rejection, re-sync from the device.
  (async () => {
    for (const n of newNodes) { const r = await apiEdit({ op: "addObj", obj: objForDevice(n) }); if (!r.ok) { setStatus("paste failed: " + r.error, "err", 5000); return resyncFromDevice(); } }
    for (const l of newLinks) { const r = await apiEdit({ op: "addLink", link: l }); if (!r.ok) { setStatus("paste link failed: " + r.error, "err", 5000); return resyncFromDevice(); } }
    setStatus(newNodes.length + " pasted ✓", "ok", 1500);
  })();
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
    ...(scripts.size ? { scripts: [...scripts].map(([name, src]) => ({ name, src })) } : {}),
    objects: nodes.map((n, i) => ({ id: n.id, type: n.type, name: n.name, order: i, x: n.x, y: n.y, slots: n.vals, ...(n.expr ? { expr: n.expr } : {}) })),
    links: links.map(l => ({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot })),
  };
}
// Bulk-apply the whole sheet at once (used by Clear and Restore). Individual edits
// go live via /api/edit; this atomic path is only for wholesale replacement.
async function applyWholeProgram(prog) {
  const r = await fetch("/api/program", { method: "POST", headers: { "Content-Type": "application/json" },
                                           body: JSON.stringify(prog || serialize()) });
  const j = await r.json().catch(() => ({}));
  return (r.ok && j.ok) ? { ok: true } : { ok: false, error: j.error || r.status };
}

// ---------- live change of a running sheet ----------
// Puts the difference between two programs onto a third. What the change did not touch
// keeps the value it has in `cur`, including edits made since `from` was read.
function mergeProgram(cur, from, to) {
  const out = JSON.parse(JSON.stringify(cur)), byId = (p) => new Map(p.objects.map(o => [o.id, o]));
  const f = byId(from), t = byId(to), key = (l) => l.dst + "." + l.dstSlot;
  if (from.scan_ms !== to.scan_ms) out.scan_ms = to.scan_ms;
  out.objects = out.objects.filter(o => !(f.has(o.id) && !t.has(o.id)));
  // scripts, by name; a new one whose name was taken meanwhile gets another
  const texts = (p) => new Map((p.scripts || []).map(s => [s.name, s.src])), fs = texts(from), ts = texts(to), os = texts(out), as = new Map();
  for (const [name, src] of ts) {
    if (fs.get(name) === src) continue;
    let n = name;
    if (!fs.has(name)) for (let i = 2; os.has(n) && os.get(n) !== src; i++) n = name.slice(0, 20) + "_" + i;
    if (n !== name) as.set("Script:" + name, "Script:" + n);
    os.set(n, src);
  }
  const have = byId(out), moved = new Map();               // new object's id -> id it got here
  for (const o of to.objects) {
    const was = f.get(o.id), now = have.get(o.id);
    if (!was) {                                            // new: take a free id and name
      const n = JSON.parse(JSON.stringify(o));
      n.type = as.get(n.type) || n.type;
      while (have.has(n.id)) n.id = Math.max(...have.keys()) + 1;
      while (out.objects.some(x => x.name === n.name)) n.name = o.name.slice(0, 20) + "_" + n.id;
      moved.set(o.id, n.id); have.set(n.id, n); out.objects.push(n);
    } else if (now) {
      for (const k of ["name", "x", "y", "order"]) if (was[k] !== o[k]) now[k] = o[k];
      if ((was.expr || "") !== (o.expr || "")) { if (o.expr) now.expr = o.expr; else delete now.expr; }
      for (const k in o.slots) if (o.slots[k] !== (was.slots || {})[k]) now.slots[k] = o.slots[k];
    }
  }
  const same = (a, b) => a && b && a.src === b.src && a.srcSlot === b.srcSlot;
  const fl = new Map(from.links.map(l => [key(l), l])), tl = new Map(to.links.map(l => [key(l), l]));
  out.links = out.links.filter(l => !(same(fl.get(key(l)), l) && !same(tl.get(key(l)), l)));
  for (const l of to.links) {
    if (same(fl.get(key(l)), l)) continue;
    const n = { ...l, src: moved.get(l.src) ?? l.src, dst: moved.get(l.dst) ?? l.dst };
    if (!have.has(n.src) || !have.has(n.dst)) continue;
    out.links = out.links.filter(x => key(x) !== key(n));
    out.links.push(n);
  }
  for (const name of fs.keys()) if (!ts.has(name) && !out.objects.some(o => o.type === "Script:" + name)) os.delete(name);
  if (os.size || out.scripts) out.scripts = [...os].map(([name, src]) => ({ name, src }));
  return out;
}
// Makes the change from -> to on the running program. The engine keeps scanning and every
// object that stays keeps its timers and outputs (?keep=1). If someone edits the sheet at
// the same moment the device answers 409, and the change is merged again.
async function applyChange(from, to) {
  for (let i = 0; i < 4; i++) {
    const cur = await fetchJSON("/api/program", 3);
    if (!cur) return { ok: false, error: "cannot reach the controller" };
    const next = mergeProgram(cur, from, to);
    let r, j;
    try {
      r = await fetch("/api/program?keep=1&rev=" + cur.rev, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(next) });
      j = await r.json().catch(() => ({}));
    } catch (e) { r = { status: 0 }; j = { error: e.message }; }
    if (r.status === 409) continue;
    if (!r.ok || !j.ok) return { ok: false, error: j.error || ("HTTP " + r.status) };
    const now = await fetchJSON("/api/program", 3);
    await syncScripts(now || next);
    loadProgram(now || next);
    return { ok: true, before: cur, after: now || next };
  }
  return { ok: false, error: "the sheet keeps changing; try again" };
}
// The AI's entry point: apply, remember for Undo, and mark what is new or different.
async function applyAiChange(from, to) {
  const r = await applyChange(from, to);
  if (!r.ok) return r;
  wsUndo.push({ from: r.before, to: r.after }); if (wsUndo.length > WS_UNDO_MAX) wsUndo.shift();
  wsRedo = []; refreshUndoBtns();
  const old = new Map(r.before.objects.map(o => [o.id, o])), wires = (p, id) => JSON.stringify(p.links.filter(l => l.dst === id).map(l => l.src + l.srcSlot + ">" + l.dstSlot).sort());
  const text = (p, o) => ((p.scripts || []).find(s => "Script:" + s.name === o.type) || {}).src;
  const cfg = (o) => JSON.stringify([o.name, o.expr || "", typeDef(o.type).slots.filter(s => s.dir === "config").map(s => o.slots[s.name])]);
  // an unwired input's value is a setting too; a wired one just shows its source
  const typed = (p, o) => JSON.stringify(typeDef(o.type).slots.filter(s => s.dir === "in" && !p.links.some(l => l.dst === o.id && l.dstSlot === s.name)).map(s => o.slots[s.name]));
  marks = new Map();
  for (const o of r.after.objects) {
    const w = old.get(o.id);
    if (!w) marks.set(o.id, "ai-new");
    else if (cfg(w) !== cfg(o) || text(r.before, w) !== text(r.after, o) || wires(r.before, o.id) !== wires(r.after, o.id) || typed(r.before, w) !== typed(r.after, o)) marks.set(o.id, "ai-chg");
  }
  if (marks.size === r.after.objects.length) marks.clear();        // a whole new sheet: nothing to point out
  redraw();
  const stage = canvas.parentElement, shown = nodes.filter(n => marks.has(n.id));
  const k = zoom(), inView = (n) => (n.x + NODE_W) * k > stage.scrollLeft && n.x * k < stage.scrollLeft + stage.clientWidth && (n.y + nodeHeight(n)) * k > stage.scrollTop && n.y * k < stage.scrollTop + stage.clientHeight;
  requestAnimationFrame(() => {                                    // after the canvas has its new size
    if (!marks.size) stage.scrollTo({ left: 0, top: 0 });
    else if (shown.length && !shown.some(inView)) stage.scrollTo({ left: Math.max(0, shown[0].x * k - 80), top: Math.max(0, shown[0].y * k - 80), behavior: "smooth" });
  });
  return r;
}

// Reverses that one change, even when other edits were made after it.
async function undoAiChange(r) {
  const i = wsUndo.findIndex(e => e.from === r.before && e.to === r.after);
  if (i >= 0) wsUndo.splice(i, 1);
  return wsReverse({ from: r.before, to: r.after }, "undo", wsRedo);
}

// ---------- AI panel (ai.js, loaded when first opened) ----------
let aiLoad = null, aiWaiting = [];
const openAi = () => loadAi(() => window.AI.toggle());
function loadAi(then) {
  if (window.AI) { then(); return; }
  aiWaiting = [then];                                       // only the latest wish
  if (aiLoad) return;
  aiLoad = document.createElement("script");
  aiLoad.src = "/ai.js";
  aiLoad.onload = () => { if (window.AI) for (const f of aiWaiting.splice(0)) f(); };
  aiLoad.onerror = () => { aiLoad.remove(); aiLoad = null; setStatus("could not load the AI panel; try again", "err", 4000); };
  document.body.appendChild(aiLoad);
}
if ($("btnAI")) $("btnAI").addEventListener("click", openAi);
if ($("btnAshrae")) $("btnAshrae").addEventListener("click", () => loadAi(() => window.AI.ashrae()));

// ---------- undo / redo (wiresheet; depth 2. The dashboard keeps its own buffer.) ----------
// A snapshot is the whole serialized sheet; undo/redo restore one with a single atomic
// bulk apply (the same path Restore uses). pushUndo() runs BEFORE each structural change
// (add/delete an object or link, paste, clear), so Ctrl+Z reverses the last two of them.
const WS_UNDO_MAX = 2;
let wsUndo = [], wsRedo = [];
const wsSnap = () => JSON.stringify(serialize());
function pushUndo() { wsUndo.push(wsSnap()); if (wsUndo.length > WS_UNDO_MAX) wsUndo.shift(); wsRedo = []; refreshUndoBtns(); }
// Restore a snapshot by applying only the DIFF via the lightweight /api/edit path.
// A full POST /api/program makes the device build a ~40 KB program_t (calloc), which
// OOMs on a heap-tight unit at steady state. The snapshots we take only ever add or
// remove whole objects and links (never edit an existing object's slots), so a diff
// of adds + removes restores them exactly while staying cheap.
async function wsRestore(json, label) {
  let t; try { t = JSON.parse(json); } catch (e) { return; }
  const curO = new Map(nodes.map(n => [n.id, n]));
  const tgtO = new Map((t.objects || []).map(o => [o.id, o]));
  const lk = l => l.src + ">" + l.srcSlot + ">" + l.dst + ">" + l.dstSlot;
  const curL = new Map(links.map(l => [lk(l), l]));
  const tgtL = new Map((t.links || []).map(l => [lk(l), l]));
  const ops = [];
  for (const [k, l] of curL) if (!tgtL.has(k)) ops.push({ op: "delLink", link: { dst: l.dst, dstSlot: l.dstSlot } });
  for (const [id] of curO) if (!tgtO.has(id)) ops.push({ op: "delObj", id });
  for (const [id, o] of tgtO) if (!curO.has(id)) ops.push({ op: "addObj", obj: { id: o.id, type: o.type, name: o.name, order: o.order, x: o.x, y: o.y, slots: o.slots, ...(o.expr ? { expr: o.expr } : {}) } });
  for (const [k, l] of tgtL) if (!curL.has(k)) ops.push({ op: "addLink", link: { src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot } });
  if ((Number(t.scan_ms) || 50) !== (Number($("scanMs").value) || 50)) ops.push({ op: "scan", ms: Number(t.scan_ms) || 50 });
  loadProgram(t);                                  // optimistic local model = the snapshot
  for (const op of ops) {
    const r = await apiEdit(op);
    if (!r.ok) { setStatus(label + " failed: " + r.error, "err", 5000); await resyncFromDevice(); refreshUndoBtns(); return; }
  }
  setStatus(label + " ✓", "ok", 1200);
  refreshUndoBtns();
}
// A change that also touches settings (the AI's) is undone by reversing exactly what it
// changed on whatever the device runs now; anything edited since stays as it is.
async function wsReverse(entry, label, back) {
  const r = await applyChange(entry.to, entry.from);
  if (!r.ok) { setStatus(label + " failed: " + r.error, "err", 5000); refreshUndoBtns(); return false; }
  back.push({ from: entry.to, to: entry.from }); if (back.length > WS_UNDO_MAX) back.shift();
  marks.clear(); redraw();
  setStatus(label + " ✓", "ok", 1200);
  refreshUndoBtns();
  return true;
}
async function wsDoUndo() {
  if (!wsUndo.length) { setStatus("nothing to undo", "", 1200); return; }
  if (typeof wsUndo[wsUndo.length - 1] === "object") return wsReverse(wsUndo.pop(), "undo", wsRedo);
  wsRedo.push(wsSnap()); if (wsRedo.length > WS_UNDO_MAX) wsRedo.shift();
  await wsRestore(wsUndo.pop(), "undo");
}
async function wsDoRedo() {
  if (!wsRedo.length) { setStatus("nothing to redo", "", 1200); return; }
  if (typeof wsRedo[wsRedo.length - 1] === "object") return wsReverse(wsRedo.pop(), "redo", wsUndo);
  wsUndo.push(wsSnap()); if (wsUndo.length > WS_UNDO_MAX) wsUndo.shift();
  await wsRestore(wsRedo.pop(), "redo");
}
// Toolbar/keyboard undo-redo routes to whichever view is active; each has its own buffer.
function doUndo() { if (currentView === "dashboard" && window.DASH && window.DASH.undo) window.DASH.undo(); else wsDoUndo(); }
function doRedo() { if (currentView === "dashboard" && window.DASH && window.DASH.redo) window.DASH.redo(); else wsDoRedo(); }
function refreshUndoBtns() {
  const u = $("btnUndo"), r = $("btnRedo"); if (!u || !r) return;
  let cu = wsUndo.length > 0, cr = wsRedo.length > 0;
  if (currentView === "dashboard" && window.DASH && window.DASH.undoState) { const s = window.DASH.undoState(); cu = s.canUndo; cr = s.canRedo; }
  u.disabled = !cu; r.disabled = !cr;
}
if ($("btnUndo")) $("btnUndo").addEventListener("click", doUndo);
if ($("btnRedo")) $("btnRedo").addEventListener("click", doRedo);

$("btnClear").addEventListener("click", async () => {
  if (!nodes.length || confirm("Clear the wiresheet? This stops and removes all logic on the device.")) {
    if (nodes.length) pushUndo();
    nodes = []; links = []; sel.clear(); nextId = 1; renderProps(); redraw();
    const r = await applyWholeProgram();
    setStatus(r.ok ? "cleared ✓" : ("clear failed: " + r.error), r.ok ? "ok" : "err", r.ok ? 2000 : 5000);
  }
});
$("scanMs").addEventListener("change", async () => {
  let v = Number($("scanMs").value); if (v < 10) v = 10; if (v > 60000) v = 60000; $("scanMs").value = v;
  const r = await apiEdit({ op: "scan", ms: v });
  setStatus(r.ok ? ("scan " + v + " ms ✓") : ("scan rejected: " + r.error), r.ok ? "ok" : "err", r.ok ? 1500 : 5000);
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
  const has = new Set((p.scripts || []).map(s => "Script:" + s.name)), known = (o) => isScript(o.type || "") ? has.has(o.type) : !!typeDef(o.type);
  for (const o of (p.objects || [])) {
    if (!known(o)) { issues.push((o.name || "?") + ": type '" + o.type + "' not on this " + META.chip); continue; }
    const sl = o.slots || {};
    if (!isScript(o.type) && "pin" in sl && sl.pin >= 0 && o.type !== "AnalogOutput") {  // AO pin is a DAC channel / inert, not a generic GPIO
      const ok = (o.type === "AnalogInput") ? adc.has(sl.pin) : dio.has(sl.pin);
      if (!ok) issues.push((o.name || "?") + ": GPIO" + sl.pin + " invalid on this " + META.chip);
    }
  }
  const src = (p.meta && p.meta.chip) || "?";
  const srcVer = (p.meta && p.meta.version) ? " v" + p.meta.version : "";
  let msg = "Restore this logic (saved from " + src + srcVer + ") onto this " +
    META.chip + " v" + (META.version || "?") + "?";
  if (issues.length) msg += "\n\nNot supported here:\n- " + issues.slice(0, 12).join("\n- ") +
    (issues.length > 12 ? "\n…and " + (issues.length - 12) + " more" : "") + "\n\nLoad anyway (unsupported objects are dropped)?";
  if (!confirm(msg)) return;
  const ids = new Set((p.objects || []).filter(known).map(o => o.id));
  const prog = { scan_ms: p.scan_ms || 50, scripts: p.scripts || [], objects: (p.objects || []).filter(known), links: (p.links || []).filter(l => ids.has(l.src) && ids.has(l.dst)) };
  (async () => {
    const r = await applyWholeProgram(prog);
    setStatus(r.ok ? (issues.length ? ("restored, " + issues.length + " issue(s)") : "restored ✓") : ("restore failed: " + r.error),
              (r.ok && !issues.length) ? "ok" : "err", 5000);
    resyncFromDevice();                 // the sheet shows what the device runs
  })();
  if (p.dashboard) ensureDashboard().then(() => { if (window.DASH && window.DASH.load) window.DASH.load(p.dashboard); });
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
// A design-time asset owned by the browser (localStorage, so one for each address), not
// by the device. Export/Import moves it between machines. No firmware state.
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
    nodes: ns.map(n => ({ id: n.id, type: n.type, name: n.name, x: n.x, y: n.y, vals: n.vals, ...(n.expr ? { expr: n.expr } : {}) })),
    links: ls.map(l => ({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot })),
    scripts: Object.fromEntries(ns.filter(n => isScript(n.type)).map(n => [typeLabel(n.type), scripts.get(typeLabel(n.type))])),
  }));
}
function saveSelectionAsGroup() {
  if (!sel.size) { setStatus("select objects first", "err", 3000); return; }
  const name = (prompt("Group name:") || "").trim();
  if (!name) return;
  const lib = loadUserLib(), cap = captureGroup();
  const grp = { name, savedAt: new Date().toISOString(),
                chip: (META && META.chip) || "?", fwVersion: (META && META.version) || "",
                nodes: cap.nodes, links: cap.links, scripts: cap.scripts };
  const i = lib.groups.findIndex(g => g.name === name);
  if (i >= 0) { if (!confirm("A group named \"" + name + "\" exists. Overwrite it?")) return; lib.groups[i] = grp; }
  else lib.groups.push(grp);
  if (saveUserLib(lib)) { renderUserLib(); setStatus("saved \"" + name + "\" (" + cap.nodes.length + " obj / " + cap.links.length + " links)", "ok", 3000); }
}
// Stamp a saved group onto the sheet at (originX, originY) = the group's top-left.
// Every check is done BEFORE anything is placed (no incomplete paste); relative
// positions are preserved by translating the whole cluster as a rigid unit.
async function instantiateGroup(grp, originX, originY) {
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
  const missing = [...new Set(grp.nodes.map(n => n.type).filter(t => !typeDef(t) && !(isScript(t) && grp.scripts && grp.scripts[typeLabel(t)])))];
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
  const as = await bringScripts(grp.scripts);
  if (!as) return;
  const ok = stampCluster(grp.nodes.map(n => ({ ...n, type: as.get(n.type) || n.type })), links0, (n) => ({ x: originX + (n.x - minX), y: originY + (n.y - minY) }));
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
                      nodes: g.nodes, links: Array.isArray(g.links) ? g.links : [], scripts: g.scripts || {} });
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
    // nosemgrep: insecure-innerhtml -- Our own drawings.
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
    d.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/group", String(idx)); e.dataTransfer.effectAllowed = "copy"; });
    d.addEventListener("dblclick", (e) => { if (e.target === x) return; renameGroup(idx); });
    x.addEventListener("click", (e) => { e.stopPropagation(); deleteGroup(idx); });
    body.appendChild(d);
  });
  host.appendChild(sec);
}

// ---------- load ----------
function loadProgram(p) {
  nodes = []; links = [];
  $("scanMs").value = p.scan_ms || 50;
  for (const o of (p.objects || [])) {
    if (!typeDef(o.type)) continue;
    const n = { id: o.id, type: o.type, name: o.name || o.type, order: o.order || 0,
                x: o.x || 20, y: o.y || 20, vals: {}, expr: o.expr || "" };
    typeDef(o.type).slots.forEach(s => { if (s.dir !== "out") {
      const v = o.slots ? o.slots[s.name] : undefined;
      n.vals[s.name] = (v !== undefined) ? v : (s.type === "bool" ? (s.def !== 0) : s.def);
    }});
    nodes.push(n);
  }
  for (const l of (p.links || [])) links.push({ src: l.src, srcSlot: l.srcSlot, dst: l.dst, dstSlot: l.dstSlot });
  nextId = nodes.reduce((m, n) => Math.max(m, n.id), 0) + 1;
  sel.clear(); renderProps(); redraw();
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
    refreshUndoBtns();                    // reflect the dashboard's own undo buffer
  });
  // redraw the canvas and refresh the property panel so any slot a dashboard
  // widget changed while we were away shows its current value on return.
  if (v === "wiresheet") { redraw(); renderProps(); }
  applyMinimap();                         // hide on dashboard, restore on wiresheet
  refreshUndoBtns();                      // enable/disable undo-redo for the active view
}
// ---------- light / dark and text size (both remembered in this browser) ----------
function initLook() {
  const root = document.documentElement, size = $("textSize");
  const keep = (k, v) => { try { localStorage.setItem(k, v); } catch (e) {} };
  $("btnTheme").addEventListener("click", () => {
    const dash = currentView === "dashboard";
    const now = (dash ? $("dashStage") : root).dataset.theme === "light" ? "dark" : "light";
    root.dataset.theme = now; keep("eng_theme", now);
    if (window.DASH) window.DASH.theme(dash ? now : "");
  });
  size.value = String(zoom());
  size.addEventListener("change", () => {
    const stage = canvas.parentElement, was = zoom();       // keep the middle of the view in the middle
    const x = (stage.scrollLeft + stage.clientWidth / 2) / was, y = (stage.scrollTop + stage.clientHeight / 2) / was;
    root.style.setProperty("--fs", size.value); keep("eng_textsize", size.value);
    if (currentView !== "wiresheet") return;                // setView draws the sheet again
    redraw();
    stage.scrollLeft = x * zoom() - stage.clientWidth / 2; stage.scrollTop = y * zoom() - stage.clientHeight / 2;
    updateMinimapView();
  });
}
function initViewSwitch() {
  document.querySelectorAll("#viewSwitch .seg").forEach(b =>
    b.addEventListener("click", () => setView(b.dataset.v)));
  let last = "wiresheet";
  try { last = localStorage.getItem("eng_view") || "wiresheet"; } catch (e) {}
  setView(last);
}

// ---------- peer units (v1.6.0 network data sharing) ----------
// Read/write a slot on ANOTHER ESP_Engine unit over HTTP. Used by both the
// wiresheet (RemoteInput/RemoteOutput panels) and the dashboard. The manual-IP
// list lives on THIS device (NVS, /api/peers) so it's entered once and shared by
// both views. Peer meta/program are cached briefly so clicking through the
// pickers doesn't hammer the peer.
const peerCache = new Map();   // ip -> { meta, metaAt, prog, progAt }
function pcell(ip) { let c = peerCache.get(ip); if (!c) { c = {}; peerCache.set(ip, c); } return c; }

async function peerListPeers() {
  try { const r = await fetch("/api/peers"); if (r.ok) return await r.json(); } catch (e) {}
  return [];
}
async function peerAdd(ip, name) {
  try { const r = await fetch("/api/peers", { method: "POST", headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ op: "add", ip, name: name || "" }) });
    return r.ok && (await r.json()).ok; } catch (e) { return false; }
}
async function peerDel(ip) {
  try { const r = await fetch("/api/peers", { method: "POST", headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ op: "del", ip }) });
    return r.ok && (await r.json()).ok; } catch (e) { return false; }
}
async function peerMeta(ip) {
  const c = pcell(ip), now = Date.now();
  if (c.meta && now - c.metaAt < 15000) return c.meta;
  try {
    const r = await fetch("http://" + ip + "/api/meta");
    if (r.ok) {
      const m = await r.json(), s = await fetch("http://" + ip + "/api/scripts").then(x => x.ok ? x.json() : []).catch(() => []);
      m.types = (m.types || []).concat(s.map(x => ({ name: "Script:" + x.name, category: "control", slots: x.slots })));
      c.meta = m; c.metaAt = now;
    }
  } catch (e) {}
  return c.meta || null;
}
async function peerProgram(ip) {
  const c = pcell(ip), now = Date.now();
  if (c.prog && now - c.progAt < 8000) return c.prog;
  try { const r = await fetch("http://" + ip + "/api/program"); if (r.ok) { c.prog = await r.json(); c.progAt = now; } } catch (e) {}
  return c.prog || null;
}
async function peerSlotval(ip, id, idx, slot) {
  let u = "http://" + ip + "/api/slotval?id=" + encodeURIComponent(id);
  if (idx != null && idx >= 0) u += "&idx=" + idx;
  else if (slot)              u += "&slot=" + encodeURIComponent(slot);
  try { const r = await fetch(u); if (r.ok) return await r.json(); } catch (e) {}
  return null;
}
// WRITE a peer slot by RELAYING through THIS device (same-origin): the browser
// makes no cross-origin request and the peer only ever talks to this unit (Phase 2).
async function peerWrite(ip, id, idx, value) {
  try {
    const r = await fetch("/api/peerwrite", { method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ ip, id, idx, value }) });
    return r.ok && (await r.json()).ok;
  } catch (e) { return false; }
}
// Tell THIS device which peer slots the dashboard needs; it subscribes to those
// peers (one WS each) and mirrors their live values onto its own /ws, so the
// dashboard reads them same-origin instead of polling peers. list = [{ip,id,idx}].
async function setPeerSubs(list) {
  try {
    const r = await fetch("/api/peersubs", { method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ subs: list || [] }) });
    return r.ok;
  } catch (e) { return false; }
}
// Slots a peer object offers for a mode ("read" | "write"); write lists only the
// settable (config/in) slots. Returns [{idx,name,dir,type}] (idx = slot position).
function peerSlotsFor(meta, typeName, mode, valType) {
  if (!meta) return [];
  const td = (meta.types || []).find(t => t.name === typeName);
  if (!td) return [];
  return td.slots.map((s, i) => ({ idx: i, name: s.name, dir: s.dir, type: s.type }))
    .filter(s => mode === "write" ? (s.dir === "config" || s.dir === "in") : true)
    .filter(s => !valType || s.type === valType);   // binary variants -> bool, analog -> float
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
  isProgrammed:() => true,   // every wiresheet object is applied live now
  slotWrite:   (id, slot, value) => { syncVal(id, slot, value); liveSet(id, slot, value); },
  setExpr:     (id, expr) => liveSetExpr(id, expr),
  onLive:      (cb) => liveSubs.add(cb),
  offLive:     (cb) => liveSubs.delete(cb),
  onReady:     (cb) => { if (META) { try { cb(); } catch (e) {} } else readySubs.add(cb); },
  setView:     (v) => setView(v),
  getView:     () => currentView,
  // peer helpers (shared with the dashboard's remote-bind UI)
  listPeers:   () => peerListPeers(),
  addPeer:     (ip, name) => peerAdd(ip, name),
  delPeer:     (ip) => peerDel(ip),
  peerMeta:    (ip) => peerMeta(ip),
  peerProgram: (ip) => peerProgram(ip),
  peerSlotval: (ip, id, idx, slot) => peerSlotval(ip, id, idx, slot),
  peerWrite:   (ip, id, idx, v) => peerWrite(ip, id, idx, v),
  setPeerSubs: (list) => setPeerSubs(list),
  peerSlotsFor:(meta, typeName, mode, valType) => peerSlotsFor(meta, typeName, mode, valType),
  applyAiChange:(from, to) => applyAiChange(from, to),
  mergeProgram,
  // the script editor (ide.js)
  scripts:     () => scripts,
  links:       () => links,
  loadAi,
  showObject:  (name) => {
    const n = nodes.find(x => x.name === name); if (!n) return;
    selLink = null; selectOnly(n.id); renderProps();
    stage.scrollTo({ left: Math.max(0, n.x * zoom() - 120), top: Math.max(0, n.y * zoom() - 120), behavior: "smooth" });
  },
  askScript:   (name, ask) => (name ? openScript(name, 0, ask) : newScriptHere(ask)),
  scanMs:      () => Number($("scanMs").value) || 50,
  saveScript:  (name, src, rename) => saveScript(name, src, rename),
  undoAiChange:(r) => undoAiChange(r),
  status:      (text, kind, ms) => setStatus(text, kind, ms),
  refreshUndo: () => refreshUndoBtns(),   // dashboard tells us to re-evaluate the undo-redo buttons
  login:       () => promptForToken(),    // open the token box (toolbar lock button)
  hasToken:    () => !!authToken,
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
  for (const b of ["btnAI", "btnAshrae"]) if ($(b)) $(b).hidden = !META.ai;            // firmware built with the AI panel
  renderLibrary();
  initLibSplit();
  initMinimap();
  const p = await fetchJSON("/api/program", 3);
  if (p) { await syncScripts(p); loadProgram(p); } else redraw();
  openLive();
  for (const cb of readySubs) { try { cb(); } catch (e) {} }
  readySubs.clear();
  initLook();
  initViewSwitch();
  setTimeout(ensureDashboard, 1500);      // warm dashboard.js once the load burst is over
}
// Meta drives the whole UI. The device can briefly answer /api/meta with an empty
// {} (a large response built under heap pressure), which is HTTP-200 valid JSON but
// has no types -- accepting it blanks the library. So require a non-empty types[]
// and keep retrying until a complete meta arrives.
async function fetchMeta(tries) {
  for (let i = 0; i < tries; i++) {
    const m = await fetchJSON("/api/meta", 1);
    if (m && Array.isArray(m.types) && m.types.length) return m;
    await new Promise(r => setTimeout(r, 600));
  }
  return null;
}
async function init() {
  META = await fetchMeta(6);
  if (META) { finishInit(); return; }
  setStatus("cannot reach device API — retrying…", "err");
  const t = setInterval(async () => {
    const m = await fetchMeta(1);
    if (m) { META = m; clearInterval(t); setStatus("", ""); finishInit(); }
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
