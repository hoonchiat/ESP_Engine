// Runs in a web worker: the engine simulator, the checks and the prompt text. A long
// simulation therefore never freezes the wiresheet.
import { loadEngine } from "../src/engine.js";
import { setKnowledge } from "../src/prompt.js";
import { local } from "../src/agent.js";
import { scriptLocal } from "../src/scriptagent.js";
import { ashraeCheck } from "../src/ashrae.js";
import { knowledge } from "./knowledge.js";

const ops = { ...local, openScript: scriptLocal.open, evaluateScript: scriptLocal.evaluate, ashrae: ashraeCheck };
export function startWorker(scope) {
  let ready;
  scope.onmessage = async ({ data: { id, op, args } }) => {
    try {
      ready ||= (async () => {
        const r = await fetch("/ai_sim.wasm");
        if (!r.ok) throw new Error("could not load the simulator from the controller");
        await loadEngine(await r.arrayBuffer());
        setKnowledge(knowledge);
      })().catch(e => { ready = null; throw e; });
      await ready;
      // nosemgrep: unsafe-dynamic-method -- Only our own page can post to this worker.
      scope.postMessage({ id, result: ops[op](...args) });
    } catch (e) { scope.postMessage({ id, error: e.message }); }
  };
}

// The page's side: the same functions, answered by the worker. If a draft makes the
// simulation run away, the worker is stopped and a fresh one takes the next call.
export function workerTools(url, limit = 90000) {
  let w = null, n = 0;
  const waiting = new Map();
  const stop = why => { w?.terminate(); w = null; for (const [, p] of waiting) p.reject(new Error(why)); waiting.clear(); };
  const call = (op, ...args) => new Promise((resolve, reject) => {
    if (!w) {
      w = new Worker(url);
      w.onmessage = ({ data }) => { const p = waiting.get(data.id); if (!p) return; waiting.delete(data.id); data.error ? p.reject(new Error(data.error)) : p.resolve(data.result); };
      w.onerror = () => stop("the simulator could not start in this browser");
    }
    const id = ++n, timer = setTimeout(() => stop("the simulation took too long"), limit);
    waiting.set(id, { resolve: v => { clearTimeout(timer); resolve(v); }, reject: e => { clearTimeout(timer); reject(e); } });
    w.postMessage({ id, op, args });
  });
  return { ashrae: p => call("ashrae", p), sheet: { open: (...a) => call("open", ...a), evaluate: (...a) => call("evaluate", ...a) },
    script: { open: (...a) => call("openScript", ...a), evaluate: (...a) => call("evaluateScript", ...a) } };
}
