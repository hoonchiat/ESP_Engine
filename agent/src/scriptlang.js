// The script language as the editor and the AI see it: words, functions, tokens and
// completions. The compiler itself is main/script.c.

// name -> [values it takes, what it does]
export const FUNCTIONS = {
  on_delay: ["timer t, bool in, float seconds", "true once in has been true for that many seconds"],
  off_delay: ["timer t, bool in, float seconds", "stays true for that many seconds after in goes false"],
  pulse: ["timer t, bool in, float seconds", "true for that many seconds when in turns true"],
  every: ["timer t, float seconds", "true for one loop, each time that many seconds have passed"],
  rising: ["timer t, bool in", "true for one loop when in turns true"],
  falling: ["timer t, bool in", "true for one loop when in turns false"],
  elapsed: ["timer t", "seconds the timer has counted"],
  reset: ["timer t", "sets the timer back to zero"],
  changed: ["input, amount", "true for one loop when that input or setting has changed; with an amount, when it has moved that far since the last time"],
  pid: ["timer t, setpoint, value, kp, ti, td", "0 to 100 % that brings value to setpoint; kp in % per unit, below 0 for cooling; ti and td in seconds, 0 = off"],
  hysteresis: ["timer t, value, on, off", "turns on at one limit and off at the other; for heating, on is the lower one"],
  min_on_off: ["timer t, bool call, minOn, minOff", "follows call, but stays on and off for at least that many seconds"],
  ramp: ["timer t, target, perSecond", "moves to target by at most that much per second; begins at 0"],
  pwm: ["timer t, percent, period", "true for that share of each period in seconds"],
  smooth: ["timer t, value, seconds", "value without its quick movements; a step has come through to 63 % after that many seconds"],
  stale: ["timer t, value, seconds", "true once value has not changed for that many seconds"],
  run_hours: ["retain int seconds, bool running", "hours that running was true; counts in a variable declared with: retain int seconds;"],
  dewpoint: ["temp, rh", "dew point in C, from C and %"], wetbulb: ["temp, rh", "wet bulb temperature in C, from C and %"], enthalpy: ["temp, rh", "heat in moist air in kJ/kg, from C and %, at sea level"],
  median: ["a, b, c", "the middle one of three, so one wrong sensor is left out"],
  uptime: ["", "seconds since this script started (int)"],
  min: ["a, b", "the smaller one"], max: ["a, b", "the larger one"],
  clamp: ["x, low, high", "x, kept between low and high"],
  scale: ["x, inLow, inHigh, outLow, outHigh", "x moved from one range to the other, held at its ends"],
  abs: ["x", "x without its sign"], sqrt: ["x", "square root"], pow: ["x, y", "x to the power y"],
  round: ["x", "nearest whole number, as a float"], floor: ["x", "whole number below"], ceil: ["x", "whole number above"],
  exp: ["x", "e to the power x"], ln: ["x", "natural logarithm"], log10: ["x", "logarithm to base 10"],
  sin: ["x", "sine, x in radians"], cos: ["x", "cosine, x in radians"], tan: ["x", "tangent, x in radians"], atan2: ["y, x", "angle in radians"],
  print: ["\"text\", value, ...", "writes a line to the log under the editor"],
  int: ["x", "x as an int: the decimals are cut off"], float: ["x", "x as a float"], bool: ["x", "false if x is 0, otherwise true"],
};
export const TYPES = ["bool", "int", "float", "timer", "void"];
export const KINDS = { input: "a slot wired from other objects", output: "a slot other objects can use", config: "a setting of each object, saved",
  retain: "a variable that is saved every few minutes and survives a power cut", const: "a fixed value" };
const FLOW = ["if", "else", "for", "while", "switch", "case", "default", "break", "continue", "return"];
const VALUES = { true: "", false: "", dt: "seconds since the last loop" };
const SNIPPETS = {                                          // | marks where the cursor goes
  if: ["if (|) {\n}", "if (…) { }"], else: ["else {\n  |\n}", "else { }"], for: ["for (int i = 0; i < |; i++) {\n}", "for (…) { }"], while: ["while (|) {\n}", "while (…) { }"],
  switch: ["switch (|) {\n  case 0:\n    break;\n  default:\n}", "switch (…) { }"], start: ["start() {\n  |\n}", "runs once"], loop: ["loop() {\n  |\n}", "runs every scan"], change: ["change() {\n  |\n}", "runs once when an input or a setting changes, before loop()"],
};

