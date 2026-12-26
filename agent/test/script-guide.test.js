// The script documents: every example compiles, every library example does what its "Try it" says,
// and every mistake in the language reference gives the message printed beside it.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { Engine } from "../src/engine.js";
import { compileScript } from "../src/catalog.js";
import { emptyDraft } from "../src/draft.js";
import { evaluateReply } from "../src/agent.js";
import { FUNCTIONS } from "../src/scriptlang.js";

const doc = name => readFileSync(new URL("../../docs/v2/" + name, import.meta.url), "utf8").replace(/\r\n/g, "\n");
const examples = doc("SCRIPT_EXAMPLES.md"), language = doc("SCRIPT_LANGUAGE.md"), functions = doc("SCRIPT_FUNCTIONS.md");
const titles = [...examples.matchAll(/^### (.*)/gm)].map(m => m[1]), tried = new Set();
const example = title => { const at = examples.indexOf(`### ${title}\n`); assert.ok(at > 0, title); return examples.slice(at).match(/```c\n([^]*?)```/)[1]; };
const X = o => Object.fromEntries(Object.entries(o).map(([k, v]) => ["X." + k, v]));
// set: [time, inputs]; is: [time, outputs]
const check = (title, set, is) => {
  tried.add(title);
  test(title, () => {
    const r = evaluateReply(emptyDraft(), JSON.stringify({ summary: "s", edits: [{ op: "script", name: "Ex", src: example(title) }, { op: "add", name: "X", type: "Script:Ex" }],
      tests: [{ name: "t", steps: set.map(([t, s]) => ({ t, set: X(s) })), expect: is.map(([t, s]) => ({ t, is: X(s) })) }] }));
    assert.deepEqual(r.problems, []);
  });
};

test("every example in the documents compiles", () => {
  for (const name of ["SCRIPT_GUIDE.md", "SCRIPT_LANGUAGE.md", "SCRIPT_EXAMPLES.md", "SCRIPT_FUNCTIONS.md", "OBJECT_GUIDE.md", "USER_GUIDE.md"]) {
    const blocks = [...doc(name).matchAll(/^ *```c\n([^]*?)^ *```/gm)].map(m => m[1]);
    assert.ok(blocks.length, name);
    for (const src of blocks) { const r = compileScript(src); assert.ok(r.ok, `${name} line ${r.line}: ${r.error}\n${src}`); }
  }
});
test("the language reference lists every function", () => {
  for (const f in FUNCTIONS) assert.ok(language.includes("`" + f + "("), f);
});
// Set | Run | Result, as in the Test tab: the first row is set before the script starts
const unit = { loop: 0.05, s: 1, min: 60, h: 3600 }, pairs = t => [...t.matchAll(/`(\w+) = ([^`]+)`/g)].map(m => [m[1], m[2]]);
for (const part of functions.split(/^### /m).slice(1)) {
  const name = part.slice(0, part.indexOf("\n"));
  test("function reference: " + name, () => {
    assert.ok(Object.hasOwn(FUNCTIONS, name));
    const src = part.match(/```c\n([^]*?)```/)[1], rows = [...part.matchAll(/^\| (nothing|`.*?`) \| ([\d.]+) (loop|s|min|h) \|(?: (.*) \|)?$/gm)];
    assert.match(src, new RegExp("\\b" + name + "\\(")); assert.ok(rows.length);
    const value = t => t === "true" ? true : t === "false" ? false : +t, e = new Engine(); e.call("init");
    const r = e.call("apply", { program: { scan_ms: 50, scripts: [{ name: "S", src }], objects: [{ id: 1, type: "Script:S", name: "a", slots: Object.fromEntries(pairs(rows[0][1]).map(([k, v]) => [k, value(v)])) }], links: [] } });
    assert.ok(r.ok, r.error);
    let results = 0;
    for (const [row, set, n, u, result] of rows) {
      for (const [k, v] of pairs(set)) assert.ok(e.call("event", { slot: [1, k, value(v)] }).ok, row);
      e.call("step", { seconds: n * unit[u] });
      const live = e.call("live");
      for (const [k, v] of pairs(result || "")) {
        const got = live.find(x => x.slot === k)?.v, digits = (v.split(".")[1] || "").length;
        assert.ok(typeof got === "boolean" ? String(got) === v : Math.abs(got - v) <= 0.501 * 10 ** -digits, `${row}: ${k} is ${got}`); results++;
      }
      assert.equal(live.find(x => x.slot === "fault").v, false, row);
    }
    const log = part.match(/The log then shows:\n\n```text\n([^]*?)```/);
    if (log) assert.equal(e.call("scriptlive", { id: 1 }).log, log[1]); else assert.ok(results);
  });
}
test("the function reference has every function, and links to it", () => {
  const all = Object.keys(FUNCTIONS).sort();
  assert.deepEqual([...functions.matchAll(/^### (.*)/gm)].map(m => m[1]).sort(), all);
  assert.deepEqual([...functions.slice(0, functions.indexOf("\n---")).matchAll(/\]\(#(\w+)\)/g)].map(m => m[1]).sort(), all);
});
test("mistakes give the message in the reference", () => {
  const rows = [...language.slice(language.indexOf("\n## 12."), language.indexOf("\n## 13.")).matchAll(/^\| `([^`]+)` \| ([^|]+) \|/gm)];
  assert.ok(rows.length >= 12, String(rows.length));
  for (const [, code, message] of rows) {
    const r = compileScript(`input float In;\nconfig int Set = 1;\noutput bool Out;\nint n;\nfloat x;\nbool b;\ntimer t;\nfloat list[4];\nloop() {\n${code}\n}\n`);
    assert.equal(r.error, message.trim().replaceAll("`", ""), code);
  }
});

