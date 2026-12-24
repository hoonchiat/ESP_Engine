// The adapter against faked HTTP answers. No key and no network are needed.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { gemini } from "../src/providers/gemini.js";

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
  assert.deepEqual(r, { text: '{"a":1}', usage: { input: 5, output: 5 } });
  assert.ok(!calls[0].url.includes("SECRET") && !calls[0].init.body.includes("SECRET"));
  assert.equal(calls[0].init.headers["x-goog-api-key"], "SECRET");
  assert.deepEqual(JSON.parse(calls[0].init.body).contents.map(c => c.role), ["user", "model", "user"]);
}));
test("waits as told on a per-minute limit, then succeeds", () => withFetch(
  [answer(429, { error: { message: "slow", details: [{ retryDelay: "0.01s" }] } }), ok], async calls => {
    await gemini({ key: "k" }).send(msg);
    assert.equal(calls.length, 2);
  }));
test("a daily limit stops at once with a clear message", () => withFetch(
  [answer(429, { error: { message: "quota", details: [{ violations: [{ quotaId: "RequestsPerDay" }] }] } })], async calls => {
    await assert.rejects(gemini({ key: "k" }).send(msg), /limit reached for today/);
    assert.equal(calls.length, 1);
  }));
test("a blocked or empty answer is an error", () => withFetch([answer(200, { candidates: [{ finishReason: "SAFETY" }] })],
  () => assert.rejects(gemini({ key: "k" }).send(msg), /SAFETY/)));
