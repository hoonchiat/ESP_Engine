// Google Gemini with an AI Studio key, over the public REST API. The key is read from
// GEMINI_API_KEY and is sent only to Google, in a header.
const HOST = "https://generativelanguage.googleapis.com/v1beta";
export const DEFAULT_MODEL = "gemini-flash-latest";

const sleep = ms => new Promise(r => setTimeout(r, ms));

async function call(path, key, body, tries = 3) {
  for (let i = 1; ; i++) {
    let res;
    try {
      res = await fetch(HOST + path, {
        method: body ? "POST" : "GET", headers: { "x-goog-api-key": key, "content-type": "application/json" },
        body: body && JSON.stringify(body), signal: AbortSignal.timeout(300000),
      });
    } catch (e) { throw new Error(`could not reach Gemini: ${e.cause?.message || e.message}`); }
    if (res.ok) return res.json();
    const err = (await res.json().catch(() => null))?.error || {};
    const wait = parseFloat(err.details?.find(d => d.retryDelay)?.retryDelay);
    const daily = JSON.stringify(err.details || "").includes("PerDay");
    if (i < tries && !daily && (res.status === 503 || res.status === 429 && !(wait > 65))) { await sleep((wait || 5 * i) * 1000 + 500); continue; }
    if (res.status === 429) throw new Error(`Gemini request limit reached${daily ? " for today" : ""}. ${err.message || ""}`.trim());
    throw new Error(`Gemini answered ${res.status}: ${err.message || "no details"}`);
  }
}

export function gemini({ key = process.env.GEMINI_API_KEY, model = DEFAULT_MODEL } = {}) {
  if (!key) throw new Error("Set GEMINI_API_KEY to your Google AI Studio key first.");
  return {
    name: `gemini (${model})`,
    async send({ system, messages }) {
      const r = await call(`/models/${encodeURIComponent(model)}:generateContent`, key, {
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
      const r = await call("/models?pageSize=1000", key);
      return (r.models || []).filter(m => m.supportedGenerationMethods?.includes("generateContent")).map(m => m.name.replace("models/", ""));
    },
  };
}
