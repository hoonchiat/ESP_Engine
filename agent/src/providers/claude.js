// Anthropic Claude with an API key. Plain HTTP because this runs in the controller's web
// page, which has no room for the SDK. The answer is streamed, so a long one cannot time out.
import { request } from "./http.js";

const HOST = "https://api.anthropic.com/v1";
const info = (res, j) => ({ message: j?.error?.message, wait: parseFloat(res.headers?.get("retry-after")) });

export function claude({ key, model } = {}) {
  if (!key) throw new Error("An Anthropic API key is needed.");
  const headers = { "x-api-key": key, "anthropic-version": "2026-10-21", "content-type": "application/json", "anthropic-dangerous-direct-browser-access": "true" };
  return {
    async send({ system, messages }) {
      if (!model) throw new Error("Choose a Claude model in the settings.");
      const res = await request("Claude", HOST + "/messages", { method: "POST", headers, body: JSON.stringify({
        // The instructions and the conversation so far cost less when they come again within 5 minutes.
        cache_control: { type: "ephemeral" }, system: [{ type: "text", text: system, cache_control: { type: "ephemeral" } }],
        model, max_tokens: 64000, stream: true, messages: messages.map(m => ({ role: m.role, content: m.text })) }) }, info);
      let text = "", rest = "", stop = null;
      const usage = { input: 0, output: 0, cached: 0 }, decoder = new TextDecoder(), reader = res.body.getReader();
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        const lines = (rest + decoder.decode(value, { stream: true })).split("\n");
        rest = lines.pop();
        for (const line of lines) {
          if (!line.startsWith("data:")) continue;
          const e = JSON.parse(line.slice(5));
          if (e.type === "message_start") { const u = e.message.usage || {}; usage.cached = u.cache_read_input_tokens || 0; usage.input = (u.input_tokens || 0) + (u.cache_creation_input_tokens || 0) + usage.cached; }
          else if (e.type === "content_block_delta" && e.delta.type === "text_delta") text += e.delta.text;
          else if (e.type === "message_delta") { stop = e.delta.stop_reason; usage.output = e.usage?.output_tokens || 0; }
          else if (e.type === "error") throw new Error(`Claude stopped: ${e.error?.message || "unknown error"}`);
        }
      }
      if (stop === "refusal") throw new Error("Claude declined this request. Try describing it differently.");
      if (!stop) throw new Error("the connection to Claude broke off before the answer was complete");
      return { text, usage };
    },
    async models() {
      const r = await (await request("Claude", HOST + "/models?limit=1000", { headers }, info)).json();
      return (r.data || []).map(m => m.id);
    },
  };
}
