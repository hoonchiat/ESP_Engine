// Builds the simulator from the firmware's own engine sources. Needs gcc (on Windows,
// the MinGW toolchain that port/win already uses). Set CC to use another compiler.
import { execFileSync } from "node:child_process";
import { mkdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const agent = join(dirname(fileURLToPath(import.meta.url)), "..");
const root = join(agent, "..");
const p = (...a) => join(root, ...a);
const win = process.platform === "win32";
mkdirSync(join(agent, "build"), { recursive: true });

const args = [
  "-O2", "-std=gnu11", "-Wall", "-Wno-unused-function", "-Wno-format-truncation",
  "-D_GNU_SOURCE", "-DESP_ENGINE_HOST_PORT", "-DESP_ENGINE_BOARD_IO",
  "-include", join(agent, "sim/sdkconfig_sim.h"),
  "-I", p("port/win/shim"), "-I", p("port/win/third_party/cjson"), "-I", p("main"),
  join(agent, "sim/engine_sim.c"), p("main/objects.c"), p("main/expr.c"),
  p("port/win/src/hwsim.c"), p("port/win/src/stubs_net.c"), p("port/win/third_party/cjson/cJSON.c"),
  ...(win ? [p("port/win/src/compat_win.c")] : []),
  "-o", join(agent, "build", win ? "engine_sim.exe" : "engine_sim"), "-lm",
];
try {
  execFileSync(process.env.CC || "gcc", args, { stdio: "inherit" });
} catch (e) {
  console.error(e.code === "ENOENT" ? "gcc was not found. Install gcc (Windows: MinGW-w64) and try again." : "Simulator build failed.");
  process.exit(1);
}
