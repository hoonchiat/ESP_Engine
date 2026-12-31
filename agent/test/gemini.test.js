// The adapter against faked HTTP answers. No key and no network are needed.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { openai } from "../src/providers/openai.js";
import { deepseek } from "../src/providers/deepseek.js";
import { opencode } from "../src/providers/opencode.js";
import { openrouter } from "../src/providers/openrouter.js";
import { gemini, fallbacks } from "../src/providers/gemini.js";
import { claude } from "../src/providers/claude.js";

const answer = (status, body) => ({ ok: status === 200, status, json: async () => body });
async function withFetch(replies, fn) {
  const real = globalThis.fetch, calls = [];
  globalThis.fetch = async (url, init) => { calls.push({ url, init }); return replies.shift(); };
  try { return await fn(calls); } finally { globalThis.fetch = real; }
}
const msg = { system: "rules", messages: [{ role: "user", text: "a" }, { role: "assistant", text: "b" }, { role: "user", text: "c" }] };
const ok = answer(200, { candidates: [{ content: { parts: [{ text: "hidden", thought: true }, { text: '{"a":' }, { text: "1}" }] } }], usageMetadata: { promptTokenCount: 5, candidatesTokenCount: 2, thoughtsTokenCount: 3 } });

test("sends the key in a header only, and joins the answer without thoughts", () => withFetch([ok], async calls => {
  const r = await gemini({ key: "SECRET", model: "m" }).send(msg);
  assert.deepEqual(r, { text: '{"a":1}', model: "m", usage: { input: 5, output: 5, cached: 0 } });
  assert.ok(!calls[0].url.includes("SECRET") && !calls[0].init.body.includes("SECRET"));
  assert.equal(calls[0].init.headers["x-goog-api-key"], "SECRET");
  assert.deepEqual(JSON.parse(calls[0].init.body).contents.map(c => c.role), ["user", "model", "user"]);
}));
test("waits as told on a per-minute limit, then succeeds", () => withFetch(
  [answer(429, { error: { message: "slow", details: [{ retryDelay: "0.01s" }] } }), ok], async calls => {
    await gemini({ key: "k", model: "w" }).send(msg);
    assert.equal(calls.length, 2);
  }));
const names = answer(200, { models: ["gemini-3.5-flash", "gemini-9.1-flash", "gemini-9.1-flash-tts", "gemini-9.1-pro"].map(n => ({ name: "models/" + n, supportedGenerationMethods: ["generateContent"] })) });
const busy = answer(503, { error: { message: "high demand", details: [{ retryDelay: "0.01s" }] } });
const daily = answer(429, { error: { message: "quota", details: [{ violations: [{ quotaId: "RequestsPerDay" }] }] } });
test("a busy model hands over to the next one, and rests", () => withFetch([busy, busy, names, daily, ok, ok], async calls => {
  const log = [], g = gemini({ key: "k", model: "busy-one" });
  assert.equal((await g.send({ ...msg, log: t => log.push(t) })).model, "gemini-9.1-flash");
  assert.match(log[0], /busy-one is busy.*Asking gemini-flash-latest/);
  const before = calls.length;
  globalThis.fetch = (f => async (u, i) => { calls.push({ url: u, init: i }); return u.includes("?pageSize") ? names : ok; })(globalThis.fetch);
  assert.equal((await g.send(msg)).model, "gemini-9.1-flash");
  assert.ok(calls.slice(before).every(c => !c.url.includes("busy-one") && !c.url.includes("flash-latest")), "a resting model is not asked");
}));
test("newest flash models come first, special ones are left out", () =>
  assert.deepEqual(fallbacks("x", ["gemini-3.5-flash", "gemini-9.1-flash", "gemini-9.1-flash-tts", "gemini-9.1-pro"]), ["x", "gemini-flash-latest", "gemini-9.1-flash", "gemini-3.5-flash", "gemini-flash-lite-latest"]));
test("when every model is at its limit the message says so", () => withFetch([daily, answer(200, { models: [] }), daily, daily], () =>
  assert.rejects(gemini({ key: "k", model: "z" }).send(msg), /busy or at their limit.*for today/)));
test("a wrong key stops at once", () => withFetch([answer(400, { error: { message: "API key not valid" } })], async calls => {
  await assert.rejects(gemini({ key: "k", model: "y" }).send(msg), /not valid/);
  assert.equal(calls.length, 1);
}));
test("a blocked or empty answer is an error", () => withFetch([answer(200, { candidates: [{ finishReason: "SAFETY" }] })],
  () => assert.rejects(gemini({ key: "k", model: "s" }).send(msg), /SAFETY/)));

