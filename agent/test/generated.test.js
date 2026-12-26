// The files the controller serves are generated. Fail when one is out of date.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { gunzipSync } from "node:zlib";
import { createHash } from "node:crypto";
import { sourceHash } from "../scripts/build-sim.js";

const read = f => readFileSync(new URL("../../" + f, import.meta.url));
const text = b => b.toString("utf8").replace(/\r\n/g, "\n");

test("main/ai_sim.wasm was built from the current engine sources", () => {
  assert.equal(sourceHash(), text(read("agent/sim/source.sha256")).trim(), "run: npm run build");
});

test("main/ai.js and main/ide.js were built from the current agent sources", async t => {
  let bundle;
  try { ({ bundle } = await import("../scripts/build-web.js")); } catch { return t.skip("needs npm install (esbuild)"); }
  const files = (await bundle(false)).flatMap(r => r.outputFiles);
  assert.ok(text(read("main/ai.js")) === files[0].text, "run: npm run build");
  assert.ok(text(read("main/ide.js")) === files[1].text, "run: npm run build");
});

test("the Windows copy of the page matches main/", () => {
  const copies = { "assets_win.c": ["index.html", "app.js", "route.js", "dashboard.js", "style.css", "ide.js", "ai_sim.wasm"], "assets_ai_win.c": ["ai.js"] };
  for (const [file, names] of Object.entries(copies)) {
    const c = text(read("port/win/src/" + file));
    for (const f of names) {
      const bytes = c.match(new RegExp(`_binary_${f.replace(".", "_")}_gz_start\\[\\] = \\{([^}]*)\\}`))[1].match(/0x\w\w/g).map(Number);
      const copy = gunzipSync(Buffer.from(bytes)), original = read("main/" + f);
      assert.ok(f.endsWith(".wasm") ? copy.equals(original) : text(copy) === text(original), `${f}: run python port/win/tools/gen_assets.py`);
    }
  }
});

test("the page's script policy allows its one inline script, and there are no inline handlers", () => {
  const html = text(read("main/index.html")), inline = [...html.matchAll(/<script>([^]*?)<\/script>/gi)].map(m => m[1]);
  assert.equal(inline.length, 1);
  const hash = createHash("sha256").update(inline[0]).digest("base64");
  assert.ok(text(read("main/web_server.c")).includes(`'sha256-${hash}'`), `main/web_server.c needs 'sha256-${hash}'`);
  assert.doesNotMatch(html, /<[^>]+ on[a-z]+=/);
  for (const f of ["main/app.js", "main/dashboard.js", "main/ide.js", "main/ai.js"]) assert.doesNotMatch(text(read(f)), /<[a-z]+ [^>`]*\bon(click|load|error|input|change)=/, f);
});
