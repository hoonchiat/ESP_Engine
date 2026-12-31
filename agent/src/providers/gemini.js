// Google Gemini with an AI Studio key, over the public REST API. The key is sent only to
// Google, in a header.
import { request } from "./http.js";

const HOST = "https://generativelanguage.googleapis.com/v1beta";
export const DEFAULT_MODEL = "gemini-flash-latest";

// A free key often meets "high demand" or a limit that counts per model, so when the chosen
// model cannot answer, the next one gets the request. A model that failed rests for a while.
const REST = 10 * 60000, resting = new Map();
export function fallbacks(chosen, names) {
  const flash = names.map(n => /^gemini-(\d+(?:\.\d+)?)-flash$/.exec(n)).filter(Boolean).sort((a, b) => b[1] - a[1]).map(m => m[0]).slice(0, 4);
  return [...new Set([chosen, DEFAULT_MODEL, ...flash, "gemini-flash-lite-latest"])];
}

// By itself Flash-Lite does not think, and then needs more rounds of repair than the thinking costs.
// Models before Gemini 3 do not know this setting.
const THINK = /^gemini-(3[\d.]*-flash-lite|flash-lite-latest)$/;

const info = (res, j) => {
  const e = j?.error || {};
  return { message: e.message, wait: parseFloat(e.details?.find(d => d.retryDelay)?.retryDelay), daily: JSON.stringify(e.details || "").includes("PerDay") };
};

export function gemini({ key, model = DEFAULT_MODEL } = {}) {
  if (!key) throw new Error("A Google AI Studio key is needed.");
  const call = async (path, body, patience) => (await request("Gemini", HOST + path, {
    method: body ? "POST" : "GET", headers: { "x-goog-api-key": key, "content-type": "application/json" }, body: body && JSON.stringify(body),
  }, info, patience)).json();
  const models = async () => ((await call("/models?pageSize=1000")).models || []).filter(m => m.supportedGenerationMethods?.includes("generateContent")).map(m => m.name.replace("models/", ""));
  return {
    async send({ system, messages, log = () => {}, hard }) {
      const body = {
        systemInstruction: { parts: [{ text: system }] },
        contents: messages.map(m => ({ role: m.role === "user" ? "user" : "model", parts: [{ text: m.text }] })),
        generationConfig: { responseMimeType: "application/json", maxOutputTokens: 65536 },
      };
      const post = (m, thinkingConfig) => call(`/models/${encodeURIComponent(m)}:generateContent`, { ...body, generationConfig: { ...body.generationConfig, ...(thinkingConfig && { thinkingConfig }) } }, { tries: 2, seconds: 180, pause: 2 });
      const ask = m => THINK.test(m) ? post(m, { thinkingLevel: "LOW" }).catch(e => { if (!/thinking/i.test(e.message)) throw e; return post(m); }) : post(m);
      const fit = list => { const up = list.filter(m => !(resting.get(m) > Date.now())); return up.length ? up : list; };
      let r, used = model, list = null, error;
      // A "lite" model that could not repair its answer gets help from a full one.
      const help = hard && model.includes("lite");
      if (!help && !(resting.get(model) > Date.now())) try { r = await ask(model); } catch (e) { if (!e.busy) throw e; error = e; resting.set(model, Date.now() + REST); }
      if (!r) {
        list = fit(fallbacks(model, await models().catch(() => [])).filter(m => help || m !== model).sort((a, b) => help ? a.includes("lite") - b.includes("lite") : 0));
        for (const m of list) {
          log(help && !error ? `${model} needs help with this one. Asking ${m}...` : `${used} is busy or at its limit. Asking ${m}...`);
          used = m;
          try { r = await ask(m); break; } catch (e) { error ||= e; if (e.busy) resting.set(m, Date.now() + REST); }
        }
        if (!r) { resting.clear(); throw new Error(`Google's models are busy or at their limit for this key. Wait a few minutes, then try again. ${error.message}`); }
      }
      const c = r.candidates?.[0];
      const text = (c?.content?.parts || []).filter(p => !p.thought).map(p => p.text || "").join("");
      if (!text) throw new Error(`Gemini returned no text (${c?.finishReason || r.promptFeedback?.blockReason || "unknown reason"})`);
      const u = r.usageMetadata || {};
      return { text, model: used, usage: { input: u.promptTokenCount || 0, output: (u.candidatesTokenCount || 0) + (u.thoughtsTokenCount || 0), cached: u.cachedContentTokenCount || 0 } };
    },
    models,
  };
}
