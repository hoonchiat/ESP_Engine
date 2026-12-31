// The ASHRAE check: looks at a program, without any AI, and says for each control item whether it is there, missing, or for
// the engineer to decide. It follows wires and runs the setpoints in the simulator; it never says that a building complies.
import { callEngine, slotOf, slotsOf, valuePoint, useScripts, REMOTE_IN } from "./catalog.js";
import { fromProgram, toProgram } from "./draft.js";
import { unitsOf } from "./plan.js";

const NOT_ROOM = /supply|discharge|duct|mixed|return|outdoor|outside|ambient|pipe|water|coil|chw|hw|leaving|entering|flue|oat|sat|mat|rat|dat/i;
const OUTDOOR = /outdoor|outside|ambient|oat/i, SUPPLY = /supply|discharge|sat\b|dat\b/i;
const list = names => names.length > 3 ? names.slice(0, 3).join(", ") + " …" : names.join(", ");

export function ashraeCheck(program) {
  const d = program.links?.[0]?.srcSlot !== undefined && typeof program.links[0].src === "string" ? program : fromProgram(program);
  useScripts(d);
  const items = [], say = (standard, topic, state, text, objects = []) => items.push({ standard, topic, state, text, objects: [...new Set(objects)] });
  const MET = "met", NO = "not met", ASK = "engineer";
  const obj = new Map(d.objects.map(o => [o.name, o])), of = type => d.objects.filter(o => o.type === type);
  const val = (o, s) => o.slots[s] ?? slotOf(o.type, s)?.def;
  const src = (o, slot) => d.links.find(l => l.dst === o.name && l.dstSlot === slot);
  const uses = (o, slot) => d.links.filter(l => l.src === o.name && (!slot || l.srcSlot === slot));
  // Everything a slot depends on
  const up = (o, slot) => { const seen = new Set(), go = (n, s) => { for (const l of d.links) if (l.dst === n && (!s || l.dstSlot === s) && !seen.has(l.src)) { seen.add(l.src); go(l.src); } }; go(o.name, slot); return [...seen].map(n => obj.get(n)); };
  const LOGIC = ["And", "Or", "Not", "Xor", "OnDelay", "OffDelay", "SRLatch", "BooleanSwitch"];
  const permits = (o, slot, seen = new Set()) => { const l = src(o, slot), s = l && obj.get(l.src);              // a switch-off, not a setpoint, that follows the schedule
    return !!s && !seen.has(s) && (s.type === "Supervisor" || LOGIC.includes(s.type) && slotsOf(s.type, "in").some(x => permits(s, x.name, seen.add(s)))); };
  const down = (o, slot) => { const seen = new Set(), go = (n, s) => { for (const l of d.links) if (l.src === n && (!s || l.srcSlot === s) && !seen.has(l.dst)) { seen.add(l.dst); go(l.dst); } }; go(o.name, slot); return [...seen].map(n => obj.get(n)); };
  const isTemp = o => o?.type === "UniversalInput" && !(val(o, "sigType") > 2), temps = d.objects.filter(isTemp);
  const alarms = o => ["BACnetBV", "BoardBinaryOutput", "BinaryOutput"].includes(o.type);
  const F = unitsOf(d, "") === "imperial", deg = F ? "°F" : "°C", K = F ? "°F" : "K", need = F ? 5 : 3, num = v => +v.toFixed(1);

  if (!d.objects.length) return { items, units: null };
  // ---- the schedule ----
  const sup = of("Supervisor")[0], contact = d.objects.filter(o => ["UniversalContact", "BinaryInput", "RemoteBinaryInput"].includes(o.type) && /occup|schedule|time ?clock/i.test(o.name));
  if (sup) say("90.1", "Schedule", MET, "The BMS gives the schedule. Holidays, weekly times and optimum start are set there; the engineer checks them.", [sup.name]);
  else if (contact.length) say("90.1", "Schedule", ASK, "Occupancy comes from a contact. Does whatever switches it follow a schedule?", contact.map(o => o.name));
  else say("90.1", "Schedule", NO, "Nothing gives an occupied and an unoccupied time. A Supervisor object takes them from the BMS.");
  if (sup) {
    const ok = val(sup, "timeoutMin") > 0 && down(sup, "fault").some(alarms);
    say("90.1", "Lost BMS", ok ? MET : NO, ok ? `An alarm comes when the BMS has not written for ${num(val(sup, "timeoutMin"))} minutes.` : "Nobody is told when the BMS stops writing: set timeoutMin and wire fault to an alarm.", [sup.name]);
  }
  // ---- room setpoints ----
  const loops = [];                                                                          // [heating?, source of the setpoint, object]
  const room = l => l && isTemp(obj.get(l.src)) && l.srcSlot === "out" && !NOT_ROOM.test(l.src);
  const point = (o, slot) => { const l = src(o, slot); return l ? [obj.get(l.src).id, l.srcSlot] : val(o, slot); };
  for (const o of d.objects) {
    if (o.type === "Tstat" && room(src(o, "cv"))) loops.push([val(o, "action") === 1, point(o, "sp"), o.name]);
    if (o.type === "PID" && room(src(o, "pv"))) loops.push([true, point(o, "sp"), o.name]);
    if (o.type === "PID" && room(src(o, "sp"))) loops.push([false, point(o, "pv"), o.name]);
  }
  const heats = loops.filter(l => l[0]), cools = loops.filter(l => !l[0]);
  const watch = loops.map(l => l[1]).filter(Array.isArray);
  const at = mode => {
    let row = [];
    if (watch.length) {
      const pt = sup && valuePoint(sup), events = sup ? [{ t: 0, bac: [pt, val(sup, "inst"), pt === "BV" ? mode === 1 : mode] }] : [];
      const r = callEngine("run", { program: toProgram(d), duration: 5, every: 5, events, watch });
      if (!r.ok || r.eventError) return null;
      row = r.samples.at(-1);
    }
    let i = 0; const v = loops.map(l => Array.isArray(l[1]) ? +row[i++] : l[1]), pick = h => v.filter((_, k) => loops[k][0] === h);
    return { cool: Math.min(...pick(false)), heat: Math.max(...pick(true)) };
  };
  const names = loops.map(l => l[2]);
  if (heats.length && cools.length) {
    const occ = at(1), un = sup && at(2);
    if (!occ) say("90.1", "Heating and cooling apart", ASK, "The setpoints could not be worked out. Check that they are at least " + need + " " + K + " apart.", names);
    else {
      const gap = occ.cool - occ.heat, met = gap >= need - 0.05;
      say("90.1", "Heating and cooling apart", met ? MET : NO, `Occupied: heating below ${num(occ.heat)} ${deg}, cooling above ${num(occ.cool)} ${deg}, ${num(gap)} ${K} apart. ${met ? "The usual minimum is" : "The usual minimum, with some exceptions, is"} ${need} ${K}.`, names);
      if (un) {
        const wide = un.cool > occ.cool + 0.05 && un.heat < occ.heat - 0.05, enabled = names.every(n => permits(obj.get(n), "enable"));
        say("90.1", "Setback when unoccupied", wide || enabled ? MET : NO, wide ? `Unoccupied: heating below ${num(un.heat)} ${deg}, cooling above ${num(un.cool)} ${deg}. The engineer checks the values.` : enabled ? "Heating and cooling are off when unoccupied. Is protection against frost needed?" : "The setpoints are the same when unoccupied.", names);
      }
    }
  } else if (loops.length) say("90.1", "Heating and cooling apart", ASK, `Only ${heats.length ? "heating" : "cooling"} is controlled here. If other equipment does the ${heats.length ? "cooling" : "heating"} of this room, check that the setpoints are at least ${need} ${K} apart.`, names);
  else say("90.1", "Heating and cooling apart", ASK, `No room temperature is controlled here. The rule of ${need} ${K} between heating and cooling is for the thermostats of the rooms.`);
  const fans = d.objects.filter(o => /BinaryOutput$|AnalogOutput$/.test(o.type) && /fan/i.test(o.name));
  if (!loops.length && sup) {
    const ok = fans.some(f => up(f).includes(sup));
    say("90.1", "Off when unoccupied", ok ? MET : fans.length ? NO : ASK, ok ? "The fan follows the schedule." : fans.length ? "The fan does not depend on the schedule." : "No fan was found.", fans.map(f => f.name));
  }
  // ---- outdoor air ----
  const vents = of("Ventilation"), dampers = d.objects.filter(o => o.type.endsWith("AnalogOutput") && /damper|economi/i.test(o.name) && !/return|exhaust|relief|box|zone|bypass/i.test(o.name));
  for (const v of vents) {
    const flow = val(v, "givenFlow") > 0 || val(v, "area") * val(v, "perArea") + val(v, "people") * val(v, "perPerson") > 0, both = flow && val(v, "measured");
    say("62.1", "Minimum outdoor air", both ? MET : NO, both ? "The airflow is entered, and the damper position was measured. The engineer checks the airflow." : `Still to do: ${[!flow && "the engineer enters the airflow", !val(v, "measured") && "the balancing contractor measures the damper position"].filter(Boolean).join("; ")}.`, [v.name]);
    const occ = up(v, "occupied").some(o => ["Supervisor", "Schedule"].includes(o.type)) || up(v, "occupied").some(o => /occup/i.test(o.name));
    say("62.1", "Outdoor air when unoccupied", occ ? MET : NO, occ ? "The minimum outdoor air stops when the room is unoccupied and during warm-up." : "The minimum outdoor air does not depend on the schedule: wire occupied.", [v.name]);
    const co2 = val(v, "co2High") > 0 && src(v, "co2");
    say("62.1", "CO2 control", ASK, co2 ? "Outdoor air follows CO2. The engineer checks the limits, and that the rooms may be ventilated by CO2." : "Outdoor air does not follow CO2. It is required for some crowded rooms.", [v.name]);
  }
  if (!vents.length) say("62.1", "Minimum outdoor air", dampers.length ? NO : ASK, dampers.length ? "There is an outdoor damper, but no Ventilation object, so nobody can see which airflow it is for." : "This program controls no outdoor air. Check how the rooms get theirs.", dampers.map(o => o.name));
  // ---- economizer ----
  const oat = temps.filter(o => OUTDOOR.test(o.name)), econ = dampers.filter(x => up(x).some(o => oat.includes(o)));
  const mech = d.objects.some(o => /cool|chw|chilled|comp/i.test(o.name) && /Output$/.test(o.type));
  if (econ.length) say("90.1", "Economizer", ASK, "Outdoor air is used for cooling, depending on the outdoor temperature. The engineer sets the limit for the climate zone.", econ.map(o => o.name));
  else if (mech && !d.objects.some(o => o.type === "ZoneRequests")) say("90.1", "Economizer", ASK, "No economizer was found. It is required above a certain cooling capacity, depending on the climate zone.");
  // ---- air handlers ----
  const supply = temps.filter(o => SUPPLY.test(o.name) && !/water|pipe/i.test(o.name)), box = of("ZoneRequests").length > 0;
  const air = box ? [] : d.objects.filter(o => o.type === "PID" && ["sp", "pv"].some(s => supply.some(t => src(o, s)?.src === t.name)));
  if (air.length) {
    const moves = o => ["Reset", "TrimRespond", "CurveFit", "Formula", "SequenceLinear"].includes(o.type) || o.type === "PID";
    const reset = air.some(o => ["sp", "pv"].some(s => { const l = src(o, s); return l && !supply.some(t => t.name === l.src) && up(o, s).some(moves); }));
    say("90.1", "Supply temperature reset", reset ? MET : NO, reset ? "The supply temperature setpoint changes with the need. The engineer checks its limits." : "The supply temperature setpoint is fixed. Some systems are exempt.", air.map(o => o.name));
  }
  const press = d.objects.filter(o => o.type === "UniversalInput" && val(o, "sigType") > 2 && /press|static|dsp/i.test(o.name) && !/filter/i.test(o.name));
  const duct = d.objects.filter(o => o.type === "PID" && press.some(t => src(o, "pv")?.src === t.name));
  if (duct.length) {
    const ok = duct.some(o => up(o, "sp").some(x => x.type === "TrimRespond"));
    say("90.1", "Duct pressure reset", ok ? MET : NO, ok ? "The duct pressure setpoint follows the requests of the zones." : "The duct pressure setpoint does not follow the zones. Needed where the zones report to the controller.", duct.map(o => o.name));
    if (of("RequestTotal").length) {
      const open = d.objects.filter(o => REMOTE_IN.has(o.type) && !["ip1", "ip2", "ip3", "ip4"].some(s => val(o, s)));
      say("Guideline 36", "Requests of the zones", open.length ? NO : MET, open.length ? `Not connected to a box yet: ${list(open.map(o => o.name))}.` : "The requests of the zones are connected.", open.map(o => o.name));
    }
  }
  if (box) say("Guideline 36", "Requests to the air handler", MET, "This box tells its air handler how much it needs. The air handler must be connected to it.", of("ZoneRequests").map(o => o.name));
  const fdd = of("AirFaults");
  for (const f of fdd) {
    const ok = down(f, "any").some(alarms), ignored = val(f, "ignore") > 0;
    say("Guideline 36", "Fault detection", !ok ? NO : ignored ? ASK : MET, !ok ? "Faults are looked for, but nothing uses any, so no alarm comes." : ignored ? `Faults raise an alarm, except those set in ignore: ${[...String(val(f, "ignore"))].join(", ")}. Is that still right?` : "Leaking or stuck valves, a stuck damper and wrong sensors raise an alarm.", [f.name]);
  }
  if (!fdd.length && air.length) say("Guideline 36", "Fault detection", NO, "Nothing looks for leaking or stuck valves and dampers. An AirFaults object does.", air.map(o => o.name));
  else if (!fdd.length && !box && mech) say("Guideline 36", "Fault detection", ASK, "Not possible without a supply temperature sensor. Some rooftop units need it by code.");
  // ---- BACnet, and what no program can show ----
  const srv = of("BACnetServer");
  say("135", "BACnet", srv.length ? ASK : NO, srv.length ? `The controller is BACnet device ${val(srv[0], "instance")}. The number must be unique on the network. The product is not BTL certified.` : "There is no BACnetServer object, so the BMS cannot reach this controller.", srv.map(o => o.name));
  say("All", "Edition and exceptions", ASK, "Which edition of each standard applies, the climate zone and the exceptions are decided by the engineer and the local authority.");
  return { items, units: F ? "imperial" : "metric" };
}
export function ashraeText({ items }, name = "") {
  const n = s => items.filter(i => i.state === s).length;
  return [`ASHRAE check${name ? " of " + name : ""}: ${n("met")} met, ${n("not met")} not met, ${n("engineer")} for the engineer`, "", ...items.map(i => `[${i.state}] ${i.standard}, ${i.topic}: ${i.text}${i.objects.length ? ` (${i.objects.join(", ")})` : ""}`),
    "", "This checks the control program only. It does not show that a building complies with a standard."].join("\n");
}
