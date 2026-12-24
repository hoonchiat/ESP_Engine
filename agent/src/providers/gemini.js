// Google Gemini with an AI Studio key, over the public REST API. The key is sent only to
// Google, in a header.
import { request } from "./http.js";

const HOST = "https://generativelanguage.googleapis.com/v1beta";
export const DEFAULT_MODEL = "gemini-flash-latest";

const info = (res, j) => {
  const e = j?.error || {};
  return { message: e.message, wait: parseFloat(e.details?.find(d => d.retryDelay)?.retryDelay), daily: JSON.stringify(e.details || "").includes("PerDay") };
};

export function gemini({ key, model = DEFAULT_MODEL } = {}) {
  if (!key) throw new Error("A Google AI Studio key is needed.");
  const call = async (path, body) => (await request("Gemini", HOST + path, {
    method: body ? "POST" : "GET", headers: { "x-goog-api-key": key, "content-type": "application/json" }, body: body && JSON.stringify(body),
  }, info)).json();
  return {
    async send({ system, messages }) {
      const r = await call(`/models/${encodeURIComponent(model)}:generateContent`, {
        systemInstruction: { parts: [{ text: system }] },
        contents: messages.map(m => ({ role: m.role === "user" ? "user" : "model", parts: [{ text: m.text }] })),
        generationConfig: { responseMimeType: "application/json", maxOutputTokens: 65536 },
      });
      const c = r.candidates?.[0];
      const text = (c?.content?.parts || []).filter(p => !p.thought).map(p => p.text || "").join("");
      if (!text) throw new Error(`Gemini returned no text (${c?.finishReason || r.promptFeedback?.blockReason || "unknown reason"})`);
      const u = r.usageMetadata || {};
      return { text, usage: { input: u.promptTokenCount || 0, output: (u.candidatesTokenCount || 0) + (u.thoughtsTokenCount || 0) } };
    },
    async models() {
      const r = await call("/models?pageSize=1000");
      return (r.models || []).filter(m => m.supportedGenerationMethods?.includes("generateContent")).map(m => m.name.replace("models/", ""));
    },
  };
}