check("Thermostat with a dead band", [[0, { Room: 25 }], [10, { Room: 23 }], [20, { Room: 22 }], [30, { Room: 23 }]], [[5, { Cool: true }], [15, { Cool: true }], [25, { Cool: false }], [35, { Cool: false }]]);
check("Heating curve from a table", [[0, { Outdoor: -20 }], [10, { Outdoor: 2.5 }], [20, { Outdoor: 30 }]], [[5, { Supply: 65 }], [15, { Supply: 51.5 }], [25, { Supply: 25 }]]);
check("Boiler stages with delays", [[0, { Enable: true, Supply: 50 }], [605, { Supply: 65 }], [730, { Enable: false }]], [[290, { Stage1: false }], [310, { Stage1: true, Stage2: false }], [604, { Stage2: true, Stage3: false }], [728, { Stage1: true, Stage2: false }], [735, { Stage1: false }]]);
check("Pressure reset, trim and respond", [[0, { Requests: 0 }], [125, { Requests: 4 }]], [[5, { Setpoint: 250 }], [122, { Setpoint: 240 }], [245, { Setpoint: 270 }]]);
check("Free cooling by enthalpy", [[0, { OutTemp: 20 }], [10, { OutTemp: 23, OutRH: 90 }]], [[5, { FreeCooling: true, RetEnthalpy: "47..48.5" }], [15, { FreeCooling: false }]]);
check("Heater on an on/off output", [[0, { Demand: 25 }]], [[10, { Heater: true }], [20, { Heater: false }], [70, { Heater: true }]]);
check("Heating and cooling valve with PID", [[0, { Room: 20.5 }], [300, { Room: 25 }], [320, { Enable: false }], [330, { Enable: true, Room: 22 }]], [[1, { Heating: "9.9..10.2", Cooling: 0 }], [299, { Heating: "19..21" }], [301, { Heating: 0, Cooling: "24.9..25.5" }], [325, { Heating: 0, Cooling: 0 }], [340, { Heating: 0, Cooling: 0 }]]);
check("Chilled ceiling above the dew point", [[10, { RH: 70 }], [20, { RH: 58 }], [30, { RH: 50 }]], [[5, { Dew: "12.85..12.95", Setpoint: 16, Close: false }], [15, { Dew: "18.1..18.3", Setpoint: "20.1..20.3", Close: true }], [25, { Close: true }], [35, { Close: false }]]);
check("Three sensors, one good value", [[0, { T1: 21, T2: 85, T3: 22 }], [300, { T2: 22 }], [8000, { T1: 21.5, T2: 22.5 }]], [[250, { Value: "21.9..22.1", Check: 2 }], [310, { Check: 0 }], [7600, { Check: 3 }], [8010, { Check: 3 }]]);
check("The last setpoint wins", [[10, { Panel: 24 }], [20, { Bms: 21 }], [30, { Panel: 30 }]], [[5, { Setpoint: 22, Source: 0 }], [15, { Setpoint: 24, Source: 1 }], [25, { Setpoint: 21, Source: 2 }], [35, { Setpoint: 26, Source: 1 }]]);
check("Run hours with a service reminder", [[0, { Run: true, Limit: 1 }], [5400, { Run: false }], [6000, { ServiceDone: true }]], [[3000, { Service: false }], [5900, { Hours: "1.48..1.51", Service: true }], [6010, { Hours: 0, Service: false }]]);
check("Energy meter from pulses", [[0, { Pulse: false }], [10, { Pulse: true }], [12, { Pulse: false }], [46, { Pulse: true }], [48, { Pulse: false }]], [[60, { KWh: "0.199..0.201", KW: "9.9..10.1" }], [1000, { KW: 0 }]]);
check("Average of the last 15 minutes", [[0, { In: 10 }], [10, { In: 25 }]], [[470, { Average: "16..20" }], [1200, { Average: "24.9..25.1" }]]);
check("Compressor with minimum on and off times", [[0, { Call: true }], [200, { Call: false }]], [[170, { Run: false, Waiting: true }], [190, { Run: true, Waiting: false }], [350, { Run: true, Waiting: true }], [370, { Run: false }]]);
check("Two pumps in lead/lag", [[0, { Request: true, Hours: 1 }], [5000, { Status2: false }], [6000, { Status2: true, Reset: true }]], [[3000, { Pump1: true, Pump2: false }], [4000, { Pump1: false, Pump2: true }], [5020, { Pump1: true, Pump2: false, Alarm: true }], [6010, { Alarm: false, Pump2: true }]]);
check("Three pumps with equal run hours", [[0, { Need: 1 }], [600, { Need: 0 }], [612, { Need: 1 }], [640, { Need: 3 }], [700, { Need: 2 }]], [[15, { Pump1: true, Pump2: false, Pump3: false }], [611, { Pump1: false }], [625, { Pump1: false, Pump2: true, Pump3: false }], [670, { Pump1: true, Pump2: true, Pump3: true }], [715, { Pump1: false, Pump2: true, Pump3: true }]]);
check("A start sequence", [[0, { Request: true }], [60, { DamperOpen: true }], [70, { FanStatus: true }], [600, { Request: false }]], [[50, { Damper: true, Fan: false }], [65, { Fan: true, HeatAllowed: false }], [80, { HeatAllowed: true }], [660, { Fan: true, HeatAllowed: false }], [730, { Fan: false, Damper: false }]]);
check("Cold room defrost", [[0, { Request: true, Interval: 1 }], [3700, { Coil: 10 }]], [[3500, { Compressor: true, Heater: false }], [3650, { Compressor: false, Heater: true }], [3710, { Heater: false, Compressor: false, Step: 2 }], [3830, { Compressor: true, Step: 0 }]]);
check("Valve with an open and a close output", [[0, { Demand: 50 }], [300, { Demand: 0 }]], [[140, { Close: true, Open: false }], [150, { Open: true, Close: false }], [195, { Open: true }], [210, { Open: false, Close: false, Position: "49..51" }], [400, { Close: true }], [450, { Close: false, Position: 0 }]]);
check("Weekly pump exercise", [[0, { Days: 0.02 }]], [[1700, { Pump: false }], [1790, { Pump: true, Exercising: true }], [1960, { Pump: false }]]);
check("Four alarms with horn and first-out", [[0, { A3: true }], [10, { A1: true }], [20, { Ack: true }], [30, { Ack: false, A1: false, A3: false }], [40, { Ack: true }]], [[5, { First: 3, Horn: true, Alarm: true }], [15, { First: 3 }], [25, { Horn: false, Alarm: true }], [35, { First: 3, Alarm: false }], [45, { First: 0 }]]);
check("Average of the sensors that work", [[0, { T1: 21, T2: 23, T3: 150 }], [10, { T1: 99, T2: 99 }]], [[5, { Average: 22, Working: 2, SensorAlarm: true }], [15, { Average: 22, Working: 0 }]]);
check("Lost communication", [[10, { Heartbeat: 1, BmsSetpoint: 21 }]], [[5, { Online: false, Setpoint: 23 }], [20, { Online: true, Setpoint: 21 }], [600, { Online: false, Setpoint: 23 }]]);
check("Highest of four zone demands", [[0, { Zone1: 5, Zone3: 40, Zone4: 12 }]], [[5, { Highest: 40, Zone: 3 }]]);
check("Daily times from a midnight signal", [[10, { Midnight: true }], [20, { Midnight: false }]], [[5, { Occupied: true, ClockOK: false }], [21600, { Occupied: false, ClockOK: true }], [28800, { Occupied: true }], [68000, { Occupied: false }], [88000, { Occupied: true, ClockOK: false }]]);
test("every library example is tried here", () => assert.deepEqual(titles.filter(t => !tried.has(t)), []));
test("the list on top links every example", () => { const top = examples.slice(0, examples.indexOf("---\n\n## ")); assert.equal([...top.matchAll(/\]\(#/g)].length, titles.length); });
test("every loop, or by time: the table in the reference", () => {
  const part = language.slice(language.indexOf("### Every loop, or by time")), src = part.match(/```c\n([^]*?)```/)[1];
  const rows = [...part.matchAll(/^\| (\d+) ms \| (\d+) \| (\d+) \| (\d+) \| (\d+) \|/gm)];
  assert.equal(rows.length, 3);
  for (const [, scan, ...want] of rows) {
    const e = new Engine(); e.call("init");
    const r = e.call("apply", { program: { scan_ms: +scan, scripts: [{ name: "S", src }], objects: [{ id: 1, type: "Script:S", name: "a" }], links: [] } });
    assert.ok(r.ok, r.error);
    e.call("step", { seconds: 10 });
    const live = e.call("live");
    assert.deepEqual(["Loops", "LevelByLoop", "Seconds", "LevelByTime"].map(n => Math.round(live.find(x => x.slot === n).v * 100) / 100), want.map(Number), scan + " ms");
  }
});
