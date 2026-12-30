// DeepSeek with an API key. The same chat API as OpenAI's, at a fixed address. Its models think before
// they answer, and that counts towards max_tokens. While it works it keeps the connection
// open with empty lines, for up to 10 minutes before it starts.
import { openai } from "./openai.js";

export const DEEPSEEK_MODEL = "deepseek-flash";
export const deepseek = ({ key, model = DEEPSEEK_MODEL } = {}) =>
  openai({ key, model, url: "https://api.deepseek.com" }, { name: "DeepSeek", seconds: 600, extra: { max_tokens: 64000 } });
