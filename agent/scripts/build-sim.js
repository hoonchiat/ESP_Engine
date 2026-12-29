// Compiles the firmware's own engine sources to WebAssembly: main/ai_sim.wasm, which the
// controller serves to the wiresheet page. Rerun after changing engine.c, objects.c,
// expr.c or script.c (npm test tells you when it is out of date).
// Needs zig as the C compiler: pip install ziglang, or set ZIG="path/to/zig".
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const agent = join(dirname(fileURLToPath(import.meta.url)), "..");
const root = join(agent, "..");
const p = (...a) => join(root, ...a);

const sources = ["agent/sim/engine_sim.c", "main/objects.c", "main/expr.c", "main/script.c",
  "port/win/src/hwsim.c", "port/win/src/stubs_net.c", "port/win/third_party/cjson/cJSON.c"];
const inputs = [...sources, "main/engine.c", "main/engine.h", "main/objects.h", "main/expr.h", "main/script.h", "main/board_io.h", "agent/sim/sdkconfig_sim.h"];
export const sourceHash = () => {
  const h = createHash("sha256");
  for (const f of inputs) h.update(readFileSync(p(f), "utf8").replace(/\r\n/g, "\n"));
  return h.digest("hex");
};

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const args = ["cc", "-target", "wasm32-wasi", "-mexec-model=reactor", "-Oz", "-flto", "-s", "-std=gnu11",
    "-Wall", "-Wno-unused-function", "-Wno-format-truncation",
    "-D_GNU_SOURCE", "-DESP_ENGINE_HOST_PORT", "-DESP_ENGINE_BOARD_IO", "-DCJSON_NESTING_LIMIT=16",
    "-include", p("agent/sim/sdkconfig_sim.h"),
    "-I", p("port/win/shim"), "-I", p("port/win/third_party/cjson"), "-I", p("main"),
    ...sources.map(f => p(f)), "-o", p("main/ai_sim.wasm")];
  const [cmd, ...pre] = process.env.ZIG ? [process.env.ZIG] : [process.platform === "win32" ? "python" : "python3", "-m", "ziglang"];
  try { execFileSync(cmd, [...pre, ...args], { stdio: "inherit" }); }
  catch { console.error("Simulator build failed. It needs zig: pip install ziglang"); process.exit(1); }
  writeFileSync(join(agent, "sim/source.sha256"), sourceHash() + "\n");
  console.log(`main/ai_sim.wasm: ${readFileSync(p("main/ai_sim.wasm")).length} bytes`);
}
