// Runs the Windows program and checks it over HTTP: the page, the AI files, a real
// application, a live change and a restart. Uses its own empty data folder, so your saved
// program is not touched.   node port/win/tools/smoke.mjs build-win/web_engine.exe
import { spawn } from "node:child_process";
import { mkdtempSync, readFileSync } from "node:fs";
import { connect } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import assert from "node:assert/strict";
import "../../../agent/src/node.js";
import { applyEdits, emptyDraft, toProgram } from "../../../agent/src/draft.js";
import { example } from "../../../agent/src/prompt.js";

const [exe, ...wrap] = process.argv.slice(2).reverse();      // "wine web_engine.exe" also works
const port = 8099, base = `http://127.0.0.1:${port}`;
const env = { ...process.env, LOCALAPPDATA: process.env.SMOKE_DATA || mkdtempSync(join(tmpdir(), "esp-engine-")) };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const get = async p => { const r = await fetch(base + p); assert.equal(r.status, 200, p); return r; };
const json = async p => (await get(p)).json();
const post = async (p, body) => { const r = await fetch(base + p, { method: "POST", body: JSON.stringify(body) }); const t = await r.text(); assert.equal(r.status, 200, `${p}: ${t}`); return t; };
// A browser may send the body a moment after the headers, and in pieces.
const slowPost = (p, body) => new Promise((resolve, reject) => {
  const data = Buffer.from(JSON.stringify(body)), half = data.length >> 1, s = connect(port, "127.0.0.1");
  let answer = "";
  s.on("data", d => { answer += d; }); s.on("error", reject); s.on("close", () => resolve(answer));
  s.on("connect", async () => {
    s.setNoDelay(true);
    s.write(`POST ${p} HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nContent-Type: application/json\r\nContent-Length: ${data.length}\r\n\r\n`);
    await sleep(300); s.write(data.subarray(0, half));
    await sleep(300); s.write(data.subarray(half));
  });
});
let child, output = "";

async function start() {
  const cmd = [...wrap.reverse(), exe, "--port", String(port)];
  wrap.reverse();
  child = spawn(cmd[0], cmd.slice(1), { env, stdio: ["pipe", "pipe", "pipe"] });
  child.on("error", e => { output += e; });
  for (const s of [child.stdout, child.stderr]) s.on("data", d => { output += d; });
  for (let i = 0; i < 100; i++) {
    assert.equal(child.exitCode, null, "the program stopped");
    try { await fetch(base + "/api/status"); return; } catch { await sleep(200); }
  }
  throw new Error("the web server did not start");
}
const stop = () => new Promise(r => { child.once("exit", code => r(code)); child.stdin.write("quit\n"); });
const out = async name => {
  const id = (await json("/api/program")).objects.find(o => o.name === name).id;
  const v = await json(`/api/slotval?id=${id}&slot=out`);
  return v.b ?? v.v;
};
const until = async (what, ok) => { for (let i = 0; i < 75; i++) { if (await ok()) return console.log("ok  " + what); await sleep(200); } throw new Error("never happened: " + what); };

try {
  await start();
  for (const f of ["index.html", "app.js", "route.js", "dashboard.js", "style.css", "ide.js", "ai.js", "ai_sim.wasm"]) {
    const got = Buffer.from(await (await get(f === "index.html" ? "/" : "/" + f)).arrayBuffer());
    const want = readFileSync(new URL("../../../main/" + f, import.meta.url));
    assert.ok(f.endsWith(".wasm") ? got.equals(want) : got.toString().replace(/\r\n/g, "\n") === want.toString().replace(/\r\n/g, "\n"), f);
  }
  console.log("ok  serves the page and the AI files");
  const meta = await json("/api/meta");
  assert.ok(meta.ai && meta.bench);
  console.log(`ok  ESP_Engine ${meta.version ?? ""} on ${meta.chip}, AI panel on`);

  const fcu = applyEdits(emptyDraft(), example("fcu").edits).draft;
  assert.match(await slowPost("/api/program", toProgram(fcu)), /^HTTP\/1\.1 200[^]*"ok":true/);
  console.log("ok  takes a program that arrives slowly");
  await post("/api/board", { ui: [1, 27] });
  await post("/api/board", { contact: [2, true] });
  await until("a fan coil unit runs: 27 C and occupied opens the cooling valve", async () => await out("CoolValve") > 50 && await out("FanStart") === true);

  const { rev } = await json("/api/program");
  const change = applyEdits(fcu, [{ op: "add", name: "Sum", type: "Add", set: { a: "@RoomTemp", b: 1 } }]).draft;
  const before = await out("CoolValve");
  await post(`/api/program?keep=1&rev=${rev}`, toProgram(change));
  assert.ok(await out("FanStart") === true && await out("CoolValve") >= before - 1, "outputs dropped during a live change");
  await until("a live change keeps the fan and the valve where they were", async () => Math.abs(await out("Sum") - 28) < 0.01);
  assert.equal((await fetch(`${base}/api/program?keep=1&rev=${rev}`, { method: "POST", body: JSON.stringify(toProgram(fcu)) })).status, 409);
  console.log("ok  a change based on an old sheet is refused");

  const src = "input float T;\noutput float Out;\nconfig float Add = 1;\nretain int starts;\nstart() { starts++; }\nloop() { Out = T + Add + 100 * starts; }\n";
  const scripted = applyEdits(change, [{ op: "script", name: "Demo", src }, { op: "add", name: "Mine", type: "Script:Demo", set: { T: "@RoomTemp" } }]).draft;
  await post("/api/program?keep=1&rev=" + (await json("/api/program")).rev, toProgram(scripted));
  const mine = async () => { const id = (await json("/api/program")).objects.find(o => o.name === "Mine").id; return (await json(`/api/slotval?id=${id}&slot=Out`)).v; };
  await until("a script runs beside the other objects", async () => await mine() === 128);
  await post("/api/script", { name: "Demo", src: src.replace("Add = 1", "Add = 1 \"plus\"") });
  await until("a changed script restarts and keeps its saved variable", async () => await mine() === 228);
  assert.equal((await fetch(base + "/api/script", { method: "POST", body: JSON.stringify({ name: "Demo", src: "loop() { x = 1; }" }) })).status, 400);

  await sleep(2500);                                          // the saver waits for a quiet second
  assert.equal(await stop(), 0, "exit code");
  await start();
  assert.equal((await json("/api/program")).objects.length, scripted.objects.length);
  console.log("ok  the program is still there after a restart");
  await post("/api/board", { ui: [1, 27] });
  await until("the script is still there, with its saved variable", async () => await mine() === 328);
  await stop();
  process.exit(0);
} catch (e) {
  console.error("FAILED: " + e.message + "\n--- program output ---\n" + output.slice(-3000));
  child?.kill();
  process.exit(1);
}
