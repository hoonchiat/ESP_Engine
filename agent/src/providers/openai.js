// OpenAI, or another online service with the same chat API (OpenRouter, Groq, Mistral).
import { request } from "./http.js";

export const DEFAULT_URL = "https://api.openai.com/v1";
const info = (res, j) => ({ message: [j].flat()[0]?.error?.message, wait: parseFloat(res.headers?.get("retry-after")), daily: j?.error?.code === "insufficient_quota" });

// Online services only: a model on the user's own PC is not supported.
export const online = url => { try { const u = new URL(url); return u.protocol === "https:" && u.hostname.includes(".") && !/^[\d.]+$|\.(local|localhost|lan|home|internal)$/.test(u.hostname); } catch { return false; } };

export function openai({ key, model, url = DEFAULT_URL } = {}) {
  if (!key) throw new Error("An API key is needed.");
  if (!online(url || DEFAULT_URL)) throw new Error("The service address must be an online service that starts with https://");
  const base = (url || DEFAULT_URL).replace(/\/+$/, "");
  const headers = { "content-type": "application/json", authorization: "Bearer " + key };
  return {
    async send({ system, messages }) {
      if (!model) throw new Error("Choose a model in the settings.");
      const r = await (await request("The AI service", base + "/chat/completions", { method: "POST", headers, body: JSON.stringify({
        model, response_format: { type: "json_object" },
        messages: [{ role: "system", content: system }, ...messages.map(m => ({ role: m.role, content: m.text }))] }) }, info)).json();
      const m = r.choices?.[0]?.message;
      if (!m?.content) throw new Error(`the AI service returned no text (${m?.refusal || r.choices?.[0]?.finish_reason || "unknown reason"})`);
      return { text: m.content, usage: { input: r.usage?.prompt_tokens || 0, output: r.usage?.completion_tokens || 0 } };
    },
    async models() {
      const r = await (await request("The AI service", base + "/models", { headers }, info)).json();
      return (r.data || []).map(m => m.id).sort();
    },
  };
}
