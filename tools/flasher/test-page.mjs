// node test-page.mjs <ESP_Engine-flasher.html>: drives the page in Chromium against a simulated ESP32-S3 that
// speaks the ROM loader's serial protocol over a fake Web Serial port. Needs Playwright.
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { createRequire } from "node:module";
import { readFileSync } from "node:fs";
import { inflateSync } from "node:zlib";
import { pathToFileURL } from "node:url";
import { resolve } from "node:path";
const need = createRequire(import.meta.url), chrome = process.env.CI ? { channel: "chrome" } : {};      // GitHub's machines have Chrome
const { chromium } = need(process.env.CI ? "playwright-core" : "playwright");

const file = resolve(process.argv[2]), html = readFileSync(file, "utf8"), version = html.match(/versions:\["([\d.]+)"/)[1];
const parts = [...html.slice(html.indexOf(`"${version}":[`)).matchAll(/addr:(\d+),md5:"\w+",b64:"([^"]+)"/g)].slice(0, 3).map(m => [Number(m[1]), Buffer.from(m[2], "base64")]);
const u32 = (...v) => { const b = Buffer.alloc(4 * v.length); v.forEach((x, i) => b.writeUInt32LE(x >>> 0, 4 * i)); return b; };

// The board: flash, loader and console. feed() takes the bytes the page sends and gives those it answers.
class Board {
  constructor({ app, table = true, magic = 9, jam = false, bad = false }) {
    this.flash = Buffer.alloc(0x1a0000, 0xff); this.magic = magic; this.jam = jam; this.bad = bad; this.erased = false; this.resets = 0; this.typed = ""; this.mode = "run"; this.stub = false; this.in = [];
    if (table) parts[1][1].copy(this.flash, 0x8000);
    for (let i = 0x9000; i < 0x2f000; i++) this.flash[i] = i * 7 + (i >> 8);                    // program, Wi-Fi, token
    this.nvs = Buffer.from(this.flash.subarray(0x9000, 0x30000));
    if (app !== undefined) { parts[2][1].copy(this.flash, 0x30000); this.flash.fill(0, 0x30030, 0x30050); this.flash.write(app, 0x30030, "latin1"); }
  }
  signals(s) {
    const was = this.rts;
    if ("dataTerminalReady" in s) this.dtr = s.dataTerminalReady;
    if ("requestToSend" in s) this.rts = s.requestToSend;
    {
      // Through a USB chip the lines are EN and BOOT. The native port resets on RTS without DTR, and remembers DTR without RTS
      const reset = this.native ? this.rts && !this.dtr && !this.held : was && !this.rts, load = this.native ? this.wanted : this.dtr;
      if (this.native) { this.held = this.rts && !this.dtr; if (!this.rts) this.wanted = this.dtr; }
      if (reset) { this.resets++; this.stub = false; this.in = []; this.mode = load ? "load" : "run"; return Buffer.from(this.mode === "load" ? "\r\nboot:0x0 (DOWNLOAD(USB/UART0))\r\nwaiting for download\r\n" : "\r\nboot:0x8 (SPI_FAST_FLASH_BOOT)\r\n"); }
    }
    return Buffer.alloc(0);
  }
  slip(b) { const o = [0xc0]; for (const x of b) x === 0xc0 ? o.push(0xdb, 0xdc) : x === 0xdb ? o.push(0xdb, 0xdd) : o.push(x); return Buffer.from([...o, 0xc0]); }
  reply(op, val = 0, data = Buffer.alloc(0)) { const body = Buffer.concat([data, Buffer.alloc(this.stub ? 2 : 4)]), h = Buffer.from([1, op, body.length & 255, body.length >> 8]); return this.slip(Buffer.concat([h, u32(val), body])); }
  feed(bytes) {
    if (this.mode === "run") {
      const t = Buffer.from(bytes).toString("latin1"); this.typed += t; const line = t.trim();
      return Buffer.from("\r\nesp> " + line + "\r\n" + (line === "host" ? "hostname: esp32\r\n" : "ok\r\n"));
    }
    const out = [];
    for (const x of bytes) {
      if (x !== 0xc0) { this.in.push(x); continue; }
      if (!this.in.length) continue;
      const p = []; for (let i = 0; i < this.in.length; i++) p.push(this.in[i] === 0xdb ? (this.in[++i] === 0xdc ? 0xc0 : 0xdb) : this.in[i]);
      this.in = []; out.push(this.packet(Buffer.from(p)));
    }
    return Buffer.concat(out);
  }
  packet(p) {
    if (this.reading) { if (p.length === 4 && p.readUInt32LE() === this.reading.length) { const d = this.reading; this.reading = null; return this.slip(createHash("md5").update(d).digest()); } return Buffer.alloc(0); }
    const op = p[1], d = p.subarray(8), a = i => d.readUInt32LE(4 * i);
    switch (op) {
      case 8: return Buffer.concat(Array(8).fill(this.reply(8, this.stub ? 0 : 0x20120707)));
      case 10: return this.reply(op, { 0x40001000: this.magic, 0x60007044: 0xaabbccdd, 0x60007048: 0x1122 }[a(0)] ?? 0);
      case 6: { const r = this.reply(op); this.stub = true; return Buffer.concat([r, this.slip(Buffer.from("OHAI"))]); }
      case 208: this.flash.fill(0xff); this.erased = true; return this.reply(op);
      case 16: this.at = a(3); this.size = a(0); this.z = []; if (this.size) this.flash.fill(0xff, this.at & ~4095, this.at + this.size + 4095 & ~4095); return this.reply(op);
      case 17: { this.z.push(d.subarray(16, 16 + a(0)));
        try { const w = inflateSync(Buffer.concat(this.z)); assert.equal(w.length, this.size); w.copy(this.flash, this.at); if (this.bad) this.flash[this.at + 40] ^= 1; } catch (e) { if (e.code !== "Z_BUF_ERROR") throw e; }
        return this.reply(op); }
      case 19: { const m = createHash("md5").update(this.flash.subarray(a(0), a(0) + a(1))).digest(); return this.reply(op, 0, m); }
      case 210: if (this.jam) return Buffer.alloc(0); this.reading = Buffer.from(this.flash.subarray(a(0), a(0) + a(1))); return Buffer.concat([this.reply(op), this.slip(this.reading)]);
      default: return this.reply(op);
    }
  }
}

const browser = await chromium.launch(chrome);
async function run(name, board, use, pid = 0x7523) {
  board.native = pid === 0x1001;
  const page = await browser.newPage({ viewport: { width: 900, height: 1300 } }), asked = [];
  page.on("dialog", d => { asked.push(d.message()); return d.accept(); });
  page.on("pageerror", e => assert.fail(name + ": " + e.stack));
  await page.exposeFunction("boardFeed", b => [...board.feed(b)]);
  await page.exposeFunction("boardSignals", s => [...board.signals(s)]);
  await page.addInitScript(pid => {
    let ctl;
    const push = b => { for (let i = 0; i < b.length;) { const n = 1 + Math.floor(Math.random() * 700); ctl?.enqueue(new Uint8Array(b.slice(i, i + n))); i += n; } };
    const port = {
      getInfo: () => ({ usbVendorId: 0x303a, usbProductId: pid }), readable: null, writable: null,
      stream() { this.readable = new ReadableStream({ start(c) { ctl = c; }, cancel: () => this.stream() }); },      // as Web Serial does: a new one after a cancel
      async open() { if (this.readable) throw new Error("already open"); this.stream(); this.writable = new WritableStream({ write: async b => push(await boardFeed([...b])) }); },
      async close() { if (this.readable?.locked || this.writable?.locked) throw new Error("locked"); this.readable = this.writable = null; ctl = null; },
      async setSignals(s) { push(await boardSignals(s)); },
    };
    Object.defineProperty(navigator, "serial", { value: { requestPort: async () => port } });
  }, pid);
  await page.goto(pathToFileURL(file).href);
  await page.click("#connectBtn");
  await page.waitForFunction(() => /Connected|only\.|failed/.test(document.querySelector("#connStatus").textContent), null, { timeout: 12000 }).catch(async e => { throw new Error(await page.locator("#connStatus").innerText() + " / " + (await page.locator("#log").innerText()).slice(-600)); });
  const text = s => page.locator(s).innerText();
  await use({ page, text, asked, keep: () => page.locator("input[value=keep]").isDisabled().then(x => !x), done: () => page.waitForFunction(() => /^(Done|.*failed)/.test(document.querySelector("#flashStatus").textContent), null, { timeout: 40000 }).then(() => text("#flashStatus")) });
  await page.close(); console.log("ok  " + name);
}
const written = b => { for (const [at, d] of parts) assert.ok(b.flash.subarray(at, at + d.length).equals(d), "at 0x" + at.toString(16)); };
const kept = b => b.flash.subarray(0x9000, 0x30000).equals(b.nvs);
const update = (from, pid) => { const b = new Board({ app: from }); return run(`update from ${from}${pid === 0x1001 ? ", native USB" : ""} keeps the program`, b, async t => {
  assert.match(await t.text("#connStatus"), new RegExp("ESP32-S3.*ESP_Engine " + (from === "b61d024" ? "2.0.0" : from)));
  assert.equal(await t.text("#flashBtn"), "Update"); if (process.env.SHOT && pid === 0x1001) await t.page.screenshot({ path: process.env.SHOT, fullPage: true });
  const resets = b.resets; await t.page.click("#flashBtn"); assert.match(await t.done(), /^Done.*keeps its program/);
  written(b); assert.ok(kept(b) && !b.erased); assert.equal(b.resets, resets + 1); assert.equal(b.mode, "run"); assert.equal(b.typed, ""); assert.deepEqual(t.asked, []);
}, pid); };
const only = (name, b, why, erase) => run(name, b, async t => {
  assert.ok(!await t.keep()); assert.match(await t.text("#keepNote"), why); assert.equal(await t.text("#flashBtn"), "Erase & flash");
  if (!erase) return;
  await t.page.fill("#provSsid", "Plant"); await t.page.fill("#provPass", "secret pass"); await t.page.fill("#provTok", "Tok-12345");
  await t.page.click("#flashBtn"); assert.match(await t.done(), /^Done.*provisioned as ESP32_CCDD/);
  written(b); assert.ok(b.erased && b.flash.subarray(0x9000, 0x30000).every(x => x === 0xff)); assert.match(b.typed, /wifi_set "Plant" "secret pass"\r.*host "ESP32_CCDD"\r.*auth set "Tok-12345"\r/s);
  assert.equal(t.asked.length, b.nvsApp ? 1 : 0);
});
const old = new Board({ app: "v1.8.3" }); old.nvsApp = true;
const pick = process.argv[3];                                             // to run one test: 0, 1, ...
const all = [
  () => update("b61d024", 0x7523), () => update("2.0.5", 0x1001), () => update(version, 0x7523),
  () => only("new board: erase, flash and provision", new Board({ table: false }), /no ESP_Engine/, true),
  () => only("1.8.3: erase after a question", old, /has 1\.8\.3/, true),
  () => only("newer firmware is not replaced in place", new Board({ app: "2.99.0" }), /newer/),
  () => only("unknown build", new Board({ app: "0123abc" }), /does not know/),
  () => only("other partition table", new Board({ app: "2.0.5", table: false }), /divided/),
  () => run("another chip is refused", new Board({ magic: 0x2ce0806f }), async t => { assert.match(await t.text("#connStatus"), /ESP32-C6.*only/); assert.ok(await t.page.locator("#flashBtn").isDisabled()); }),
  () => { const b = new Board({ app: "2.0.5", bad: true }); return run("a write that went wrong is reported", b, async t => { await t.page.click("#flashBtn"); assert.match(await t.done(), /failed: MD5/); }); },
];
const tests = pick ? [all[pick]] : all;
let failed = 0;
await Promise.all([0, 1, 2, 3].map(async () => { for (let f; (f = tests.shift());) await f().catch(e => { failed++; console.log("FAIL " + e.stack); }); }));
await browser.close(); process.exit(failed ? 1 : 0);
