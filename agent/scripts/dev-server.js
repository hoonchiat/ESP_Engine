#!/usr/bin/env node
// A stand-in controller for trying the wiresheet without hardware: the real web page and
// the real engine code (as WebAssembly), running in real time.
//   npm run dev [port] [program.json]
import { createServer } from "node:http";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { loadEngine, Engine } from "../src/engine.js";

const main = f => readFileSync(new URL("../../main/" + f, import.meta.url));
const FILES = { "/": ["index.html", "text/html; charset=utf-8"], "/app.js": ["app.js", "text/javascript"], "/route.js": ["route.js", "text/javascript"],
  "/dashboard.js": ["dashboard.js", "text/javascript"], "/style.css": ["style.css", "text/css"], "/ai.js": ["ai.js", "text/javascript"], "/ide.js": ["ide.js", "text/javascript"], "/ai_sim.wasm": ["ai_sim.wasm", "application/wasm"], "/favicon.ico": ["favicon.ico", "image/x-icon"] };

// The policy of the real controller, so that the page is tried under the same rules
export const CSP = [...main("web_server.c").toString().match(/"Content-Security-Policy",\n([^;]*?;[^]*?)\);/)[1].matchAll(/"([^"]*)"/g)].map(m => m[1]).join("");

export async function startServer({ port = 0, program, host = "127.0.0.1" } = {}) {
  await loadEngine(main("ai_sim.wasm"));
  const engine = new Engine(), sockets = new Set(), posts = [];
  engine.call("init");
  if (program) { const r = engine.call("apply", { program }); if (!r.ok) throw new Error(r.error); }
  let dashboard = { widgets: [] };

  const post = {
    "/api/program": (b, q) => q.get("keep") === "1" ? engine.call("update", { program: b, rev: +(q.get("rev") ?? -1) }) : engine.call("apply", { program: b }),
    "/api/edit": b => engine.call("edit", { body: b }),
    "/api/slot": b => engine.call("event", { slot: [b.id, b.slot, b.value] }),
    "/api/expr": b => engine.call("expr", b),
    "/api/script": b => engine.call("script", { body: b }),
    "/api/board": b => engine.call("event", b),
    "/api/dashboard": b => { dashboard = b; return { ok: true }; },
    "/api/peersubs": () => ({ ok: true }),
  };
  const get = {
    "/api/meta": () => ({ ...engine.call("meta"), ai: true, bench: true }),
    "/api/program": () => engine.call("program"),
    "/api/exec": () => engine.call("exec"),
    "/api/scripts": () => engine.call("scripts"),
    "/api/script": q => engine.call("scriptlive", { id: +q.get("id") }),
    "/api/dashboard": () => dashboard,
    "/api/peers": () => [],
  };
  const server = createServer((req, res) => {
    const url = new URL(req.url, "http://x"), send = (code, type, body) => { res.writeHead(code, { "content-type": type, "content-security-policy": CSP }); res.end(body); };
    const json = o => send(o.conflict ? 409 : o.ok === false ? 400 : 200, "application/json", JSON.stringify(o));
    if (req.method === "GET" && FILES[url.pathname]) return send(200, FILES[url.pathname][1], main(FILES[url.pathname][0]));
    // nosemgrep: unsafe-dynamic-method -- Development only; a pathname starts with "/", as our keys do.
    if (req.method === "GET" && get[url.pathname]) return json(get[url.pathname](url.searchParams));
    if (req.method !== "POST" || !post[url.pathname]) return send(404, "text/plain", "not found");
    let body = "";
    req.on("data", d => { body += d; });
    req.on("end", () => {
      let r;
      // nosemgrep: unsafe-dynamic-method -- The same.
      try { r = post[url.pathname](JSON.parse(body || "{}"), url.searchParams); } catch (e) { r = { ok: false, error: e.message }; }
      posts.push({ path: url.pathname + url.search, ok: r.ok !== false });
      json(r);
    });
  });
  server.on("upgrade", (req, s) => {
    const key = createHash("sha1").update(req.headers["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
    s.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${key}\r\n\r\n`);
    sockets.add(s);
    s.on("close", () => sockets.delete(s)); s.on("error", () => s.destroy()); s.resume();
  });
  const frame = text => {
    const b = Buffer.from(text), h = b.length < 126 ? Buffer.from([0x81, b.length]) : Buffer.alloc(b.length < 65536 ? 4 : 10);
    if (h.length === 4) { h[0] = 0x81; h[1] = 126; h.writeUInt16BE(b.length, 2); }
    if (h.length === 10) { h[0] = 0x81; h[1] = 127; h.writeBigUInt64BE(BigInt(b.length), 2); }
    return Buffer.concat([h, b]);
  };
  let last = Date.now(), n = 0;
  const timer = setInterval(() => {
    const now = Date.now(), seconds = Math.min(1, (now - last) / 1000);
    const dt = engine.call("program").scan_ms / 1000, scans = Math.floor(seconds / dt);
    if (scans) { engine.call("step", { seconds: scans * dt }); last += scans * dt * 1000; if (now - last > 1000) last = now; }
    if (n++ % 5 === 0 && sockets.size) { const f = frame(JSON.stringify(engine.call("live"))); for (const s of sockets) s.write(f); }
  }, 50);
  await new Promise(r => server.listen(port, host, r));
  return { url: `http://${host}:${server.address().port}`, engine, posts, close: () => { clearInterval(timer); for (const s of sockets) s.destroy(); server.closeAllConnections(); server.close(); } };
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const [port, file] = process.argv.slice(2), j = file && JSON.parse(readFileSync(file, "utf8"));
  const s = await startServer({ port: +port || 8080, program: j && (j.program || j) });
  console.log("Wiresheet with the real engine, simulated terminals: " + s.url);
}
