// Loads what the agent needs when it runs under Node instead of in the wiresheet page.
import { readFileSync } from "node:fs";
import { loadEngine } from "./engine.js";
import { setKnowledge } from "./prompt.js";

const read = f => readFileSync(new URL(f, import.meta.url), "utf8");
await loadEngine(readFileSync(new URL("../../main/ai_sim.wasm", import.meta.url)));
setKnowledge({
  rules: read("../knowledge/rules.md"), scripts: read("../knowledge/scripts.md"), scriptRules: read("../knowledge/script-rules.md"),
  examples: Object.fromEntries(["fcu", "rtu", "ahu", "vav", "szvav", "vavahu"].map(n => [n, JSON.parse(read(`../knowledge/examples/${n}.json`))])),
});
