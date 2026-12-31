// Writes valid inputs for tests/fuzz.c to start from.   node fuzz_seeds.mjs BACNET|ENGINE|SCRIPT <folder>
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
const [what, dir] = process.argv.slice(2), root = new URL("../", import.meta.url);
let n = 0;
const put = b => writeFileSync(join(dir, `seed-${n++}`), b);
const text = f => readFileSync(new URL(f, root), "utf8");
const scripts = () => [...text("docs/v2/SCRIPT_EXAMPLES.md").matchAll(/```c\n([^]*?)```/g), ...text("docs/v2/SCRIPT_FUNCTIONS.md").matchAll(/```c\n([^]*?)```/g)].map(m => m[1]);
if (what === "BACNET") {
  const hex = s => Buffer.from(s.replace(/ /g, ""), "hex"), oid = (t, i) => ((t * 0x400000 + i) >>> 0).toString(16).padStart(8, "0");
  const apdus = [
    "10 08", "10 08 0a 00 01 1b 03 ff ff", "10 07 3d 05 00 41 49 2d 30", `10 07 2c ${oid(0, 0)}`,           // Who-Is, Who-Has
    ...[75, 77, 85, 87, 104, 110, 111, 74, 22, 36, 81, 117, 371].flatMap(p => [[0, 0], [1, 0], [2, 1], [4, 0], [5, 2], [19, 0], [8, 260001]].map(([t, i]) => `00 05 01 0c 0c ${oid(t, i)} ` + (p < 256 ? `19 ${p.toString(16).padStart(2, "0")}` : "1a 01 73"))),
    `00 05 01 0c 0c ${oid(8, 260001)} 19 4c 29 03`, `00 05 01 0c 0c ${oid(1, 0)} 19 57 29 08`, `00 05 01 0c 0c ${oid(8, 260001)} 19 98`,
    `00 05 01 0e 0c ${oid(8, 260001)} 1e 09 08 1f`, `00 05 01 0e 0c ${oid(2, 1)} 1e 09 08 1f 0c ${oid(0, 1)} 1e 09 55 09 6f 1f`,
    `00 05 01 0f 0c ${oid(2, 1)} 19 55 3e 44 41 a0 00 00 3f 49 08`, `00 05 01 0f 0c ${oid(5, 1)} 19 55 3e 91 01 3f`, `00 05 01 0f 0c ${oid(2, 1)} 19 55 3e 00 3f`, `00 05 01 0f 0c ${oid(19, 0)} 19 55 3e 21 03 3f 49 08`, `00 05 01 0c 0c ${oid(19, 0)} 19 6e 29 02`,
    `00 05 01 0f 0c ${oid(0, 1)} 19 51 3e 11 3f`, `00 05 01 0f 0c ${oid(0, 1)} 19 16 3e 44 3f 00 00 00 3f`,
    `00 05 01 05 09 12 1c ${oid(2, 1)} 29 00 39 3c`, "00 05 01 11 19 01", "00 05 01 11 09 05 19 01 2d 07 00 73 65 63 72 65 74", "00 05 01 14 09 00", "00 05 01 14 09 00 1d 07 00 73 65 63 72 65 74",
    "10 06 a4 7e 0c 1a 06 b4 0a 1e 00 00",
  ].map(hex);
  for (const a of apdus) for (const f of [4, 5]) put(Buffer.concat([Buffer.from([f]), a]));
  for (const a of apdus.slice(0, 20)) put(Buffer.concat([Buffer.from([12, 0x81, 10, 0, a.length + 6, 1, 4]), a]));
} else if (what === "SCRIPT") { for (const s of scripts()) put(s); for (const v of ["3e28", "-3e28", "9.3e18", "1e99"]) put(`config float K = ${v};\noutput float Y;\nloop() { Y = K; }\n`); for (const s of ["X * a + b", "(X > a) * (Y + Z) / W % 3 ^ 2"]) put(s); }
else {
  const o = (id, type, slots = {}, more = {}) => ({ id, type, name: "o" + id, x: 1, y: 2, slots, ...more });
  const src = scripts()[0];
  const program = { scan_ms: 100, scripts: [{ name: "S", src }], links: [{ src: 1, srcSlot: "out", dst: 2, dstSlot: "a" }],
    objects: [o(1, "AnalogInput"), o(2, "Add", { b: 2 }), o(3, "PID"), o(4, "Script:S"), o(5, "Formula", {}, { expr: "X+1" }), o(6, "Schedule"), o(7, "RemoteAnalogInput", { ip1: 10 }), o(8, "Psychrometric", { temp: 75, rh: 50, imperial: true, altitude: 5000 }), o(10, "Supervisor", { inst: 1 }), o(11, "Ventilation", { area: 100, people: 10, perPerson: 4, perArea: 0.5, ez: 0.8, co2: 700, co2Low: 600, co2High: 1000, areaPos: 15 }), o(12, "ZoneRequests", { temp: 27, coolSP: 24, coolLoop: 100, flow: 10, flowSP: 40, damper: 100 }), o(13, "RequestTotal", { temp1: 3, ok2: false }), o(14, "TrimRespond", { requests: 4, trim: -12, respond: 15, respondMax: 32, stepMin: 0.02, delayMin: 0.02 }), o(15, "AirFaults", { supply: 12, mixed: 20, ret: 24, outdoor: 10, supplySP: 18, heat: 100, damper: 20, modeMin: 0, delayMin: 0.01, ignore: 21 })] };
  const p = JSON.stringify(program);
  for (const k of [0, 1]) put(String.fromCharCode(48 + k) + p);
  for (const e of [{ op: "addObj", obj: o(9, "And") }, { op: "delObj", id: 2 }, { op: "addLink", link: program.links[0] }, { op: "delLink", dst: 2, dstSlot: "a" }, { op: "move", id: 1, x: 5, y: 6 }, { op: "rename", id: 1, name: "q" }, { op: "scan", ms: 50 }]) put("2" + JSON.stringify(e));
  for (const e of [{ name: "S", src }, { name: "S", rename: "T", src }, { name: "S", delete: true }]) put("3" + JSON.stringify(e));
  for (const e of [{ slot: [1, "scale", 2] }, { ui: [1, 5] }, { contact: [1, true] }, { bac: ["AV", 1, 5] }, { bac: ["MSV", 1, 3] }, { silent: ["MSV", 1] }]) put("4" + JSON.stringify(e));
  put("5" + JSON.stringify({ id: 5, expr: "X*2" }));
}
