// dashboard.js - ESP_Engine operator dashboard (modern IoT control panel).
// A second browser view over the same device: widgets bind to wiresheet object
// slots, read live over /ws (via window.ENG), and write via /api/slot. The layout
// persists on the device (/api/dashboard). Dependency-free: inline SVG + CSS only.
"use strict";
(function () {
  const SVGNS = "http://www.w3.org/2000/svg";
  const $ = (id) => document.getElementById(id);
  const mk = (tag, cls, parent) => { const e = document.createElement(tag); if (cls) e.className = cls; if (parent) parent.appendChild(e); return e; };
  const sv = (tag, attrs, parent) => { const e = document.createElementNS(SVGNS, tag); for (const k in attrs) e.setAttribute(k, attrs[k]); if (parent) parent.appendChild(e); return e; };
  const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
  const num = (v, d) => { const n = Number(v); return isFinite(n) ? n : (d || 0); };
  const fmt = (v, dp) => { const n = Number(v); if (!isFinite(n)) return "0"; const f = dp == null ? 2 : dp; const m = Math.pow(10, f); return (Math.round(n * m) / m).toString(); };

  // ---------- state ----------
  let model = { theme: "dark", widgets: [] };
  let loaded = false, design = false, selId = null, dirty = false, nextId = 1;
  const liveCache = {};                 // "obj/slot" -> latest value
  const grid = () => $("dashGrid");

  // Cache key. A remote (peer) bind is namespaced by IP so it never collides with
  // a local object of the same id: "@<ip>/<id>/<idx>"; local stays "<id>/<slot>".
  const key = (b) => !b ? "" : (b.peer ? ("@" + b.peer.ip + "/" + b.obj + "/" + (b.idx != null ? b.idx : b.slot)) : (b.obj + "/" + b.slot));
  const nodeType = (id) => { const n = ENG.nodeById(id); return n ? n.type : null; };
  const slotType = (id, slot) => { const t = nodeType(id); const sd = t && ENG.slotDef(t, slot); return sd ? sd.type : null; };
  const slotDir  = (id, slot) => { const t = nodeType(id); const sd = t && ENG.slotDef(t, slot); return sd ? sd.dir : null; };
  // Type/writability of a bind, local OR remote (remote carries rtype/rdir, captured
  // from the peer's meta when the slot was picked).
  const bindType = (b) => !b ? null : (b.peer ? (b.rtype || "float") : slotType(b.obj, b.slot));
  const canWrite = (b) => !b ? false : (b.peer ? (!!b.rdir && b.rdir !== "out") : slotDir(b.obj, b.slot) !== "out");
  const liveVal  = (b) => (b && liveCache[key(b)] !== undefined) ? liveCache[key(b)] : undefined;
  // Write a slot AND optimistically reflect it in liveCache. The /ws live stream
  // only carries in/out slots, so config slots (pin, setpoints, enable…) never
  // echo back — without this the per-frame live fan-out would immediately bounce
  // the widget back to the stale cached value. For in slots the real echo then
  // confirms (or corrects) it a frame later. A remote bind writes cross-origin to
  // the peer's /api/slot (by index); the next poll confirms it.
  const writeSlot = (b, v) => {
    if (!b) return;
    if (b.peer) ENG.peerWrite(b.peer.ip, b.obj, b.idx, v);
    else        ENG.slotWrite(b.obj, b.slot, v);
    liveCache[key(b)] = v;
  };

  // ---------- inline-SVG icon set ----------
  // Same 24-grid / 2px-stroke / round style as the wiresheet toolbar icons so
  // the whole app (wiresheet + dashboard + design) reads as one icon family.
  function icon(type, cls) {
    const paths = {
      label:     ["M6 7h12", "M12 7v10"],
      slider:    ["M4 14h16", "M9 14a3 3 0 1 0 6 0 3 3 0 1 0 -6 0"],
      gauge:     ["M4 16a8 8 0 0 1 16 0", "M12 16l5-4"],
      chart:     ["M3 17l5-6 4 3 5-8 4 5"],
      toggle:    ["M7 9h10a3 3 0 0 1 0 6H7a3 3 0 0 1 0 -6z", "M17 10a2 2 0 1 0 0 4 2 2 0 1 0 0 -4z"],
      editlabel: ["M5 15l8-8 3 3-8 8H5z", "M5 18h6"],
      dropdown:  ["M6 10l6 6 6-6"],
    }[type] || ["M4 12h16"];
    const s = sv("svg", { width: 18, height: 18, viewBox: "0 0 24 24", fill: "none", stroke: "currentColor", "stroke-width": 2, "stroke-linecap": "round", "stroke-linejoin": "round" });
    if (cls) s.setAttribute("class", cls);
    paths.forEach(d => sv("path", { d }, s));
    return s;
  }

  // ====================================================================
  // widget type registry
  // Each type: { label, accept(["float"]/["bool"]/null), multi, defaults(),
  //   make(body, w) -> fn update(v) | null, config(panel, w, repaint, rebuild) }
  // ====================================================================
  const TYPES = {};

  // ---- Text Label (static, no binding) ----
  TYPES.label = {
    label: "Text Label", accept: null,
    defaults: () => ({ title: "", span: 3, style: { text: "Label", size: 22, color: "", weight: "700", italic: false, align: "left" } }),
    make(body, w) {
      const d = mk("div", "", body); const s = w.style;
      d.textContent = s.text || "Label";
      d.style.fontSize = "calc(" + (Number(s.size) || 22) + "px*var(--fs))";
      d.style.fontWeight = s.weight || "700";
      d.style.fontStyle = s.italic ? "italic" : "normal";
      d.style.textAlign = s.align || "left";
      if (s.color) d.style.color = s.color;
      return null;
    },
    config(p, w, repaint) {
      const s = w.style;
      addField(p, "text", "Text", () => { const t = mk("textarea", "", p); t.rows = 2; t.value = s.text || ""; t.oninput = () => { s.text = t.value; repaint(); }; return t; });
      numField(p, "Font size (px)", s.size, 8, 120, v => { s.size = v; repaint(); });
      const r = mk("div", "row", p);
      selField(r, "Weight", ["400", "600", "700"], s.weight, v => { s.weight = v; repaint(); });
      selField(r, "Align", ["left", "center", "right"], s.align, v => { s.align = v; repaint(); });
      colorField(p, "Color", s.color, v => { s.color = v; repaint(); });
      chkField(p, "Italic", s.italic, v => { s.italic = v; repaint(); });
    }
  };

  // ---- Slider (analog, writable) ----
  TYPES.slider = {
    label: "Slider", accept: ["float"],
    defaults: () => ({ title: "Slider", span: 4, bind: null, cfg: { min: 0, max: 100, step: 1 } }),
    make(body, w) {
      const c = w.cfg, wr = canWrite(w.bind);
      const val = mk("div", "", body); val.innerHTML = `<span class="dw-val">0</span>`;
      const valEl = val.querySelector(".dw-val");
      const s = mk("input", "dw-slider", body); s.type = "range";
      s.min = c.min; s.max = c.max; s.step = c.step || "any"; s.disabled = !wr || !w.bind;
      let dragging = false;
      const paint = (v) => {
        const f = clamp((v - c.min) / ((c.max - c.min) || 1), 0, 1);
        s.style.setProperty("--pct", (f * 100).toFixed(1) + "%");
        valEl.textContent = fmt(v);
      };
      s.oninput = () => { dragging = true; paint(num(s.value)); };
      s.onchange = () => { dragging = false; if (w.bind && wr) writeSlot(w.bind, num(s.value)); };
      paint(num(s.value) || c.min);
      return (v) => { if (dragging) return; s.value = v; paint(num(v)); };
    },
    config(p, w, repaint) {
      const c = w.cfg; const r = mk("div", "row", p);
      numField(r, "Min", c.min, null, null, v => { c.min = v; repaint(); });
      numField(r, "Max", c.max, null, null, v => { c.max = v; repaint(); });
      numField(p, "Step", c.step, 0, null, v => { c.step = v; repaint(); });
    }
  };

  // ---- Gauge (analog, display) ----
  TYPES.gauge = {
    label: "Gauge", accept: ["float"],
    defaults: () => ({ title: "Gauge", span: 3, h: 160, bind: null, cfg: { min: 0, max: 100, unit: "", style: "radial", t1: 60, t2: 85 } }),
    make(body, w) {
      const c = w.cfg;
      const svg = sv("svg", { class: "dw-gauge", viewBox: "0 0 200 140", width: "100%", preserveAspectRatio: "xMidYMid meet" }, body);
      const col = (f) => { const v = c.min + f * (c.max - c.min); return v >= c.t2 ? "var(--d-bad)" : v >= c.t1 ? "var(--d-warn)" : "var(--d-good)"; };
      const polar = (cx, cy, r, deg) => { const a = (deg - 90) * Math.PI / 180; return [cx + r * Math.cos(a), cy + r * Math.sin(a)]; };
      const arc = (cx, cy, r, a0, a1) => { const [x0, y0] = polar(cx, cy, r, a0), [x1, y1] = polar(cx, cy, r, a1); const lg = (a1 - a0) > 180 ? 1 : 0; return `M ${x0} ${y0} A ${r} ${r} 0 ${lg} 1 ${x1} ${y1}`; };
      const draw = (v) => {
        svg.textContent = "";
        const f = clamp((v - c.min) / ((c.max - c.min) || 1), 0, 1);
        if (c.style === "linear") {
          sv("rect", { x: 20, y: 60, width: 160, height: 18, rx: 9, fill: "var(--d-card2)" }, svg);
          sv("rect", { x: 20, y: 60, width: Math.max(0.1, 160 * f), height: 18, rx: 9, fill: col(f) }, svg);
        } else {
          const a0 = c.style === "half" ? 180 : 135, sweep = c.style === "half" ? 180 : 270;
          sv("path", { d: arc(100, 100, 70, a0, a0 + sweep), fill: "none", stroke: "var(--d-card2)", "stroke-width": 14, "stroke-linecap": "round" }, svg);
          sv("path", { d: arc(100, 100, 70, a0, a0 + sweep * f), fill: "none", stroke: col(f), "stroke-width": 14, "stroke-linecap": "round" }, svg);
        }
        const t = sv("text", { class: "v", x: 100, y: c.style === "linear" ? 45 : 100, "text-anchor": "middle", "font-size": 30, "font-weight": 700 }, svg);
        t.textContent = fmt(v);
        if (c.unit) { const u = sv("text", { class: "u", x: 100, y: c.style === "linear" ? 45 : 122, "text-anchor": "middle", "font-size": 13 }, svg); u.textContent = c.unit; }
      };
      draw(num(liveVal(w.bind)) || c.min);
      return (v) => draw(num(v));
    },
    config(p, w, repaint) {
      const c = w.cfg; const r = mk("div", "row", p);
      numField(r, "Min", c.min, null, null, v => { c.min = v; repaint(); });
      numField(r, "Max", c.max, null, null, v => { c.max = v; repaint(); });
      textField(p, "Unit", c.unit, v => { c.unit = v; repaint(); });
      selField(p, "Style", ["radial", "half", "linear"], c.style, v => { c.style = v; repaint(); });
      const r2 = mk("div", "row", p);
      numField(r2, "Warn ≥", c.t1, null, null, v => { c.t1 = v; repaint(); });
      numField(r2, "Bad ≥", c.t2, null, null, v => { c.t2 = v; repaint(); });
    }
  };

  // ---- Chart (up to 4 series, live browser ring buffer) ----
  const CH_COLORS = ["#4ea1ff", "#36d67a", "#ffc24b", "#ff5d6c"];
  TYPES.chart = {
    label: "Chart", accept: ["float"], multi: true,
    defaults: () => ({ title: "Chart", span: 6, h: 210, series: [], cfg: { window: 120, ymin: null, ymax: null } }),
    make(body, w) {
      const c = w.cfg;
      if (!w._buf) w._buf = [];
      const svg = sv("svg", { class: "dw-chart", viewBox: "0 0 300 150", width: "100%", preserveAspectRatio: "none", style: "min-height:120px" }, body);
      const leg = mk("div", "dw-legend", body);
      // nosemgrep: insecure-innerhtml -- A colour from our own list.
      (w.series || []).forEach((s, i) => { const sp = mk("span", "", leg); sp.innerHTML = `<i style="background:${CH_COLORS[i]}"></i>`; sp.appendChild(document.createTextNode(seriesLabel(s))); });
      const redraw = () => {
        svg.textContent = "";
        const series = w.series || [];
        let lo = c.ymin, hi = c.ymax;
        if (lo == null || hi == null) {
          let mn = Infinity, mx = -Infinity;
          for (const buf of w._buf) for (const v of buf) { if (v < mn) mn = v; if (v > mx) mx = v; }
          if (!isFinite(mn)) { mn = 0; mx = 1; }
          if (mn === mx) { mn -= 1; mx += 1; }
          if (lo == null) lo = mn; if (hi == null) hi = mx;
        }
        const W = 300, H = 150, pad = 6;
        for (let g = 0; g <= 2; g++) { const y = pad + (H - 2 * pad) * g / 2; sv("line", { x1: 0, y1: y, x2: W, y2: y, stroke: "var(--d-line)", "stroke-width": 0.6 }, svg); }
        series.forEach((s, i) => {
          const buf = w._buf[i] || []; if (buf.length < 2) return;
          const n = c.window || 120;
          const pts = buf.map((v, j) => { const x = W * (j / (n - 1)); const f = clamp((v - lo) / ((hi - lo) || 1), 0, 1); return x.toFixed(1) + "," + (pad + (H - 2 * pad) * (1 - f)).toFixed(1); }).join(" ");
          sv("polyline", { points: pts, fill: "none", stroke: CH_COLORS[i], "stroke-width": 1.8, "stroke-linejoin": "round" }, svg);
        });
      };
      w._tick = () => {
        const n = c.window || 120;
        (w.series || []).forEach((s, i) => {
          if (!w._buf[i]) w._buf[i] = [];
          const v = liveCache[key(s)];
          if (v !== undefined) { w._buf[i].push(num(v)); while (w._buf[i].length > n) w._buf[i].shift(); }
        });
        redraw();
      };
      redraw();
      return null;
    },
    config(p, w, repaint, rebuild) {
      const c = w.cfg;
      mk("label", "", p).textContent = "Series (up to 4)";
      (w.series || []).forEach((s, i) => {
        const row = mk("div", "srow", p);
        bindPicker(row, s, ["float"], () => { w._buf = []; repaint(); });
        const del = mk("button", "", row); del.textContent = "✕"; del.style.flex = "0 0 32px";
        del.onclick = () => { w.series.splice(i, 1); w._buf = []; rebuild(); };
      });
      if ((w.series || []).length < 4) {
        const add = mk("button", "", p); add.textContent = "+ add series"; add.style.width = "100%"; add.style.marginTop = "6px";
        add.onclick = () => { (w.series = w.series || []).push({ obj: null, slot: null }); rebuild(); };
      }
      const r = mk("div", "row", p);
      numField(r, "Window (samples)", c.window, 10, 1000, v => { c.window = v; w._buf = []; repaint(); });
      const r2 = mk("div", "row", p);
      numField(r2, "Y min (blank=auto)", c.ymin, null, null, v => { c.ymin = (v === "" || v == null || isNaN(v)) ? null : v; repaint(); }, true);
      numField(r2, "Y max (blank=auto)", c.ymax, null, null, v => { c.ymax = (v === "" || v == null || isNaN(v)) ? null : v; repaint(); }, true);
    }
  };

  // ---- Toggle (bool, writable) ----
  TYPES.toggle = {
    label: "Toggle", accept: ["bool"],
    defaults: () => ({ title: "Toggle", span: 2, bind: null, style: { kind: "switch" } }),
    make(body, w) {
      const wr = canWrite(w.bind) && !!w.bind;
      const row = mk("div", "dw-row", body);
      let el, kind = (w.style && w.style.kind) || "switch";
      const set = (on) => {
        if (kind === "button") { el.classList.toggle("on", on); el.textContent = on ? "ON" : "OFF"; }
        else el.classList.toggle("on", on);
      };
      if (kind === "button") { el = mk("button", "dw-btn", row); el.textContent = "OFF"; }
      else if (kind === "led") { el = mk("div", "dw-led", row); }
      else { el = mk("div", "dw-sw off", row); }
      const txt = mk("span", "dw-val", row); txt.style.fontSize = "calc(16px*var(--fs))";
      const reflect = (on) => { set(on); txt.textContent = on ? "ON" : "OFF"; };
      el.onclick = () => { if (!wr) return; const cur = !!liveCache[key(w.bind)]; writeSlot(w.bind, !cur); reflect(!cur); };
      if (!wr) el.style.cursor = "default";
      reflect(!!liveVal(w.bind));
      return (v) => reflect(v === true || v === 1 || v === "true");
    },
    config(p, w, repaint) {
      selField(p, "Style", ["switch", "led", "button"], (w.style || {}).kind, v => { (w.style = w.style || {}).kind = v; repaint(); });
    }
  };

  // ---- Editable label (numeric/bool, writable) ----
  TYPES.editlabel = {
    label: "Editable Value", accept: ["float", "bool"],
    defaults: () => ({ title: "Value", span: 3, bind: null, cfg: { unit: "", dp: 2 } }),
    make(body, w) {
      const c = w.cfg, wr = canWrite(w.bind) && !!w.bind;
      const row = mk("div", "dw-row", body);
      const d = mk("div", "dw-edit", row); d.textContent = "0";
      if (c.unit) { const u = mk("span", "dw-unit", row); u.textContent = c.unit; }
      let cur = 0;
      const show = (v) => { cur = v; d.textContent = (bindType(w.bind) === "bool") ? (v ? "ON" : "OFF") : fmt(v, c.dp); };
      if (wr) d.onclick = () => {
        if (design) return;
        const inp = mk("input", "dw-editin"); inp.value = (typeof cur === "boolean") ? (cur ? 1 : 0) : fmt(cur, c.dp);
        d.replaceWith(inp); inp.focus(); inp.select();
        const commit = () => { const v = num(inp.value, cur); writeSlot(w.bind, v); inp.replaceWith(d); show(v); };
        inp.onblur = commit; inp.onkeydown = (e) => { if (e.key === "Enter") inp.blur(); if (e.key === "Escape") { inp.replaceWith(d); } };
      };
      show(liveVal(w.bind) !== undefined ? liveVal(w.bind) : 0);
      return (v) => show(v);
    },
    config(p, w, repaint) {
      const c = w.cfg; textField(p, "Unit", c.unit, v => { c.unit = v; repaint(); });
      numField(p, "Decimals", c.dp, 0, 6, v => { c.dp = v; repaint(); });
    }
  };

  // ---- Dropdown (bool/numeric choices or pins, writable) ----
  TYPES.dropdown = {
    label: "Dropdown", accept: ["bool", "float"],
    defaults: () => ({ title: "Select", span: 3, bind: null, cfg: { mode: "auto", choices: [{ v: 0, label: "Off" }, { v: 1, label: "On" }] } }),
    make(body, w) {
      const wr = canWrite(w.bind) && !!w.bind;
      const sel = mk("select", "dw-select", body); sel.disabled = !wr;
      const opts = choiceList(w);
      opts.forEach(o => { const op = mk("option", "", sel); op.value = o.v; op.textContent = o.label; });
      sel.onchange = () => { if (wr) writeSlot(w.bind, num(sel.value)); };
      const show = (v) => { sel.value = String(num(v)); };
      show(liveVal(w.bind) !== undefined ? liveVal(w.bind) : (opts[0] ? opts[0].v : 0));
      return (v) => show(v === true ? 1 : v === false ? 0 : v);
    },
    config(p, w, repaint, rebuild) {
      const c = w.cfg;
      selField(p, "Choices from", ["auto", "choices", "bool", "pins"], c.mode || "auto", v => { c.mode = v; rebuild(); });
      const resolved = resolveMode(w);
      if ((c.mode || "auto") === "auto") {
        const slot = w.bind && w.bind.slot;
        const det = !slot ? "bind a slot to detect its choices"
          : resolved === "pins" ? "this chip's GPIO pins (from the bound pin slot)"
          : resolved === "bool" ? "Off / On (boolean slot)"
          : "the manual choices below";
        mk("div", "seghint", p).textContent = "Auto — " + det + ".";
        if (resolved !== "choices") return;     // pins/bool need no manual list
      } else if (c.mode === "pins") { mk("div", "seghint", p).textContent = "Uses this chip's valid GPIOs (bind to a pin slot)."; return; }
      else if (c.mode === "bool") { mk("div", "seghint", p).textContent = "Fixed Off / On."; return; }
      mk("label", "", p).textContent = "Choices (value → label)";
      (c.choices || []).forEach((ch, i) => {
        const row = mk("div", "row", p);
        const nv = mk("input", "", row); nv.type = "number"; nv.value = ch.v; nv.style.flex = "0 0 80px"; nv.oninput = () => { ch.v = num(nv.value); repaint(); };
        const nl = mk("input", "", row); nl.value = ch.label; nl.oninput = () => { ch.label = nl.value; repaint(); };
        const del = mk("button", "", row); del.textContent = "✕"; del.style.flex = "0 0 32px"; del.onclick = () => { c.choices.splice(i, 1); rebuild(); };
      });
      const add = mk("button", "", p); add.textContent = "+ add choice"; add.style.width = "100%"; add.style.marginTop = "6px";
      add.onclick = () => { (c.choices = c.choices || []).push({ v: 0, label: "Item" }); rebuild(); };
    }
  };

  // "auto" resolves the choice source from the bound slot: a pin slot -> this
  // chip's GPIO list, a boolean slot -> Off/On, otherwise the manual choices.
  function resolveMode(w) {
    const mode = (w.cfg && w.cfg.mode) || "auto";
    if (mode !== "auto") return mode;
    const b = w.bind;
    if (!b) return "choices";
    if (!b.peer && b.slot === "pin") return "pins";   // pin GPIO list is local-only
    if (bindType(b) === "bool") return "bool";
    return "choices";
  }
  function choiceList(w) {
    const c = w.cfg;
    const resolved = resolveMode(w);
    if (resolved === "bool") return [{ v: 0, label: "Off" }, { v: 1, label: "On" }];
    if (resolved === "pins") {
      const m = ENG.meta() || {}; const t = w.bind && nodeType(w.bind.obj);
      const pins = (t === "AnalogInput" ? m.adcPins : m.dioPins) || [];
      return [{ v: -1, label: "(none)" }].concat(pins.map(p => ({ v: p, label: "GPIO" + p })));
    }
    return (c.choices || []).map(ch => ({ v: ch.v, label: ch.label }));
  }
  function seriesLabel(s) {
    if (!s || s.obj == null) return "(unbound)";
    if (s.peer) return (s.peer.name || s.peer.ip) + "." + (s.slot || "?");
    const n = ENG.nodeById(s.obj); return (n ? n.name : "?") + "." + (s.slot || "?");
  }

  // ====================================================================
  // config-panel field helpers
  // ====================================================================
  function addField(p, id, label, build) { mk("label", "", p).textContent = label; build(); }
  function textField(p, label, val, on) { mk("label", "", p).textContent = label; const i = mk("input", "", p); i.value = val || ""; i.oninput = () => on(i.value); return i; }
  function numField(parent, label, val, min, max, on, allowBlank) {
    const wrap = mk("div", "", parent); mk("label", "", wrap).textContent = label;
    const i = mk("input", "", wrap); i.type = "number"; i.step = "any";
    if (min != null) i.min = min; if (max != null) i.max = max;
    i.value = (val == null ? "" : val);
    i.oninput = () => on(allowBlank ? i.value : num(i.value));
    return i;
  }
  function selField(parent, label, opts, val, on) {
    const wrap = mk("div", "", parent); mk("label", "", wrap).textContent = label;
    const s = mk("select", "", wrap); opts.forEach(o => { const op = mk("option", "", s); op.value = o; op.textContent = o; });
    s.value = val != null ? val : opts[0]; s.onchange = () => on(s.value); return s;
  }
  function colorField(p, label, val, on) { mk("label", "", p).textContent = label; const i = mk("input", "", p); i.type = "color"; i.value = val || "#eaf0fb"; i.oninput = () => on(i.value); return i; }
  function chkField(p, label, val, on) { const w = mk("label", "", p); w.style.display = "flex"; w.style.gap = "6px"; w.style.alignItems = "center"; const c = mk("input", "", w); c.type = "checkbox"; c.checked = !!val; c.onchange = () => on(c.checked); w.appendChild(document.createTextNode(label)); return c; }

  // object+slot picker (for a binding object {obj,slot}); accept filters slot types
  function objSlotSelect(parent, bind, on, accept) {
    const nodes = ENG.nodes();
    const os = mk("select", "", parent);
    { const op = mk("option", "", os); op.value = ""; op.textContent = nodes.length ? "object…" : "(no objects)"; }
    nodes.forEach(n => { const op = mk("option", "", os); op.value = n.id; op.textContent = n.name; });
    os.value = bind.obj != null ? bind.obj : "";
    const ss = mk("select", "", parent);
    const fillSlots = () => {
      ss.textContent = ""; const id = os.value ? num(os.value) : null;
      const t = id != null ? nodeType(id) : null; const td = t ? ENG.typeDef(t) : null;
      const slots = (td ? td.slots : []).filter(s => !accept || accept.indexOf(s.type) >= 0);
      { const op = mk("option", "", ss); op.value = ""; op.textContent = "slot…"; }
      slots.forEach(s => { const op = mk("option", "", ss); op.value = s.name; op.textContent = s.name + " (" + s.dir + ")"; });
      ss.value = bind.slot || "";
    };
    fillSlots();
    os.onchange = () => { bind.obj = os.value ? num(os.value) : null; bind.slot = null; fillSlots(); on(); };
    ss.onchange = () => { bind.slot = ss.value || null; on(); };
  }

  // Unified picker that targets THIS unit OR a peer unit (v1.6.0 network data
  // sharing). A device dropdown chooses the unit; local -> objSlotSelect (by name),
  // remote -> the peer's program/meta fetched cross-origin, storing on the bind:
  // {peer:{ip,name}, obj:<remote id>, idx:<remote slot index>, slot:<name>,
  //  rtype, rdir}. Self-contained: switching device rebuilds only its own subtree.
  function bindPicker(parent, b, accept, on, writer) {
    const wrap = mk("div", "bindpick", parent);
    const devSel = mk("select", "", wrap);
    { const o = mk("option", "", devSel); o.value = ""; o.textContent = "This unit"; }
    const slotWrap = mk("div", "row", wrap);
    let peers = [];
    const curIp = () => (b.peer ? b.peer.ip : "");

    function buildDevOptions() {
      [...devSel.querySelectorAll("option")].slice(1).forEach(o => o.remove());
      peers.forEach(pr => { const o = mk("option", "", devSel); o.value = pr.ip; o.textContent = (pr.name ? pr.name + " · " : "") + pr.ip; });
      if (curIp() && !peers.some(pr => pr.ip === curIp())) { const o = mk("option", "", devSel); o.value = curIp(); o.textContent = curIp() + " (saved)"; }
      devSel.value = curIp();
    }
    function renderLocal() { slotWrap.textContent = ""; objSlotSelect(slotWrap, b, on, accept); }
    async function renderRemote(ip) {
      slotWrap.textContent = ""; mk("div", "seghint", slotWrap).textContent = "loading peer…";
      // fetch program + slot catalogue together; a cross-origin miss is transient, so
      // retry once before declaring the peer unreachable (avoids a needless reselect, #7).
      let prog = null, meta = null;
      for (let attempt = 0; attempt < 2; attempt++) {
        [prog, meta] = await Promise.all([ENG.peerProgram(ip), ENG.peerMeta(ip)]);
        if (prog && prog.objects && meta) break;
        if (attempt === 0) await new Promise(r => setTimeout(r, 400));
      }
      slotWrap.textContent = "";
      if (!prog || !prog.objects || !meta) { mk("div", "seghint", slotWrap).textContent = "peer unreachable — check it's on and the IP is right"; return; }
      const os = mk("select", "", slotWrap);
      { const o = mk("option", "", os); o.value = ""; o.textContent = "object…"; }
      prog.objects.forEach(o => { const op = mk("option", "", os); op.value = o.id; op.textContent = o.name; op.dataset.type = o.type; });
      os.value = b.obj != null ? String(b.obj) : "";
      // slots already driven by a link on the peer -> a write to them is rejected
      const linkedDst = (objId) => {
        const s = new Set();
        for (const l of (prog.links || [])) if (l.dst === objId) s.add(l.dstSlot);
        return s;
      };
      const ss = mk("select", "", slotWrap);
      const fillSlots = () => {
        ss.textContent = "";
        const opt = os.selectedOptions[0], typeName = (opt && os.value) ? opt.dataset.type : "";
        { const o = mk("option", "", ss); o.value = ""; o.textContent = "slot…"; }
        if (typeName) {
          const td = (meta.types || []).find(t => t.name === typeName);
          const linked = writer ? linkedDst(num(os.value)) : null;
          (td ? td.slots : []).forEach((s, i) => {
            if (accept && accept.indexOf(s.type) < 0) return;
            const linkDriven = linked && linked.has(s.name);
            const op = mk("option", "", ss); op.value = i;
            op.textContent = s.name + " (" + s.dir + ")" + (linkDriven ? " — link-driven" : "");
            op.dataset.name = s.name; op.dataset.dir = s.dir; op.dataset.stype = s.type;
            if (linkDriven) op.disabled = true;   // can't command a slot a peer link drives
          });
        }
        ss.value = b.idx != null ? String(b.idx) : "";
      };
      fillSlots();
      os.onchange = () => { b.obj = os.value ? num(os.value) : null; b.idx = null; b.slot = null; b.rtype = null; b.rdir = null; fillSlots(); on(); };
      ss.onchange = () => {
        const o = ss.selectedOptions[0];
        if (o && ss.value !== "") { b.idx = num(ss.value); b.slot = o.dataset.name; b.rtype = o.dataset.stype; b.rdir = o.dataset.dir; }
        else { b.idx = null; b.slot = null; b.rtype = null; b.rdir = null; }
        on();
      };
    }
    devSel.onchange = () => {
      const ip = devSel.value;
      b.obj = null; b.slot = null; b.idx = null; b.rtype = null; b.rdir = null;
      if (!ip) { delete b.peer; renderLocal(); }
      else { const pr = peers.find(p => p.ip === ip); b.peer = { ip, name: pr ? pr.name : "" }; renderRemote(ip); }
      on();
    };
    if (b.peer) renderRemote(b.peer.ip); else renderLocal();
    buildDevOptions();
    ENG.listPeers().then(list => { peers = list || []; buildDevOptions(); });
  }

  // ====================================================================
  // rendering
  // ====================================================================
  function render() {
    const g = grid(); if (!g) return;
    g.textContent = "";
    const empty = $("dashEmpty");
    if (!model.widgets.length) {
      empty.classList.remove("hidden");
      empty.innerHTML = design ? "Pick a widget from the left to add it." : "No widgets yet.<br>Click <b>Design</b> to build your dashboard.";
    } else empty.classList.add("hidden");

    for (const w of model.widgets) {
      const card = mk("div", "dwidget" + (w.id === selId ? " sel" : "") + (needsBind(w) && !isBound(w) ? " unbound" : ""), g);
      card.style.setProperty("--span", clamp(w.span || 3, 1, 12));
      if (w.h) card.style.minHeight = w.h + "px";
      card.dataset.id = w.id;
      if (w.title || design) { const t = mk("div", "dw-title", card); t.appendChild(icon(w.type)); t.appendChild(document.createTextNode(w.title || TYPES[w.type].label)); }
      const body = mk("div", "dw-body", card);
      try { w._update = TYPES[w.type].make(body, w) || null; } catch (e) { body.textContent = "widget error"; }
      const del = mk("button", "dw-del", card); del.textContent = "✕"; del.title = "Delete widget";
      del.onclick = (e) => { e.stopPropagation(); removeWidget(w.id); };

      if (design) {
        card.draggable = true;
        card.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/wid", w.id); });
        card.addEventListener("dragover", (e) => { e.preventDefault(); card.classList.add("dragover"); });
        card.addEventListener("dragleave", () => card.classList.remove("dragover"));
        card.addEventListener("drop", (e) => { e.preventDefault(); card.classList.remove("dragover"); reorder(num(e.dataTransfer.getData("text/wid")), w.id); });
        card.addEventListener("click", (e) => { if (e.target.closest(".dw-del")) return; select(w.id); });
      }
    }
    // push current values into fresh widgets
    for (const w of model.widgets) {
      if (w.type === "chart") { w._tick && w._tick(); }
      else if (w.bind && w._update) { const v = liveVal(w.bind); if (v !== undefined) w._update(v); }
    }
    syncSubs();   // re-register peer subs if binds changed
  }

  const needsBind = (w) => TYPES[w.type].accept != null && !TYPES[w.type].multi;
  const isBound = (w) => w.bind && w.bind.obj != null && w.bind.slot;

  function renderProps() {
    const p = $("dashProps");
    const w = model.widgets.find(x => x.id === selId);
    if (!design || !w) { p.classList.add("hidden"); p.textContent = ""; return; }
    p.classList.remove("hidden"); p.textContent = "";
    mk("h3", "", p).textContent = TYPES[w.type].label;
    textField(p, "Title", w.title, v => { w.title = v; markDirty(); render(); });

    if (needsBind(w)) {
      mk("label", "", p).textContent = "Bind to device . object . slot";
      w.bind = w.bind || { obj: null, slot: null };
      const isWriter = ["slider", "toggle", "editable", "dropdown"].includes(w.type);
      bindPicker(p, w.bind, TYPES[w.type].accept, () => { markDirty(); render(); renderProps(); }, isWriter);
      if (isBound(w)) {
        if (w.bind.peer) mk("div", "seghint", p).textContent = "Remote — " + (w.bind.peer.name || w.bind.peer.ip) + " (polled ~1 s" + (canWrite(w.bind) ? ", writable" : ", read-only") + ").";
        else if (!canWrite(w.bind) && w.type !== "gauge") mk("div", "seghint", p).textContent = "Bound to an OUT slot — display-only (writes go to config/in slots).";
      }
    }

    const r = mk("div", "row", p);
    numField(r, "Width (cols)", w.span, 1, 12, v => { w.span = clamp(num(v), 1, 12); markDirty(); render(); });
    numField(r, "Height (px)", w.h, 0, 600, v => { w.h = num(v) || null; markDirty(); render(); });

    // repaint = re-render the grid only (keeps this panel + the focused input
    // alive, so typing in a field doesn't lose focus every keystroke); rebuild =
    // also re-render this panel, for structural changes (add/remove rows, mode).
    const repaint = () => { markDirty(); render(); };
    const rebuild = () => { markDirty(); render(); renderProps(); };
    try { TYPES[w.type].config && TYPES[w.type].config(p, w, repaint, rebuild); } catch (e) {}

    const del = mk("button", "del", p); del.textContent = "Delete widget"; del.onclick = () => removeWidget(w.id);
  }

  // ====================================================================
  // model ops
  // ====================================================================
  function addWidget(type) {
    dPushUndo();
    const w = Object.assign({ id: nextId++, type }, TYPES[type].defaults());
    model.widgets.push(w); markDirty(); select(w.id); render();
  }
  function removeWidget(id) { dPushUndo(); model.widgets = model.widgets.filter(w => w.id !== id); if (selId === id) selId = null; markDirty(); render(); renderProps(); }
  function select(id) { selId = id; render(); renderProps(); }
  function reorder(fromId, toId) {
    if (fromId === toId) return;
    const from = model.widgets.findIndex(w => w.id === fromId);
    if (from < 0) return;
    dPushUndo();
    const [m] = model.widgets.splice(from, 1);        // pull it out
    const to = model.widgets.findIndex(w => w.id === toId);
    model.widgets.splice(to < 0 ? model.widgets.length : to, 0, m);  // insert before the drop target
    markDirty(); render();
  }
  function markDirty() { dirty = true; const b = $("btnDashSave"); if (b) b.disabled = false; }

  // ====================================================================
  // persistence
  // ====================================================================
  function serialize() {
    return { theme: model.theme, widgets: model.widgets.map(w => {
      const o = { id: w.id, type: w.type, title: w.title || "", span: w.span || 3 };
      if (w.h) o.h = w.h;
      const bindObj = (b) => { const o2 = { obj: b.obj, slot: b.slot };
        if (b.peer) { o2.peer = { ip: b.peer.ip, name: b.peer.name || "" }; o2.idx = b.idx; o2.rtype = b.rtype; o2.rdir = b.rdir; }
        return o2; };
      if (w.bind) o.bind = bindObj(w.bind);
      if (w.series) o.series = w.series.map(bindObj);
      if (w.style) o.style = w.style;
      if (w.cfg) o.cfg = w.cfg;
      return o;
    }) };
  }
  function loadModel(obj) {
    model = { theme: (obj && obj.theme) || "dark", widgets: [] };
    if (obj && Array.isArray(obj.widgets)) {
      for (const o of obj.widgets) {
        if (!TYPES[o.type]) continue;
        const w = Object.assign(TYPES[o.type].defaults(), o);
        w.id = o.id || nextId; nextId = Math.max(nextId, (w.id || 0) + 1);
        model.widgets.push(w);
      }
    }
    applyTheme();
    if (ENG.getView && ENG.getView() === "dashboard") render();
  }
  let loadPromise = null;
  function loadFromDevice() {
    if (loadPromise) return loadPromise;
    loadPromise = (async () => {
      try { const r = await fetch("/api/dashboard"); loadModel(r.ok ? await r.json() : null); }
      catch (e) { loadModel(null); }
      loaded = true;
    })();
    return loadPromise;
  }
  // Seed liveCache from the stored program so widgets bound to config-only slots
  // (min/max/mode/pin/step — which the /ws live stream omits, as it carries only
  // in/out slots) show their real value immediately instead of a default. /ws
  // keeps in/out slots live from here on. Re-run on each activate so values
  // (incl. anything changed from the wiresheet) stay current.
  async function seedCache() {
    try {
      const p = await fetch("/api/program").then(r => r.ok ? r.json() : null);
      if (p && Array.isArray(p.objects))
        for (const o of p.objects) if (o.slots) for (const k in o.slots) liveCache[o.id + "/" + k] = o.slots[k];
    } catch (e) {}
  }
  async function save() {
    const b = $("btnDashSave");
    try {
      const r = await fetch("/api/dashboard", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(serialize()) });
      const j = await r.json().catch(() => ({}));
      if (r.ok && j.ok) { dirty = false; if (b) b.disabled = true; flash("dashboard saved ✓", "ok"); }
      else flash("save rejected: " + (j.error || r.status), "err");
    } catch (e) { flash("save failed", "err"); }
  }
  function flash(msg, cls) { const s = $("status"); if (!s) return; s.textContent = msg; s.className = "status " + (cls || ""); setTimeout(() => { if (s.textContent === msg) { s.textContent = ""; s.className = "status"; } }, 2500); }

  // This browser's choice wins; without one, the theme saved with the dashboard.
  function applyTheme() { const d = $("dashStage"); if (d) d.dataset.theme = document.documentElement.dataset.theme || model.theme || "dark"; }

  // ====================================================================
  // design mode + theme toggles, activation
  // ====================================================================
  function setDesign(on) {
    design = on;
    $("dashStage").classList.toggle("design", on);
    $("dashPalette").classList.toggle("hidden", !on);
    $("btnDesign").classList.toggle("primary", on);
    if (!on) { selId = null; }
    render(); renderProps();
  }
  function buildPalette() {
    const pal = $("dashPalette"); pal.textContent = "";
    mk("div", "ph", pal).textContent = "Add widget";
    for (const t in TYPES) {
      const b = mk("button", "palitem", pal); b.appendChild(icon(t)); b.appendChild(document.createTextNode(TYPES[t].label));
      b.onclick = () => addWidget(t);
    }
  }

  // live frame fan-out from app.js
  ENG.onLive((list) => {
    for (const it of list) {
      if (it.id === -1) continue;
      if (it.id === -2) {           // peer-subscription value mirrored via this device's /ws (Phase 2)
        const pk = "@" + it.p + "/" + it.ri + "/" + it.ii;
        liveCache[pk] = it.v;
        liveCache["online@" + pk] = !!it.on;
        continue;
      }
      liveCache[it.id + "/" + it.slot] = it.v;
    }
    if (ENG.getView() !== "dashboard") return;
    for (const w of model.widgets) {
      if (w.type === "chart") { w._tick && w._tick(); }
      else if (w.bind && w._update) { const v = liveCache[key(w.bind)]; if (v !== undefined) w._update(v); }
    }
  });

  // ---------- remote (peer) subscriptions (Phase 2) ----------
  // Instead of the browser polling each peer cross-origin, we tell THIS device
  // which peer slots the dashboard needs; it subscribes (one WS per peer) and
  // mirrors their values onto its OWN /ws, which the fan-out above already consumes
  // (id:-2 elements). So the browser makes zero cross-origin requests and peer
  // widgets update at the /ws rate. We re-send the list on change and every 10 s
  // (the latter re-arms the subscriptions if the device reboots).
  let subTimer = null, lastSubsJson = "";
  function remoteBinds() {
    const out = [];
    for (const w of model.widgets) {
      if (w.bind && w.bind.peer && w.bind.obj != null) out.push(w.bind);
      if (w.series) for (const s of w.series) if (s.peer && s.obj != null) out.push(s);
    }
    return out;
  }
  function peerSubList() {
    const uniq = new Map();
    for (const b of remoteBinds()) {
      const k = b.peer.ip + "/" + b.obj + "/" + b.idx;
      if (!uniq.has(k)) uniq.set(k, { ip: b.peer.ip, id: b.obj, idx: b.idx });
    }
    return [...uniq.values()];
  }
  function syncSubs() {                      // POST only when the set changed
    const list = peerSubList();
    const js = JSON.stringify(list);
    if (js === lastSubsJson) return;
    lastSubsJson = js;
    ENG.setPeerSubs(list).catch(() => {});
  }
  function startRemoteSubs() {
    syncSubs();
    if (!subTimer) subTimer = setInterval(() => ENG.setPeerSubs(peerSubList()).catch(() => {}), 10000);
  }

  // ---------- undo / redo (dashboard; its OWN depth-2 buffer, separate from the wiresheet) ----------
  // A snapshot is the serialized layout; dPushUndo() runs before each structural change
  // (add/remove/reorder a widget). Restore reloads the layout and persists it. Ctrl+Z /
  // the toolbar button route here from app.js whenever the dashboard view is active.
  const DASH_UNDO_MAX = 2;
  let dUndo = [], dRedo = [];
  const dSnap = () => JSON.stringify(serialize());
  function dPushUndo() { dUndo.push(dSnap()); if (dUndo.length > DASH_UNDO_MAX) dUndo.shift(); dRedo = []; if (ENG.refreshUndo) ENG.refreshUndo(); }
  async function dRestore(json) {
    let snap; try { snap = JSON.parse(json); } catch (e) { return; }
    selId = null; loadModel(snap); render(); renderProps();
    await save();                                    // persist the restored layout to the device
    if (ENG.refreshUndo) ENG.refreshUndo();
  }
  async function dUndoAction() {
    if (!dUndo.length) { flash("nothing to undo", ""); return; }
    dRedo.push(dSnap()); if (dRedo.length > DASH_UNDO_MAX) dRedo.shift();
    await dRestore(dUndo.pop()); flash("undo ✓", "ok");
  }
  async function dRedoAction() {
    if (!dRedo.length) { flash("nothing to redo", ""); return; }
    dUndo.push(dSnap()); if (dUndo.length > DASH_UNDO_MAX) dUndo.shift();
    await dRestore(dRedo.pop()); flash("redo ✓", "ok");
  }

  // DASH API consumed by app.js / backup
  window.DASH = {
    activate() { const go = () => { startRemoteSubs(); return seedCache().then(render); };
                 if (!loaded) { loadFromDevice().then(go); } else go(); },
    serialize,
    load(obj) { loadModel(obj); markDirty(); },      // restore from backup -> needs Save to persist
    theme(t) { if (t && t !== model.theme) { model.theme = t; markDirty(); } applyTheme(); },   // from the top bar
    undo: dUndoAction, redo: dRedoAction,
    undoState: () => ({ canUndo: dUndo.length > 0, canRedo: dRedo.length > 0 }),
  };

  // wire toolbar + load once META is ready
  ENG.onReady(() => {
    buildPalette();
    const bd = $("btnDesign"); if (bd) bd.onclick = () => setDesign(!design);
    const bs = $("btnDashSave"); if (bs) bs.onclick = save;
    loadFromDevice().then(() => { if (ENG.getView() === "dashboard") render(); });
  });
})();
