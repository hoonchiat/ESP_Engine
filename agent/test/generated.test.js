// The files the controller serves are generated. Fail when one is out of date.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { gunzipSync } from "node:zlib";
import { sourceHash } from "../scripts/build-sim.js";

const read = f => readFileSync(new URL("../../" + f, import.meta.url));
const text = b => b.toString("utf8").replace(/\r\n/g, "\n");

test("main/ai_sim.wasm was built from the current engine sources", () => {
  assert.equal(sourceHash(), text(read("agent/sim/source.sha256")).trim(), "run: npm run build");
});

test("main/ai.js was built from the current agent sources", async t => {
  let bundle;
  try { ({ bundle } = await import("../scripts/build-web.js")); } catch { return t.skip("needs npm install (esbuild)"); }
  const r = await bundle(false);
  assert.ok(text(read("main/ai.js")) === r.outputFiles[0].text, "run: npm run build");
});

test("the Windows copy of the page matches main/", () => {
  const c = text(read("port/win/src/assets_win.c"));
  for (const f of ["index.html", "app.js", "route.js", "dashboard.js", "style.css"]) {
    const bytes = c.match(new RegExp(`_binary_${f.replace(".", "_")}_gz_start\\[\\] = \\{([^}]*)\\}`))[1].match(/0x\w\w/g).map(Number);
    assert.ok(text(gunzipSync(Buffer.from(bytes))) === text(read("main/" + f)), `${f}: run python port/win/tools/gen_assets.py`);
  }
});
