// OpenRouter with an API key: models of many makers behind one key, with the same chat API as OpenAI's.
import { openai, info } from "./openai.js";
import { request } from "./http.js";

const URL_BASE = "https://openrouter.ai/api/v1";
export const OPENROUTER_MODEL = "deepseek/deepseek-v4.1-flash";

export const openrouter = ({ key, model = OPENROUTER_MODEL } = {}) => ({
  // Gemini Flash-Lite: see THINK in gemini.js. Only hosts that keep to the JSON answer. max_tokens also decides how much credit a request needs.
  ...openai({ key, model, url: URL_BASE }, { name: "OpenRouter", seconds: 600, extra: { max_tokens: 32000, provider: { require_parameters: true }, ...(/^google\/gemini-3[\d.]*-flash-lite(:|$)/.test(model) ? { reasoning: { effort: "low" } } : {}) } }),
  // The list is open to everybody, so the key is asked about first.
  async models() {
    const get = async path => (await request("OpenRouter", URL_BASE + path, { headers: { authorization: "Bearer " + key } }, info)).json();
    await get("/key");
    return ((await get("/models")).data || []).filter(m => m.supported_parameters?.includes("response_format") && !m.id.endsWith(":batch")).map(m => m.id).sort();
  },
});
