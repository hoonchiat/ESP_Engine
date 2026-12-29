// The editor's knowledge of the script language, checked against the real compiler.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { tokens, declared, complete, callAt, FUNCTIONS } from "../src/scriptlang.js";
import { loadEngine, Engine } from "../src/engine.js";

await loadEngine(readFileSync(new URL("../../main/ai_sim.wasm", import.meta.url)));
const check = src => new Engine().call("check", { src });
const app = readFileSync(new URL("../../main/app.js", import.meta.url), "utf8");
export const TEMPLATE = app.match(/const NEW_SCRIPT = `([\s\S]*?)`;/)[1];
const labels = (src, forced) => { const at = src.indexOf("|"); return complete(src.slice(0, at) + src.slice(at + 1), at, forced).items.map(i => i.label); };

test("every function the editor offers exists in the compiler with those values", () => {
  const sample = { timer: "t", float: "1.5", x: "1.5", a: "1", b: "2", y: "1.0", input: "In", amount: "0.5", retain: "sec", bool: "b" };
  for (const [f, [args]] of Object.entries(FUNCTIONS)) {
    const call = `${f}(${args.split(", ").filter(Boolean).map(a => a.startsWith("\"") ? '"x"' : a === "..." ? "1" : sample[a.split(" ")[0]] || "1.0").join(", ")})`;
    const r = check(`input float In; retain int sec; timer t; bool b; loop() { ${f === "print" || f === "reset" ? call : f + "_ok(" + call + ")"}; } ${f === "print" || f === "reset" ? "" : ["on_delay", "off_delay", "pulse", "every", "rising", "falling", "changed", "hysteresis", "min_on_off", "pwm", "stale", "bool"].includes(f) ? `bool ${f}_ok(bool v) { return v; }` : `float ${f}_ok(float v) { return v; }`}`);
    assert.ok(r.ok, `${call}: ${r.error}`);
  }
  const c = readFileSync(new URL("../../main/script.c", import.meta.url), "utf8");
  for (const [, n] of c.match(/FN\[\] = \{([\s\S]*?)\n\};/)[1].matchAll(/\{"(\w+)"/g)) assert.ok(FUNCTIONS[n], n + " is missing in the editor");
});

test("tokens give the text back, and the new-script text compiles", () => {
  for (const s of [TEMPLATE, "a /* b", '"open\nx', "1.5e3f+$", ""]) assert.equal(tokens(s).map(t => t.s).join(""), s);
  const r = check(TEMPLATE);
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.slots.map(s => s.name), ["Request", "RoomTemp", "Limit", "Fan", "fault"]);
});

test("declared names", () => {
  assert.deepEqual(declared("input bool A, B; retain float h[3];\nint add(int p, int q) { float loc = 1; return p; }\nloop() { for (int i = 0; i < 3; i++) { } }").map(d => [d.name, d.kind, d.type, d.line]),
    [["A", "input", "bool", 1], ["B", "input", "bool", 1], ["h", "retain", "float", 1], ["add", "function", "int", 2], ["p", "local", "int", 2], ["q", "local", "int", 2], ["loc", "local", "float", 2], ["i", "local", "int", 3]]);
});

test("completions fit the place", () => {
  assert.deepEqual(labels("inp|"), ["input"]);
  assert.deepEqual(labels("input |", true), ["bool", "int", "float"]);
  assert.deepEqual(labels("input bool R|"), [], "a new name");
  assert.deepEqual(labels("input float RoomTemp; loop() { room| }"), ["RoomTemp"]);
  assert.equal(labels("timer t; loop() { on| }")[0], "on_delay");
  assert.ok(labels("loop() { i| }").includes("if"));
  assert.ok(!labels("bool x; loop() { x = i| }").includes("if"), "no statements inside a value");
  assert.deepEqual(labels("loop() { // in|\n}"), []);
  assert.deepEqual(labels('loop() { print("mi| }'), []);
  assert.deepEqual(labels("lo|"), ["loop", "float"]);
});

test("the call around the cursor", () => {
  const at = s => { const i = s.indexOf("|"), c = callAt(s.slice(0, i) + s.slice(i + 1), i); return c && [c.name, c.index]; };
  assert.deepEqual(at("on_delay(t, a && (b|), 5)"), ["on_delay", 1]);
  assert.deepEqual(at("x = min(max(1, 2), |"), ["min", 1]);
  assert.deepEqual(at("int f(int a, int b) { } loop() { f(1, |"), ["f", 1]);
  assert.equal(at("if (a|"), null);
  assert.equal(at("min(1, 2); |"), null);
});