test("OpenAI-type services must be online and need a key", () => {
  for (const url of ["http://localhost:11434/v1", "https://localhost/v1", "http://192.168.1.5:1234/v1", "https://192.168.1.5/v1", "https://pc.local/v1"]) assert.throws(() => openai({ key: "k", url }), /online service/);
  assert.throws(() => openai({ url: "https://api.example.com/v1" }), /key is needed/);
  assert.ok(openai({ key: "k", url: "https://api.example.com/v1" }));
});

const said = (content, finish_reason = "stop") => answer(200, { choices: [{ finish_reason, message: { reasoning_content: "hidden", content } }], usage: { prompt_tokens: 5, completion_tokens: 3 } });
test("DeepSeek gets the key in a header at its own address, and its thoughts are left out", () => withFetch([said('{"a":1}')], async calls => {
  assert.deepEqual(await deepseek({ key: "SECRET", url: "https://api.example.com/v1" }).send(msg), { text: '{"a":1}', usage: { input: 5, output: 3, cached: 0 } });
  const { url, init } = calls[0], body = JSON.parse(init.body);
  assert.equal(url, "https://api.deepseek.com/chat/completions");
  assert.equal(init.headers.authorization, "Bearer SECRET");
  assert.ok(!init.body.includes("SECRET"));
  assert.equal(body.model, "deepseek-flash");
  assert.deepEqual(body.response_format, { type: "json_object" });
  assert.deepEqual(body.messages.map(m => m.role), ["system", "user", "assistant", "user"]);
}));
test("DeepSeek: a blank, cut off or refused answer says why", async () => {
  const fails = (reply, why) => withFetch([reply], () => assert.rejects(deepseek({ key: "k" }).send(msg), why));
  await fails(said("   \n "), /DeepSeek returned no text/);
  await fails(said('{"a":', "length"), /too long/);
  await fails(answer(402, { error: { message: "Insufficient Balance" } }), /DeepSeek answered 402: Insufficient Balance/);
  await fails({ ok: true, status: 200, json: async () => { throw new SyntaxError("x"); } }, /broke off/);
  assert.throws(() => deepseek({}), /DeepSeek API key is needed/);
});

const relayed = (status, body) => answer(200, { done: true, status, body: JSON.stringify(body) });
test("OpenCode: the request goes through the program, which is asked until the answer is there", () => withFetch(
  [answer(200, { ok: true, id: 7 }), answer(200, { done: false }), relayed(200, { choices: [{ finish_reason: "stop", message: { content: '{"a":1}' } }] })], async calls => {
    assert.equal((await opencode({ key: "SECRET" }).send(msg)).text, '{"a":1}');
    assert.deepEqual(calls.map(c => c.url), ["/api/relay", "/api/relay", "/api/relay"]);
    const first = JSON.parse(calls[0].init.body), body = JSON.parse(first.body);
    assert.equal(first.key, "SECRET");
    assert.ok(!first.body.includes("SECRET"));
    assert.equal(body.model, "deepseek-v4.1-flash");
    assert.deepEqual(JSON.parse(calls[2].init.body), { id: 7 });
  }));
test("OpenCode: refusals and a program without the relay are explained", async () => {
  const fails = (replies, why, n) => withFetch(replies, async calls => { await assert.rejects(opencode({ key: "k" }).send(msg), why); assert.equal(calls.length, n); });
  await fails([answer(200, { id: 1 }), relayed(402, { error: { message: "Your balance is empty." } })], /OpenCode answered 402: Your balance is empty/, 2);
  await fails([answer(200, { id: 1 }), relayed(429, { error: { type: "FreeUsageLimitError", message: "Free models work in OpenCode" } })], /limit reached.*Free models work in OpenCode/, 2);
  await fails([answer(200, { id: 1 }), answer(200, { done: true, status: 0, error: "no connection" })], /could not reach OpenCode: no connection/, 2);
  await fails([answer(404, null)], /could not reach OpenCode: this program answered 404/, 1);
});
test("OpenCode lists only the models with this chat API", () => withFetch([answer(200, { data: [
  { id: "b", type: "chat", api: { "chat-completions": {} } }, { id: "c", type: "chat", api: { messages: {} } }, { id: "d", type: "embedding", api: { embeddings: {} } }, { id: "a", type: "chat", api: { "chat-completions": {} } }] })], async calls => {
  assert.deepEqual(await opencode({ key: "SECRET" }).models(), ["a", "b"]);
  assert.ok(!JSON.stringify(calls[0]).includes("SECRET"));
}));

