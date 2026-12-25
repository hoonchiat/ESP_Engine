const sleep = ms => new Promise(r => setTimeout(r, ms));

// One request with patience: waits out short rate limits and brief outages, and turns
// every failure into a sentence. info(res, body) -> {wait (seconds), daily, message}.
// busy on the error means another model of the same service may still answer.
export async function request(name, url, init, info, { tries = 3, seconds = 300, pause = 5 } = {}) {
  const fail = (text, busy) => Object.assign(new Error(text), { busy });
  for (let i = 1; ; i++) {
    let res;
    try { res = await fetch(url, { ...init, signal: AbortSignal.timeout(seconds * 1000) }); }
    catch (e) { throw e.name === "TimeoutError" ? fail(`${name} did not answer within ${seconds / 60} minutes`, true) : fail(`could not reach ${name}: ${e.cause?.message || e.message}`); }
    if (res.ok) return res;
    const { wait, daily, message } = info(res, await res.json().catch(() => null));
    const outage = [500, 502, 503, 504, 529].includes(res.status);
    if (i < tries && !daily && (outage || res.status === 429 && !(wait > 65))) { await sleep((wait || pause * i) * 1000 + 500); continue; }
    if (res.status === 429) throw fail(`${name} request limit reached${daily ? " for today" : ""}. ${message || ""}`.trim(), true);
    throw fail(`${name} answered ${res.status}: ${message || "no details"}`, outage);
  }
}
