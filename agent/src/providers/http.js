const sleep = ms => new Promise(r => setTimeout(r, ms));

// One request with patience: waits out short rate limits and brief outages, and turns
// every failure into a sentence. info(res, body) -> {wait (seconds), daily, message}.
export async function request(name, url, init, info, tries = 3) {
  for (let i = 1; ; i++) {
    let res;
    try { res = await fetch(url, { ...init, signal: AbortSignal.timeout(300000) }); }
    catch (e) { throw new Error(e.name === "TimeoutError" ? `${name} did not answer within 5 minutes` : `could not reach ${name}: ${e.cause?.message || e.message}`); }
    if (res.ok) return res;
    const { wait, daily, message } = info(res, await res.json().catch(() => null));
    if (i < tries && !daily && ([503, 529].includes(res.status) || res.status === 429 && !(wait > 65))) { await sleep((wait || 5 * i) * 1000 + 500); continue; }
    if (res.status === 429) throw new Error(`${name} request limit reached${daily ? " for today" : ""}. ${message || ""}`.trim());
    throw new Error(`${name} answered ${res.status}: ${message || "no details"}`);
  }
}
