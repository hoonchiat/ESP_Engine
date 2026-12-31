// Runs the Windows program and checks it over HTTP: the page, the AI files, a real
// application, a live change and a restart. Uses its own empty data folder, so your saved
// program is not touched.   node port/win/tools/smoke.mjs build-win/web_engine.exe
import { spawn } from "node:child_process";
import { mkdtempSync, readFileSync } from "node:fs";
import { createSocket } from "node:dgram";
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
// The bytes as given, for what fetch() will not send. Resolves with the whole reply, "" if the program hung up.
const raw = (text, { pause = 0, wait = 15000 } = {}) => new Promise(resolve => {
  const s = connect(port, "127.0.0.1"); let answer = "";
  const t = setTimeout(() => s.destroy(), wait);
  s.on("data", d => { answer += d; }); s.on("error", () => {}); s.on("close", () => { clearTimeout(t); resolve(answer); });
  s.on("connect", async () => { if (!pause) return s.write(text); for (const c of text) { if (s.destroyed) return; s.write(c); await sleep(pause); } });
});
const request = (path, { body, host = `127.0.0.1:${port}`, ...headers } = {}) => raw(`${body === undefined ? "GET" : "POST"} ${path} HTTP/1.1\r\nHost: ${host}\r\n` +
  Object.entries(headers).map(([k, v]) => `${k}: ${v}\r\n`).join("") + (body === undefined ? "\r\n" : `Content-Length: ${body.length}\r\n\r\n${body}`));
// What a BMS sends and gets back: the APDU of the answer.
const bacnet = 47899, MODE = { occupied: 1, unoccupied: 2, warmUp: 3 };
const ask = apdu => new Promise((resolve, reject) => {
  const s = createSocket("udp4"), t = setTimeout(() => { s.close(); reject(new Error("no BACnet answer")); }, 5000);
  s.on("message", m => { clearTimeout(t); s.close(); resolve(m.subarray(6)); });
  s.send(Buffer.from([0x81, 0x0a, 0, apdu.length + 6, 0x01, 0x04, ...apdu]), bacnet, "127.0.0.1");
});
const msv0 = [0x0c, 0x04, 0xc0, 0, 0];                       // object type 19, instance 0
// WriteProperty of the Present_Value of MSV0, null to let go. True when it was accepted.
const writeMode = async value => (await ask([0x00, 0x05, 1, 15, ...msv0, 0x19, 85, 0x3e, ...(value === null ? [0x00] : [0x21, value]), 0x3f, 0x49, 8]))[0] === 0x20;
const readMSV = prop => ask([0x00, 0x05, 1, 12, ...msv0, 0x19, prop]);
const code = r => +(/^HTTP\/1\.1 (\d+)/.exec(r)?.[1] ?? 0);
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
const out = async (name, slot = "out") => {
  const id = (await json("/api/program")).objects.find(o => o.name === name).id;
  const v = await json(`/api/slotval?id=${id}&slot=${slot}`);
  return v.b ?? v.v;
};
const until = async (what, ok) => { for (let i = 0; i < 75; i++) { if (await ok()) return console.log("ok  " + what); await sleep(200); } throw new Error("never happened: " + what); };