// Splits text into {t: kind, s: text}. Kinds: com str num kw type fn name op ws bad. Joined
// again they give the text back.
export function tokens(src) {
  const out = [], re = /(\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$))|("(?:\\["\\]|[^"\n])*"?)|((?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?f?)|([A-Za-z_]\w*)|(\s+)|([-+*/%<>=!?:;,(){}[\]&|]+)|([\s\S])/g;
  for (let m; (m = re.exec(src));) {
    const s = m[0];
    const t = m[1] ? "com" : m[2] ? "str" : m[3] ? "num" : m[5] ? "ws" : m[6] ? "op" : m[7] ? "bad"
      : KINDS[s] ? "kw" : TYPES.includes(s) ? "type" : FLOW.includes(s) || s === "start" || s === "change" || s === "loop" ? "kw" : s in VALUES ? "val" : Object.hasOwn(FUNCTIONS, s) ? "fn" : "name";
    out.push({ t, s });
  }
  return out;
}

// Names the script declares itself: [{name, kind, type, line, len, args}]. Works on
// unfinished text too.
export function declared(src) {
  const list = [], toks = [];
  let line = 1, depth = 0, brackets = 0;
  for (const k of tokens(src)) { if (k.t !== "ws" && k.t !== "com") toks.push({ ...k, line }); line += k.s.split("\n").length - 1; }
  const flat = toks.flatMap(k => k.t === "op" && k.s.length > 1 ? [...k.s].map(s => ({ ...k, s })) : [k]);
  let mods = null;
  for (let i = 0; i < flat.length; i++) {
    const k = flat[i], next = flat[i + 1]?.s;
    if (k.s === "{") { depth++; mods = null; } else if (k.s === "}") { depth = Math.max(0, depth - 1); mods = null; }
    else if (k.s === "(" ) brackets++; else if (k.s === ")") { brackets = Math.max(0, brackets - 1); mods = brackets ? mods : null; }
    else if (k.s === ";") mods = null;
    else if (KINDS[k.s]) mods = { kind: k.s, type: "" };
    else if (k.t === "type" && next !== "(") mods = { kind: mods?.kind && !mods.type ? mods.kind : "", type: k.s };
    else if (k.t === "name" && mods?.type && (flat[i - 1]?.t === "type" || flat[i - 1]?.s === "," && !mods.args)) {
      const fn = next === "(" && !brackets;
      const d = { name: k.s, kind: fn ? "function" : mods.kind || (depth || brackets ? "local" : "variable"), type: mods.type, line: k.line, depth: depth + (brackets ? 1 : 0) };
      if (fn) { const a = []; for (let j = i + 2; j < flat.length && flat[j].s !== ")"; j++) a.push(flat[j].s); d.args = a.join(" ").replace(/ ,/g, ","); }
      list.push(d);
    }
  }
  return list;
}

