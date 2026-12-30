// OpenCode with an API key: many models behind one key, with the same chat API as OpenAI's.
// It does not answer requests from a web page, so the Windows program sends them for the page
// (port/win/src/ai_relay_win.c). The list of models is open to a page, and to any key.
import { openai } from "./openai.js";
import { request } from "./http.js";

const URL_BASE = "https://opencode.ai/inference/openai/v1";
export const OPENCODE_MODEL = "deepseek-v4.1-flash";
const pause = (ms, signal) => new Promise((ok, no) => { const t = setTimeout(ok, ms); signal?.addEventListener("abort", () => { clearTimeout(t); no(signal.reason); }, { once: true }); });

// Stands in for fetch(): hands the request to the program, then asks for the answer.
export async function throughProgram(url, { headers, body, signal }) {
  const ask = async o => {
    const res = await fetch("/api/relay", { method: "POST", body: JSON.stringify(o), signal }), r = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(r?.error || `this program answered ${res.status}`);
    return r;
  };
  const { id } = await ask({ key: headers.authorization.replace("Bearer ", ""), body });
  for (let r; ; await pause(1000, signal)) if ((r = await ask({ id })).done) {
    if (!r.status) throw new Error(r.error);
    return { ok: r.status === 200, status: r.status, json: async () => JSON.parse(r.body) };
  }
}

export const opencode = ({ key, model = OPENCODE_MODEL } = {}, via = throughProgram) => ({
  ...openai({ key, model, url: URL_BASE }, { name: "OpenCode", seconds: 600, extra: { max_tokens: 32000 }, via }),
  // Only the models that speak this chat API
  async models() {
    const r = await (await request("OpenCode", URL_BASE + "/models", {}, (res, j) => ({ message: j?.error?.message }))).json();
    return (r.data || []).filter(m => m.type === "chat" && m.api?.["chat-completions"]).map(m => m.id).sort();
  },
});