try {
  await start();
  for (const f of ["index.html", "app.js", "route.js", "dashboard.js", "style.css", "ide.js", "ai.js", "ai_sim.wasm", "favicon.ico"]) {
    const got = Buffer.from(await (await get(f === "index.html" ? "/" : "/" + f)).arrayBuffer());
    const want = readFileSync(new URL("../../../main/" + f, import.meta.url));
    assert.ok(/\.(wasm|ico)$/.test(f) ? got.equals(want) : got.toString().replace(/\r\n/g, "\n") === want.toString().replace(/\r\n/g, "\n"), f);
  }
  console.log("ok  serves the page and the AI files");
  const meta = await json("/api/meta");
  assert.ok(meta.ai && meta.bench);
  console.log(`ok  ESP_Engine ${meta.version ?? ""} on ${meta.chip}, AI panel on`);

  const fcu = applyEdits(emptyDraft(), [...example("fcu").edits, { op: "update", name: "BACnet", set: { port: bacnet } }]).draft;
  assert.match(await slowPost("/api/program", toProgram(fcu)), /^HTTP\/1\.1 200[^]*"ok":true/);
  console.log("ok  takes a program that arrives slowly");
  await post("/api/board", { ui: [1, 27] });
  await until("a fan coil unit runs: 27 C opens the cooling valve, occupied until the BMS writes", async () => await out("CoolValve") > 50 && await out("FanStart") === true);

  // The server starts up to 0.3 s after the program; one datagram sent before that is lost.
  await until("the BACnet server is up on the port of the program", async () => { const b = await json("/api/bacnet"); return b.running && b.port === bacnet; });
  const mode = () => out("Schedule", "mode");
  assert.ok(await writeMode(MODE.unoccupied));
  await until("the BMS schedule switches to unoccupied", async () => await mode() === MODE.unoccupied);
  assert.ok(await writeMode(MODE.warmUp));
  await until("and to warm-up", async () => await mode() === MODE.warmUp && await out("Schedule", "warmUp") === true);
  for (const bad of [0, 5]) assert.equal(await writeMode(bad), false, "state " + bad);
  assert.match((await readMSV(110)).toString("latin1"), /Occupied.*Unoccupied.*Warm-up.*Cool-down/s);
  assert.deepEqual([...(await readMSV(85)).subarray(-3)], [0x21, MODE.warmUp, 0x3f]);
  console.log("ok  the states have names, and a state that does not exist is refused");
  assert.ok(await writeMode(null));
  await until("without a value from the BMS it is occupied again", async () => await mode() === MODE.occupied);

  const sched = (await json("/api/program")).objects.find(o => o.name === "Schedule").id;
  const timeout = v => post("/api/slot", { id: sched, slot: "timeoutMin", value: v });
  assert.ok(await writeMode(MODE.unoccupied));
  await until("unoccupied before the BMS goes away", async () => await mode() === MODE.unoccupied);
  await timeout(0.05);
  await until("a BMS that stops writing: occupied with an alarm", async () => await mode() === MODE.occupied && await out("Schedule", "fault") === true && await out("Alarm") === true);
  assert.equal((await readMSV(85)).at(-2), MODE.unoccupied, "the BMS still reads what it wrote");
  assert.ok(await writeMode(MODE.unoccupied));
  await until("the same value again ends the alarm", async () => await mode() === MODE.unoccupied && await out("Alarm") === false);
  await timeout(15);
  assert.ok(await writeMode(null));
  await until("and occupied again", async () => await mode() === MODE.occupied);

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
  assert.ok(await writeMode(MODE.unoccupied));
  await until("the schedule says unoccupied", async () => await mode() === MODE.unoccupied);
  await post("/api/program?keep=1&rev=" + (await json("/api/program")).rev, toProgram(scripted));
  await sleep(500);
  assert.equal(await mode(), MODE.unoccupied);
  console.log("ok  a live change keeps what the BMS wrote");
  const mine = async () => { const id = (await json("/api/program")).objects.find(o => o.name === "Mine").id; return (await json(`/api/slotval?id=${id}&slot=Out`)).v; };
  await until("a script runs beside the other objects", async () => await mine() === 128);
  await post("/api/script", { name: "Demo", src: src.replace("Add = 1", "Add = 1 \"plus\"") });
  await until("a changed script restarts and keeps its saved variable", async () => await mine() === 228);
  assert.equal((await fetch(base + "/api/script", { method: "POST", body: JSON.stringify({ name: "Demo", src: "loop() { x = 1; }" }) })).status, 400);

  // What a web site, a stranger on the network or a broken client may try
  const slot = JSON.stringify({ id: 60000, slot: "a", value: 1 });      // no such object: 400 when it gets through
  assert.equal(code(await request("/api/slot", { body: slot })), 400);
  assert.equal(code(await request("/api/slot", { body: slot, Origin: base })), 400);
  assert.equal(code(await request("/api/slot", { body: slot, Origin: "http://evil.example" })), 403);
  assert.equal(code(await request("/api/slot", { body: slot, Origin: "null" })), 403);
  assert.equal(code(await request("/api/slot", { body: slot, host: "rebind.evil.example", Origin: "http://rebind.evil.example" })), 403);
  assert.equal(code(await request("/api/slot", { body: slot, host: "esp32.local", Origin: "http://esp32.local" })), 400);
  const cors = async o => /Access-Control-Allow-Origin: (.*)\r/.exec(await request("/api/meta", { Origin: o }))?.[1];
  assert.equal(await cors("http://192.168.1.20"), "http://192.168.1.20");
  assert.equal(await cors("https://evil.example"), undefined);
  assert.equal(await cors("http://8.8.8.8"), undefined);
  const upgrade = o => raw(`GET /ws HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nOrigin: ${o}\r\n\r\n`, { wait: 1500 });
  assert.match(await upgrade(base), /"slot"/);
  assert.doesNotMatch(await upgrade("http://evil.example"), /"slot"/);
  console.log("ok  other web sites can neither change nor read anything");
  for (const path of ["/api/slot", "/api/edit", "/api/program", "/api/script", "/api/peersubs", "/api/board"])
    for (const c of ["[", '{"a":', '"', "\0"]) assert.ok([200, 400, 413].includes(code(await request(path, { body: c.repeat(120) }))), path + " " + c);
  assert.equal(code(await request("/api/program", { body: "[".repeat(60000) })), 400);
  assert.equal(code(await request("/api/slot", { body: "x".repeat(513) })), 413);
  console.log("ok  deeply nested, broken and oversized requests are refused");
  const t0 = Date.now(), slow = [raw("GET / HTTP/1.1\r\nX: " + "y".repeat(200), { pause: 200, wait: 25000 })];
  assert.equal(code(await request("/api/status")), 200);
  await Promise.all(slow);
  assert.ok(Date.now() - t0 < 14000, "a trickled request kept its place");
  const t1 = Date.now();
  assert.doesNotMatch(await raw(`POST /api/program HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 60000\r\n\r\n` + "y".repeat(200), { pause: 200, wait: 25000 }), / 200 /);
  assert.ok(Date.now() - t1 < 14000, "a trickled body kept the server busy");
  assert.equal(code(await request("/api/status")), 200);
  console.log("ok  a sender that trickles is cut off");
  assert.ok(meta.relay);
  for (const b of ["{}", '{"id":7}', '{"id":-1}', '{"key":"a\\r\\nX: 1","body":"{}"}', '{"key":"","body":"{}"}', JSON.stringify({ key: "k".repeat(256), body: "{}" })]) assert.equal(code(await request("/api/relay", { body: b })), 400, b);
  assert.equal(code(await request("/api/relay", { body: "{}", Origin: "http://evil.example" })), 403);
  console.log("ok  the AI relay refuses bad requests and other web sites");
  const page = await get("/");
  assert.match(page.headers.get("content-security-policy"), /script-src 'self'/);

  const token = "smoke-Test-91", say = t => child.stdin.write(t + "\n"), bearer = t => request("/api/slot", { body: slot, Authorization: "Bearer " + t });
  say("auth set 1234"); say("auth set " + token);
  await until("the console sets a device token", () => output.includes("auth: rejected") && output.includes("auth: set"));
  assert.ok(!output.includes(token), "the token is on the screen");
  assert.equal(code(await request("/api/slot", { body: slot })), 401);
  assert.equal(code(await bearer(token)), 400);
  assert.equal(code(await request("/api/slot", { body: slot, Authorization: "Bearer " + token, host: "plant.example.com", Origin: "http://plant.example.com" })), 400);
  for (let i = 0; i < 10; i++) assert.equal(code(await bearer("wrong-" + i)), 401);
  assert.equal(code(await bearer(token)), 429);
  assert.equal(code(await request("/api/slot", { body: slot })), 401);
  say("auth clear"); await until("ten wrong tokens in a row have to wait", () => output.includes("auth: none"));

  await sleep(2500);                                          // the saver waits for a quiet second
  assert.equal(await stop(), 0, "exit code");
  await start();
  assert.equal((await json("/api/program")).objects.length, scripted.objects.length);
  console.log("ok  the program is still there after a restart");
  await until("after a restart it is occupied until the BMS writes again", async () => await mode() === MODE.occupied);
  await post("/api/board", { ui: [1, 27] });
  await until("the script is still there, with its saved variable", async () => await mine() === 328);
  await stop();
  process.exit(0);
} catch (e) {
  console.error("FAILED: " + e.message + "\n--- program output ---\n" + output.slice(-3000));
  child?.kill();
  process.exit(1);
}
