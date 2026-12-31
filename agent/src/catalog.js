// The object catalogue comes from the engine itself, so it can never drift from the
// firmware's slot names, types and defaults.
import { Engine } from "./engine.js";

// A fresh engine for every question, so nothing carries over from one run to the next.
export const callEngine = (cmd, request) => new Engine().call(cmd, request);

let cached;
export function catalog() {
  if (cached) return cached;
  const m = callEngine("meta");
  m.byName = new Map(m.types.map(t => [t.name, t]));
  return (cached = m);
}

// Scripts are object types too, "Script:<name>", with the slots their text declares. They
// belong to one draft: everything that looks at a draft's slots calls useScripts(draft) first.
const compiled = new Map();                                 // text -> what the compiler says
export function compileScript(src) {
  if (!compiled.has(src)) { if (compiled.size > 200) compiled.clear(); compiled.set(src, callEngine("check", { src })); }
  return compiled.get(src);
}
let active = new Map();
export function useScripts(d) {
  active = new Map((d.scripts || []).map(s => ["Script:" + s.name, compileScript(s.src)]).filter(([, r]) => r.ok).map(([name, r]) => [name, { name, category: "control", slots: r.slots }]));
}
export const isScript = type => String(type).startsWith("Script:");
export const typeOf = name => active.get(name) || catalog().byName.get(name);
export const slotOf = (type, slot) => typeOf(type)?.slots.find(s => s.name === slot);
export const slotsOf = (type, dir) => (typeOf(type)?.slots || []).filter(s => s.dir === dir);
// The slot meant by a bare object name: "out", or PID's "cv".
export const mainOut = type => {
  const outs = slotsOf(type, "out").filter(s => !isScript(type) || s.name !== "fault");
  return (outs.find(s => s.name === "out" || s.name === "cv") || (outs.length === 1 ? outs[0] : null))?.name;
};

// Board points: which slot holds the BACnet instance, and which terminal family it uses.
export const BOARD = {
  UniversalInput:    { term: "UI", inst: "aiInst", bac: "AI" },
  UniversalContact:  { term: "UI", inst: "biInst", bac: "BI" },
  BoardAnalogOutput: { term: "AO", inst: "aoInst", bac: "AO" },
  BoardBinaryOutput: { term: "DO", inst: "boInst", bac: "BO" },
};
export const BACNET_VALUE = { BACnetAV: "AV", BACnetBV: "BV" };
// The BACnet value an object reads or commands, null when it has none. A Supervisor reads a Multi-state or a Binary Value.
export const valuePoint = o => o.type === "Supervisor" ? ((o.slots.binary ?? slotOf(o.type, "binary").def) ? "BV" : "MSV") : BACNET_VALUE[o.type] || null;
export const MODES = ["occupied", "unoccupied", "warm-up", "cool-down"];      // states 1 to 4
// Values read from another controller. The user picks which controller, object and slot in the page.
export const REMOTE_IN = new Set(["RemoteAnalogInput", "RemoteBinaryInput"]);
export const REMOTE_BIND = new Set(["ip1", "ip2", "ip3", "ip4", "remId", "remIdx"]);
// Objects tied to ESP32 pins, or that write into another controller: the AI does not use them.
export const NOT_FOR_BOARD = new Set(["BinaryInput", "AnalogInput", "BinaryOutput", "AnalogOutput", "RgbLed",
  "RemoteAnalogOutput", "RemoteBinaryOutput"]);