test("OpenRouter gets the key in a header, and only hosts that keep to JSON are asked", () => withFetch([said('{"a":1}')], async calls => {
  assert.equal((await openrouter({ key: "SECRET" }).send(msg)).text, '{"a":1}');
  const [{ url, init }] = calls, body = JSON.parse(init.body);
  assert.equal(url, "https://openrouter.ai/api/v1/chat/completions");
  assert.equal(init.headers.authorization, "Bearer SECRET");
  assert.ok(!init.body.includes("SECRET"));
  assert.equal(body.model, "deepseek/deepseek-v4.1-flash");
  assert.deepEqual(body.provider, { require_parameters: true });
}));
test("OpenRouter: failures say why", async () => {
  const fails = (reply, why) => withFetch([reply], async calls => { await assert.rejects(openrouter({ key: "k" }).send(msg), why); assert.equal(calls.length, 1); });
  await fails(answer(402, { error: { code: 402, message: "Insufficient credits" } }), /OpenRouter answered 402: Insufficient credits/);
  await fails(answer(429, { error: { code: 429, message: "Rate limit exceeded: free-models-per-day" } }), /limit reached for today/);
  await fails(answer(400, { error: { message: "Provider returned error", metadata: { raw: "context too long" } } }), /Provider returned error: context too long/);
  await fails(answer(200, { error: { code: 502, message: "Provider disconnected" } }), /could not finish the answer: Provider disconnected/);
  await fails(answer(200, { choices: [{ finish_reason: "error", error: { message: "Upstream stopped" }, message: { content: "{" } }] }), /could not finish the answer: Upstream stopped/);
  assert.throws(() => openrouter({}), /OpenRouter API key is needed/);
});
test("OpenRouter tests the key, then lists the models that can answer in JSON", async () => {
  await withFetch([answer(200, { data: { label: "x" } }), answer(200, { data: [{ id: "b/b", supported_parameters: ["response_format"] }, { id: "a/no", supported_parameters: ["tools"] }, { id: "a/a", supported_parameters: ["response_format"] }, { id: "a/a:batch", supported_parameters: ["response_format"] }, { id: "c" }] })], async calls => {
    assert.deepEqual(await openrouter({ key: "SECRET" }).models(), ["a/a", "b/b"]);
    assert.equal(calls[0].url, "https://openrouter.ai/api/v1/key");
  });
  await withFetch([answer(401, { error: { message: "User not found." } })], () => assert.rejects(openrouter({ key: "bad" }).models(), /401: User not found/));
});
test("Flash-Lite thinks a little; a model that does not know the setting is asked again without it", async () => {
  const level = c => JSON.parse(c.init.body).generationConfig.thinkingConfig?.thinkingLevel;
  for (const [model, want] of [["gemini-3.5-flash-lite", "LOW"], ["gemini-flash-lite-latest", "LOW"], ["gemini-3.5-flash", undefined], ["gemini-2.5-flash-lite", undefined], ["gemini-3.1-flash-lite-image", undefined]])
    await withFetch([ok], async calls => { await gemini({ key: "k", model }).send(msg); assert.equal(level(calls[0]), want, model); });
  await withFetch([answer(400, { error: { message: "Thinking level is not supported for this model." } }), ok], async calls => {
    assert.equal((await gemini({ key: "k", model: "gemini-flash-lite-latest" }).send(msg)).text, '{"a":1}');
    assert.deepEqual(calls.map(level), ["LOW", undefined]);
  });
  for (const [model, want] of [["google/gemini-3.5-flash-lite", { effort: "low" }], ["deepseek/deepseek-v4.1-flash", undefined], ["google/gemini-2.5-flash-lite", undefined]])
    await withFetch([said('{"a":1}')], async calls => { await openrouter({ key: "k", model }).send(msg); assert.deepEqual(JSON.parse(calls[0].init.body).reasoning, want, model); });
});
test("Claude: the instructions and the conversation are marked for the cache, and all input is counted", async () => {
  const events = [{ type: "message_start", message: { usage: { input_tokens: 10, cache_creation_input_tokens: 20, cache_read_input_tokens: 300 } } }, { type: "content_block_delta", delta: { type: "text_delta", text: '{"a":1}' } }, { type: "message_delta", delta: { stop_reason: "end_turn" }, usage: { output_tokens: 7 } }];
  const body = new Response(events.map(e => `data: ${JSON.stringify(e)}\n\n`).join("")).body;
  await withFetch([{ ok: true, status: 200, body }], async calls => {
    assert.deepEqual(await claude({ key: "k", model: "m" }).send(msg), { text: '{"a":1}', usage: { input: 330, output: 7, cached: 300 } });
    const sent = JSON.parse(calls[0].init.body);
    assert.deepEqual([sent.system, sent.cache_control], [[{ type: "text", text: "rules", cache_control: { type: "ephemeral" } }], { type: "ephemeral" }]);
  });
});
test("repeated input is counted for every service", async () => {
  const usage = u => answer(200, { choices: [{ finish_reason: "stop", message: { content: "{}" } }], usage: { prompt_tokens: 50, completion_tokens: 3, ...u } });
  for (const u of [{ prompt_tokens_details: { cached_tokens: 40 } }, { prompt_cache_hit_tokens: 40 }]) await withFetch([usage(u)], async () => assert.equal((await deepseek({ key: "k" }).send(msg)).usage.cached, 40));
});
