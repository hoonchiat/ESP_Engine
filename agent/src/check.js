// Checks the engine does not make itself. Errors block the draft; warnings are shown.
import { catalog, slotOf, slotsOf, typeOf, BOARD, valuePoint, NOT_FOR_BOARD, callEngine, useScripts, isScript, REMOTE_IN } from "./catalog.js";
import { toProgram } from "./draft.js";

// known: messages the sheet already had before the change. They are not the change's fault,
// so they come back as warnings instead of blocking it.
export function checkDraft(d, known = new Set()) {
  const cat = catalog(), warnings = [];
  useScripts(d);
  let errors = [];
  const wired = (o, slot) => d.links.some(l => l.dst === o.name && l.dstSlot === slot);
  const used = (o, slot) => d.links.some(l => l.src === o.name && (!slot || l.srcSlot === slot));
  const val = (o, slot) => o.slots[slot] ?? slotOf(o.type, slot)?.def;

  if (d.objects.length > cat.maxObjs) errors.push(`${d.objects.length} objects; the controller holds ${cat.maxObjs}`);
  if (d.links.length > cat.maxLinks) errors.push(`${d.links.length} wires; the controller holds ${cat.maxLinks}`);
  if (!(d.scan_ms >= 10 && d.scan_ms <= 60000)) errors.push(`scan time ${d.scan_ms} ms is outside 10-60000`);

  const seen = new Map();
  const claim = (key, o) => {
    if (seen.has(key)) errors.push(`${key} is used by both ${seen.get(key)} and ${o.name}`);
    else seen.set(key, o.name);
  };
  for (const s of d.scripts || []) if (!d.objects.some(o => o.type === "Script:" + s.name)) warnings.push(`script ${s.name}: no object uses it`);
  for (const o of d.objects) {
    const t = typeOf(o.type);
    if (!t) { errors.push(`${o.name}: unknown type "${o.type}"`); continue; }
    for (const [k, v] of Object.entries(o.slots)) {
      const sd = slotOf(o.type, k);
      if (!sd) errors.push(`${o.name}: ${o.type} has no slot "${k}"`);
      else if (sd.type === "float" && typeof v !== "number") errors.push(`${o.name}.${k} must be a number`);
    }
    if (NOT_FOR_BOARD.has(o.type)) warnings.push(`${o.name}: ${o.type} uses ESP32 pins or writes into another controller, not the UI/AO/DO terminals`);

    const b = BOARD[o.type];
    if (b) {
      const ch = val(o, "ch"), n = cat.board[b.term.toLowerCase()];
      if (ch === -1) warnings.push(`${o.name}: no ${b.term} terminal assigned`);
      else if (!Number.isInteger(ch) || ch < 1 || ch > n) errors.push(`${o.name}: ${b.term}${ch} does not exist; the board has ${b.term}1-${b.term}${n}`);
      else claim(`${b.term}${ch}`, o);
      const inst = val(o, b.inst), max = b.term === "UI" ? 15 : 7;
      if (inst !== -1) {
        if (!Number.isInteger(inst) || inst < 0 || inst > max) errors.push(`${o.name}: ${b.inst} must be -1 or 0-${max}`);
        else claim(`BACnet ${b.bac}${inst}`, o);
      }
    }
    if (valuePoint(o)) {
      const inst = val(o, "inst");
      if (!Number.isInteger(inst) || inst < 0 || inst > 7) errors.push(`${o.name}: inst must be 0-7`);
      else claim(`BACnet ${valuePoint(o)}${inst}`, o);
    }
    if (o.type === "Supervisor") {
      if (![1, 2, 3, 4].includes(val(o, "fallback"))) errors.push(`${o.name}: fallback must be 1 (occupied), 2 (unoccupied), 3 (warm-up) or 4 (cool-down)`);
      if (!(val(o, "timeoutMin") >= 0 && val(o, "timeoutMin") <= 1440)) errors.push(`${o.name}: timeoutMin must be 0 to 1440`);
      else if (!val(o, "timeoutMin")) warnings.push(`${o.name}: timeoutMin is 0, so nobody notices when the BMS stops writing`);
      else if (used(o) && !used(o, "fault")) warnings.push(`${o.name}: nothing uses its fault signal, so a lost BMS raises no alarm`);
      if (!(val(o, "afterMin") >= 0 && val(o, "afterMin") <= 1440)) errors.push(`${o.name}: afterMin must be 0 to 1440`);
    }

    // Priority inputs only act when they are wired: a typed-in value does nothing.
    for (const p of ["in1", "in5", "in16"]) {
      if (isScript(o.type) || !slotOf(o.type, p) || wired(o, p)) continue;
      if (o.slots[p]) errors.push(`${o.name}.${p} has a value but no wire, so it does nothing; wire it, or use relinqDef`);
      else if (wired(o, "en" + p.slice(2))) errors.push(`${o.name}.en${p.slice(2)} is wired but ${p} is not, so it does nothing`);
    }
    if (o.type === "BoardAnalogOutput" || o.type === "BoardBinaryOutput") {
      if (!["in1", "in5", "in16"].some(p => wired(o, p))) warnings.push(`${o.name}: nothing controls this output`);
    } else if (t.category === "control" && !used(o) && o.type !== "ZoneRequests") warnings.push(`${o.name}: its result is not used`);
    else if (t.category === "input" && !used(o) && val(o, b?.inst) === -1) warnings.push(`${o.name}: this input is not used`);

    if (t.category === "control" && !["Formula", "Ventilation", "RequestTotal", "ZoneRequests", "AirFaults"].includes(o.type)) {
      const loose = slotsOf(o.type, "in").filter(s => !wired(o, s.name) && o.slots[s.name] === undefined && s.name !== "enable" && !(o.type === "Select") && s.name !== "reset");
      if (loose.length) warnings.push(`${o.name}: ${loose.map(s => s.name).join(", ")} not wired and left at the default`);
    }
    if (o.type === "PID") {
      if (!(val(o, "outMin") < val(o, "outMax"))) errors.push(`${o.name}: outMin must be below outMax`);
      if (val(o, "Kp") < 0 || val(o, "Ki") < 0) warnings.push(`${o.name}: negative gain; swap sp and pv instead`);
    }
    if (o.type === "Hysteresis" && !(val(o, "lowLimit") < val(o, "highLimit"))) errors.push(`${o.name}: lowLimit must be below highLimit`);
    if (o.type === "Tstat") {
      if (!(val(o, "diff") > 0)) errors.push(`${o.name}: diff must be above 0`);
      if (![0, 1].includes(val(o, "action"))) errors.push(`${o.name}: action must be 0 (cooling) or 1 (heating)`);
    }
    if (o.type === "OffDelay") warnings.push(`${o.name}: OffDelay is on for its full delay after every power-up, even if its input was never on`);
    if (o.type === "Reset" && val(o, "inLow") === val(o, "inHigh")) errors.push(`${o.name}: inLow and inHigh are the same`);
    if (o.type === "CurveFit") {
      const n = val(o, "nPts");
      if (!Number.isInteger(n) || n < 2 || n > 15) errors.push(`${o.name}: nPts must be 2-15`);
      else for (let k = 2; k <= n; k++) if (!(val(o, "x" + k) > val(o, "x" + (k - 1)))) { errors.push(`${o.name}: x values must rise`); break; }
    }
    if (o.type === "UniversalInput") {
      const sig = val(o, "sigType");
      if (![0, 1, 2, 3, 4].includes(sig)) errors.push(`${o.name}: sigType must be 0-4`);
      if (sig >= 3 && val(o, "scaleLow") === val(o, "scaleHigh")) errors.push(`${o.name}: scaleLow and scaleHigh are the same`);
      if (used(o, "out") && !used(o, "fault") ) warnings.push(`${o.name}: control uses this sensor but nothing uses its fault signal`);
    }
    if (o.type === "Psychrometric") {
      const max = val(o, "imperial") ? 16400 : 5000;
      if (val(o, "altitude") < -max / 10 || val(o, "altitude") > max) errors.push(`${o.name}: altitude must be ${-max / 10} to ${max} ${val(o, "imperial") ? "ft" : "m"}`);
      if (used(o) && !used(o, "fault")) warnings.push(`${o.name}: control uses this object but nothing uses its fault signal`);
    }
    if (o.type === "Ventilation") {
      const [lo, hi] = [val(o, "co2Low"), val(o, "co2High")];
      for (const s of ["area", "people", "perPerson", "perArea", "givenFlow"]) if (!(val(o, s) >= 0)) errors.push(`${o.name}: ${s} must not be negative`);
      if (!(val(o, "ez") > 0 && val(o, "ez") <= 2)) errors.push(`${o.name}: ez must be above 0 and at most 2`);
      if (!(val(o, "areaPos") >= 0 && val(o, "areaPos") <= 100)) errors.push(`${o.name}: areaPos must be 0 to 100 %`);
      if (!wired(o, "occupied")) warnings.push(`${o.name}: occupied is not wired, so it asks for outdoor air at all times`);
      if (lo || hi) {
        if (!(hi > lo && lo >= 400)) errors.push(`${o.name}: co2Low must be 400 ppm or more, and co2High above it`);
        if (!wired(o, "co2")) errors.push(`${o.name}: it has CO2 limits but no sensor on co2`);
        else if (!wired(o, "co2OK")) warnings.push(`${o.name}: co2OK is not wired; use Not(fault of the CO2 sensor), so that a failed sensor gives full outdoor air`);
        if (!val(o, "areaPos") && used(o, "position")) warnings.push(`${o.name}: areaPos is 0 (not measured), so CO2 does not reduce the damper position`);
      } else if (wired(o, "co2")) warnings.push(`${o.name}: co2 is wired but co2Low and co2High are not set, so it does nothing`);
      const todo = [];
      if (!val(o, "givenFlow") && !(val(o, "area") * val(o, "perArea") + val(o, "people") * val(o, "perPerson") > 0)) todo.push("the engineer must enter the airflow (givenFlow), or area, people, perPerson and perArea from the standard");
      if (!val(o, "measured")) todo.push("the balancing contractor must measure the damper position (designPos) and tick measured");
      if (todo.length) warnings.push(`${o.name}: outdoor air is not set up yet: ${todo.join("; ")}`);
    }
    if (REMOTE_IN.has(o.type)) {
      if (used(o, "out") && !d.links.some(l => l.srcSlot === "online" && REMOTE_IN.has(d.objects.find(x => x.name === l.src)?.type) && d.links.some(m => m.src === o.name && m.srcSlot === "out" && m.dst === l.dst))) warnings.push(`${o.name}: what uses it does not know when the other controller is lost; use its online signal`);
    }
    if (o.type === "AirFaults") {
      const need = ["supply", "mixed", "ret", "outdoor", "heat", "cool", "damper"].filter(s => !wired(o, s)), v = s => val(o, s);
      if (need.some(s => !["heat", "cool", "damper"].includes(s))) errors.push(`${o.name}: wire ${need.join(", ")}; it finds faults by comparing these temperatures and commands`);
      else if (need.length) warnings.push(`${o.name}: ${need.join(", ")} not wired; right only if the unit has no such part`);
      if (!wired(o, "supplySP") && v("follow") > 0) errors.push(`${o.name}: supplySP is not wired; wire the supply temperature setpoint, or set follow to 0 when there is none`);
      if (!(v("delayMin") >= 0 && v("delayMin") <= 600 && v("modeMin") >= 0 && v("modeMin") <= 600)) errors.push(`${o.name}: delayMin and modeMin must be 0 to 600 minutes`);
      for (const s of ["fanRise", "supplyErr", "mixedErr", "outdoorErr", "minDiff", "flowErr", "follow"]) if (!(v(s) >= 0)) errors.push(`${o.name}: ${s} must not be negative`);
      const skip = String(v("ignore")), CODES = ["sensors", "coolLeak", "heatLeak", "noHeat", "noCool", "both", "offSetpoint", "economizer"];
      if (skip !== "0" && !(/^[1-8]+$/.test(skip) && [...skip].every((c, i) => !i || c > skip[i - 1]))) errors.push(`${o.name}: ignore lists the codes to leave out, 1 to 8 in rising order; 8 leaves out economizer, 27 leaves out coolLeak and offSetpoint; it is not a bit mask`);
      else if (skip !== "0") warnings.push(`${o.name}: never reports ${[...skip].map(c => `${c} ${CODES[c - 1]}`).join(", ")}`);
      if (!wired(o, "enable")) warnings.push(`${o.name}: enable is not wired; wire it to the proven fan`);
      if (!wired(o, "sensorBad")) warnings.push(`${o.name}: sensorBad is not wired; wire the alarm of failed temperature sensors to it, or a failed sensor looks like another fault`);
      if (!used(o, "any")) warnings.push(`${o.name}: nothing uses any, so its faults raise no alarm`);
    }
    if (o.type === "TrimRespond") {
      const [lo, hi, start, trim, respond] = ["min", "max", "start", "trim", "respond"].map(s => val(o, s));
      if (!(lo < hi)) errors.push(`${o.name}: min must be below max`);
      else if (!(start >= lo && start <= hi)) errors.push(`${o.name}: start must be between min and max`);
      if (!(trim * respond < 0)) errors.push(`${o.name}: trim and respond must have opposite signs`);
      if (val(o, "respondMax") * respond < 0) errors.push(`${o.name}: respondMax must have the sign of respond`);
      if (!(val(o, "stepMin") > 0 && val(o, "delayMin") >= 0 && val(o, "ignore") >= 0)) errors.push(`${o.name}: stepMin must be above 0; delayMin and ignore must not be negative`);
      if (!wired(o, "enable")) warnings.push(`${o.name}: enable is not wired; wire it to the proven fan, so that every start begins at "start"`);
    }
    if (o.type === "ZoneRequests") {
      if (!(val(o, "high") > val(o, "medium") && val(o, "medium") > 0)) errors.push(`${o.name}: high must be above medium, and medium above 0`);
      if (!(val(o, "importance") >= 0 && val(o, "tempSec") >= 0 && val(o, "pressSec") >= 0)) errors.push(`${o.name}: importance and times must not be negative`);
      for (const s of ["temp", "coolSP", "coolLoop", "damper"]) if (!wired(o, s)) errors.push(`${o.name}: ${s} is not wired`);
      if (wired(o, "flow") !== wired(o, "flowSP")) errors.push(`${o.name}: wire flow and flowSP together`);
      if (!wired(o, "enable")) warnings.push(`${o.name}: enable is not wired; without occupancy an empty zone also asks for air`);
    }
    if (o.type === "RequestTotal") {
      for (const n of [1, 2, 3, 4]) if ((wired(o, "temp" + n) || wired(o, "press" + n)) && !wired(o, "ok" + n)) errors.push(`${o.name}: ok${n} is not wired; use the online output of that box, so that a lost box counts as no request`);
      if (!used(o, "lost")) warnings.push(`${o.name}: nothing uses its lost signal, so a lost box raises no alarm`);
      if (!(val(o, "lostSec") >= 0)) errors.push(`${o.name}: lostSec must not be negative`);
    }
    if (o.type === "Formula") {
      if (!o.expr) errors.push(`${o.name}: Formula has no expression`);
      else if (o.expr.length > cat.maxExpr) errors.push(`${o.name}: expression is ${o.expr.length} characters; the limit is ${cat.maxExpr}`);
      else for (const v of "XYZW") {
        const uses = new RegExp(`\\b${v}\\b`, "i").test(o.expr);
        if (uses && !wired(o, v) && o.slots[v] === undefined) warnings.push(`${o.name}: ${v} is in the formula but is not wired`);
        if (!uses && wired(o, v)) warnings.push(`${o.name}: ${v} is wired but is not in the formula`);
      }
    }
  }

  const open = d.objects.filter(o => REMOTE_IN.has(o.type) && !(val(o, "remId") >= 0 && val(o, "remIdx") >= 0 && val(o, "ip1") > 0)).map(o => o.name);
  if (open.length) warnings.push(`Not connected yet: ${open.join(", ")}. Choose the other controller, its object and the slot in the properties of each`);
  const points = d.objects.filter(o => valuePoint(o)).map(o => o.name);
  if (points.length && !d.objects.some(o => o.type === "BACnetServer")) warnings.push(`There is no BACnetServer object, so the BMS cannot reach ${points.slice(0, 3).join(", ")}${points.length > 3 ? " and others" : ""}`);

  // The engine has the last word: load the draft into it.
  let feedback = [];
  warnings.push(...errors.filter(e => known.has(e)));
  errors = errors.filter(e => !known.has(e));
  if (!errors.length) {
    const r = callEngine("run", { program: toProgram(d), duration: 0, watch: [] });
    if (!r.ok) errors.push(`the engine rejected it: ${r.error}`);
    else {
      const name = new Map(d.objects.map(o => [o.id, o.name]));
      feedback = r.exec.backEdges.map(e => `${name.get(e.src)} -> ${name.get(e.dst)}`);
    }
  }
  return { errors, warnings, feedback };
}