// What can follow at `at`: {from, items: [{label, insert, kind, info}]}
export function complete(src, at, forced) {
  const m = /[A-Za-z_]\w*$/.exec(src.slice(0, at)), word = m ? m[0] : "", from = at - word.length;
  if (!word && !forced) return { from, items: [] };
  let pos = 0;                                              // nothing inside comments, texts and numbers
  for (const k of tokens(src)) { const end = pos + k.s.length; if (pos < at && at <= end && (k.t === "com" || k.t === "str" && (at < end || k.s.length < 2 || !k.s.endsWith('"')) || k.t === "num")) return { from, items: [] }; pos = end; }
  const before = src.slice(0, from), lineStart = /(^|\n)[ \t]*$/.test(before), stmt = lineStart || /[;{}][ \t]*$/.test(before);
  const depth = tokens(before).reduce((d, k) => k.t === "op" ? d + (k.s.match(/{/g) || []).length - (k.s.match(/}/g) || []).length : d, 0);
  const prev = /([A-Za-z_]\w*)\s+$/.exec(before)?.[1];
  const items = [];
  const add = (label, kind, info, insert = label) => items.push({ label, kind, info, insert });
  if (TYPES.includes(prev) && !stmt) return { from, items: [] };            // a new name
  if (KINDS[prev]) { for (const t of TYPES.slice(0, 3)) add(t, "type", "", t + " "); }
  else if (!depth && stmt) {
    for (const k in KINDS) add(k, "word", KINDS[k], k + " ");
    for (const t of TYPES) add(t, "type", t === "timer" ? "for on_delay(), every() and the like" : "", t + " ");
    for (const s of ["start", "change", "loop"]) if (!new RegExp("\\b" + s + "\\s*\\(").test(src)) add(s, "word", SNIPPETS[s][1], SNIPPETS[s][0]);
  } else {
    const line = before.split("\n").length, seen = new Set([word]);
    for (const d of declared(src).reverse()) {
      if (seen.has(d.name) && d.name !== word || d.kind === "local" && d.line > line) continue;
      if (d.name === word && d.line === line) continue;
      seen.add(d.name);
      add(d.name, d.kind, d.kind === "function" ? `${d.type}  ${d.name}(${d.args})` : d.type, d.kind === "function" ? d.name + "(|)" : d.name);
    }
    for (const f in FUNCTIONS) if (!TYPES.includes(f)) add(f, "function", `${f}(${FUNCTIONS[f][0]}): ${FUNCTIONS[f][1]}`, f + (FUNCTIONS[f][0] ? "(|)" : "()") + (f === "print" ? ";" : ""));
    if (stmt) for (const k of FLOW) add(k, "word", SNIPPETS[k]?.[1] || "", SNIPPETS[k]?.[0] || (k === "break" || k === "continue" ? k + ";" : k + " "));
    for (const t of TYPES.slice(0, 3)) add(t, "type", stmt ? "" : FUNCTIONS[t][1], stmt ? t + " " : t + "(|)");
    for (const v in VALUES) add(v, "value", VALUES[v]);
  }
  const w = word.toLowerCase(), rank = i => { const l = i.label.toLowerCase(); return l === w ? 0 : i.label.startsWith(word) ? 1 : l.startsWith(w) ? 2 : l.includes(w) ? 3 : 9; };
  const seen = new Set(), good = items.map((i, n) => [rank(i), n, i]).filter(x => x[0] < 9 && !seen.has(x[2].label) && seen.add(x[2].label)).sort((a, b) => a[0] - b[0] || a[1] - b[1]).map(x => x[2]);
  return { from, items: good.length === 1 && good[0].label === word && !forced ? [] : good.slice(0, 60) };
}

// The function call around the cursor: {name, args: [..], index, info}, or null
export function callAt(src, at) {
  let pos = 0; const stack = [];
  let last = null;
  for (const k of tokens(src)) {
    if (pos >= at) break;
    const s = k.s.slice(0, at - pos); pos += k.s.length;
    if (k.t === "op") for (const c of s) {
      if (c === "(") { stack.push({ name: last, index: 0 }); last = null; }
      else if (c === ")") stack.pop();
      else if (c === "," && stack.length) stack.at(-1).index++;
      else if (/[;{}]/.test(c)) stack.length = 0;
      if (c !== "(") last = null;
    } else if (k.t !== "ws" && k.t !== "com") last = k.t === "fn" || k.t === "name" || k.t === "type" ? k.s : null;
    if ((k.t === "com" || k.t === "str") && pos >= at) return null;
  }
  for (const c of stack.reverse()) {
    if (!c.name) continue;
    if (Object.hasOwn(FUNCTIONS, c.name)) return { name: c.name, args: FUNCTIONS[c.name][0].split(", ").filter(Boolean), index: c.index, info: FUNCTIONS[c.name][1] };
    const d = declared(src).find(x => x.kind === "function" && x.name === c.name);
    if (d) return { name: d.name, args: d.args.split(", ").filter(Boolean), index: c.index, info: "" };
    return null;
  }
  return null;
}
