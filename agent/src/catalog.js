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
export const typeOf = name => catalog().byName.get(name);
export const slotOf = (type, slot) => typeOf(type)?.slots.find(s => s.name === slot);
export const slotsOf = (type, dir) => (typeOf(type)?.slots || []).filter(s => s.dir === dir);
// The slot meant by a bare object name: "out", or PID's "cv".
export const mainOut = type => {
  const outs = slotsOf(type, "out");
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
// Objects tied to ESP32 pins or to another controller: the 16/8/8 board does not use them.
export const NOT_FOR_BOARD = new Set(["BinaryInput", "AnalogInput", "BinaryOutput", "AnalogOutput", "RgbLed",
  "RemoteAnalogInput", "RemoteBinaryInput", "RemoteAnalogOutput", "RemoteBinaryOutput"]);
