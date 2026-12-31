// OpenAI, or another online service with the same chat API (Groq, Mistral).
import { request } from "./http.js";

export const DEFAULT_URL = "https://api.openai.com/v1";
// A service that passes requests on (OpenRouter) puts what the host said in metadata.raw.
const said = e => [e?.message, typeof e?.metadata?.raw === "string" && e.metadata.raw.slice(0, 300)].filter(Boolean).join(": ") || undefined;
export const info = (res, j) => {
  const e = [j].flat()[0]?.error;
  return { message: said(e), wait: parseFloat(res.headers?.get("retry-after")), daily: e?.code === "insufficient_quota" || /per-day/.test(e?.message), final: e?.type === "FreeUsageLimitError" };
};

// Online services only: a model on the user's own PC is not supported.
export const online = url => { try { const u = new URL(url); return u.protocol === "https:" && u.hostname.includes(".") && !/^[\d.]+$|\.(local|localhost|lan|home|internal)$/.test(u.hostname); } catch { return false; } };

// name, seconds (longest wait for an answer) extra (more request fields) and via (sends it instead of fetch) are for services built on this one.
export function openai({ key, model, url = DEFAULT_URL }, { name = "The AI service", seconds = 300, extra = {}, via } = {}) {
  if (!key) throw new Error(name === "The AI service" ? "An API key is needed." : `A ${name} API key is needed.`);
  if (!online(url || DEFAULT_URL)) throw new Error("The service address must be an online service that starts with https://");
  const base = (url || DEFAULT_URL).replace(/\/+$/, "");
  const headers = { "content-type": "application/json", authorization: "Bearer " + key };
  return {
    async send({ system, messages }) {
      if (!model) throw new Error("Choose a model in the settings.");
      const res = await request(name, base + "/chat/completions", { method: "POST", headers, via, body: JSON.stringify({
        ...extra, model, response_format: { type: "json_object" },
        messages: [{ role: "system", content: system }, ...messages.map(m => ({ role: m.role, content: m.text }))] }) }, info, { seconds });
      let r;
      try { r = await res.json(); }
      catch (e) { throw new Error(e.name === "TimeoutError" ? `${name} did not finish its answer within ${seconds / 60} minutes` : `the connection to ${name} broke off before the answer was complete`); }
      const c = r.choices?.[0], m = c?.message;
      const broken = r.error || c?.error;          // a failure after the answer had begun
      if (broken) throw new Error(`${name} could not finish the answer: ${said(broken) || "no details"}`);
      if (c?.finish_reason === "length") throw new Error(`the answer of ${name} was cut off because it was too long. Ask for less at once`);
      if (!m?.content?.trim()) throw new Error(`${name} returned no text (${m?.refusal || c?.finish_reason || "unknown reason"})`);
      return { text: m.content, usage: { input: r.usage?.prompt_tokens || 0, output: r.usage?.completion_tokens || 0, cached: r.usage?.prompt_tokens_details?.cached_tokens || r.usage?.prompt_cache_hit_tokens || 0 } };
    },
    async models() {
      const r = await (await request(name, base + "/models", { headers }, info)).json();
      return (r.data || []).map(m => m.id).sort();
    },
  };
}
