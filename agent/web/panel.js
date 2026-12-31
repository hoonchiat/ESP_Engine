// Two AIs with the same chat: the panel beside the wiresheet, which works with objects, and
// the AI tab of the script editor, which writes the text of one script. They talk to the chosen AI service straight from the
// browser; the controller only receives a finished, checked change.
import { Session } from "../src/agent.js";
import { gemini, DEFAULT_MODEL } from "../src/providers/gemini.js";
import { claude } from "../src/providers/claude.js";
import { openai, online, DEFAULT_URL } from "../src/providers/openai.js";
import { deepseek, DEEPSEEK_MODEL } from "../src/providers/deepseek.js";
import { opencode, OPENCODE_MODEL } from "../src/providers/opencode.js";
import { openrouter, OPENROUTER_MODEL } from "../src/providers/openrouter.js";
import { fromProgram } from "../src/draft.js";
import { LIMITS, answerText, needsUnits, unitsLine, unitsOf } from "../src/plan.js";
import { fixText, scriptFix, changeText, scriptChange } from "../src/prompt.js";
import { workerTools } from "./worker.js";
import { ashraeWindow } from "./ashrae.js";
import css from "./panel.css";

const SERVICES = {
  gemini: { label: "Google Gemini (free or paid key)", make: gemini, model: DEFAULT_MODEL, key: "https://aistudio.google.com/apikey" },
  claude: { label: "Anthropic Claude (API key)", make: claude, key: "https://platform.claude.com/settings/keys" },
  deepseek: { label: "DeepSeek (API key)", make: deepseek, model: DEEPSEEK_MODEL, key: "https://platform.deepseek.com/api_keys" },
  openrouter: { label: "OpenRouter (API key)", make: openrouter, model: OPENROUTER_MODEL, key: "https://openrouter.ai/settings/keys" },
  opencode: { label: "OpenCode (API key)", make: opencode, model: OPENCODE_MODEL, key: "https://opencode.ai/console", relay: true, openList: true },
  openai: { label: "OpenAI or another online service (API key)", make: openai, url: true, key: "https://platform.openai.com/api-keys" },
  paste:  { label: "Copy and paste (no key)" },
};
const STORE = "ai_wiresheet";

const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids.filter(k => k != null && k !== false && k !== 0)); return e; };
const list = items => el("ul", {}, ...items.map(t => el("li", { textContent: t })));
const some = (title, items) => items?.length ? [el("h4", { textContent: title }), list(items)] : [];
// The text of a script; lines that a change added or took out are marked.
function scriptText(was, src) {
  const a = (was ?? "").split("\n"), b = (src ?? "").split("\n"), box = el("div", { className: "ai-src" });
  const put = (mark, text) => box.append(el("div", { className: mark === "+" ? "add" : mark === "-" ? "del" : "", textContent: mark + " " + text }));
  if (was === undefined || src === undefined || a.length * b.length > 1e6) { for (const l of (src ?? was).trimEnd().split("\n")) put(" ", l); return box; }
  const n = a.map(() => new Uint16Array(b.length + 1)); n.push(new Uint16Array(b.length + 1));
  for (let i = a.length; i--;) for (let j = b.length; j--;) n[i][j] = a[i] === b[j] ? n[i + 1][j + 1] + 1 : Math.max(n[i + 1][j], n[i][j + 1]);
  for (let i = 0, j = 0; i < a.length || j < b.length;) {
    if (i < a.length && j < b.length && a[i] === b[j]) { put(" ", a[i]); i++; j++; }
    else if (i < a.length && (j >= b.length || n[i + 1][j] >= n[i][j + 1])) put("-", a[i++]); else put("+", b[j++]);
  }
  return box;
}
// The controller's page is plain http, where browsers do not offer navigator.clipboard.
function copy(text, button, into = document.body) {
  const t = el("textarea", { value: text, style: "position:fixed;opacity:0" });
  into.append(t); t.select();
  const ok = document.execCommand("copy");
  t.remove();
  const was = button.dataset.label ||= button.textContent;
  button.textContent = ok ? "Copied" : "Copy failed"; setTimeout(() => { button.textContent = was; }, 1500);
}
const fold = (title, ...kids) => el("details", {}, el("summary", { textContent: title }), ...kids);

export function startPanel(workerUrl) {
  document.head.append(el("style", { textContent: css }));
  const tools = workerTools(workerUrl), eng = window.ENG;

  // The key stays in this browser: for good if "remember" is ticked, else until the tab closes.
  let cfg = { service: "gemini", keys: {}, models: {}, url: "", remember: true };
  // nosemgrep: insecure-object-assign -- This browser's own saved settings.
  try { Object.assign(cfg, JSON.parse(sessionStorage.getItem(STORE) || localStorage.getItem(STORE) || "{}")); } catch { /* start with the defaults */ }
  if (cfg.url && !online(cfg.url)) cfg.url = "";          // from a version that offered models on the PC
  const save = () => {
    try {
      localStorage.removeItem(STORE); sessionStorage.removeItem(STORE);
      (cfg.remember ? localStorage : sessionStorage).setItem(STORE, JSON.stringify(cfg));
    } catch { /* storage is blocked: the key lasts until the page is left */ }
  };
  // Only the Windows program can send requests for the page, and only for a browser on the same PC.
  const canRelay = () => !!eng.meta()?.relay && /^(127\.0\.0\.1|localhost)$/.test(location.hostname);
  const service = () => SERVICES[cfg.service] || SERVICES.gemini;
  const model = () => cfg.models[cfg.service] || service().model || "";
  const provider = () => service().make({ key: cfg.keys[cfg.service], model: model(), url: cfg.url });
  const ready = () => cfg.service === "paste" || !!model() && !!cfg.keys[cfg.service];

  // One conversation. o: {intro, placeholder, build, none, tools, fix, start() -> {base, ...}, review(r, answer, chat)}
  function chat(o) {
    const log = el("div", { className: "ai-log" }), settings = el("div", { className: "ai-set" });
    const box = el("textarea", { placeholder: o.placeholder, rows: 3, maxLength: 8000 });
    const send = el("button", { className: "go", textContent: "Send" });
    const ask = el("div", { className: "ai-ask" }, box, send);

    const add = node => { log.append(node); log.scrollTop = log.scrollHeight; return node; };
    const card = (kind, ...kids) => add(el("div", { className: "ai-it " + kind }, ...kids));
    const say = (kind, text) => card(kind, el("p", { textContent: text }));

    // ---- settings ----
    function show(open) {
      settings.hidden = !open; log.hidden = ask.hidden = open;
      if (open) drawSettings(); else box.focus();
    }
    function drawSettings() {
      const s = service(), note = el("p"), id = "aim" + Math.random().toString(36).slice(2);
      const models = el("datalist", { id });
      const pick = el("select", { onchange: () => { cfg.service = pick.value; save(); drawSettings(); } }, ...Object.entries(SERVICES).filter(([, v]) => !v.relay || canRelay()).map(([k, v]) => el("option", { value: k, textContent: v.label, selected: k === cfg.service })));
      const field = (label, props, set) => { const i = el("input", props); i.onchange = () => { set(i.value.trim()); save(); }; return el("label", {}, label, i); };
      settings.replaceChildren(el("label", {}, "AI service", pick), ...(cfg.service === "paste" ? [
        el("p", { textContent: "Works with any chat website, including free ChatGPT and Gemini accounts and Claude Pro. You copy a prompt from here into the chat, then paste the answer back." }),
      ] : [
        s.url && field("Service address", { value: cfg.url || DEFAULT_URL }, v => { cfg.url = v; note.textContent = !v || online(v) ? "" : "Use the address of an online service that starts with https://"; }),
        field("API key", { type: "password", autocomplete: "off", value: cfg.keys[cfg.service] || "" }, v => { cfg.keys[cfg.service] = v; }),
        el("p", {}, el("a", { href: s.key, target: "_blank", rel: "noopener noreferrer", textContent: "Get a key" })),
        (() => { const l = field("Model", { value: model(), autocomplete: "off" }, v => { cfg.models[cfg.service] = v; }); l.lastChild.setAttribute("list", id); return l; })(), models,
        el("button", { textContent: "List models", onclick: async e => {
          e.target.disabled = true; note.textContent = "Asking...";
          try {
            const found = await provider().models();
            models.replaceChildren(...found.map(m => el("option", { value: m })));
            note.textContent = found.length ? `${s.openList ? "Your first request checks the key." : "The key works."} ${found.length} models: ${found.slice(0, 40).join(", ")}${found.length > 40 ? ", ..." : ""}` : "The key works but lists no models.";
          } catch (x) { note.textContent = x.message; }
          e.target.disabled = false;
        } }), note,
        el("label", {}, el("input", { type: "checkbox", checked: cfg.remember, onchange: e => { cfg.remember = e.target.checked; save(); } }), "Remember the key in this browser"),
        el("p", { textContent: (s.relay ? "The key goes to OpenCode through this program, which does not save it." : "The key is sent only to the AI service, never to the controller.") + " Your wiresheet, or the script you ask about, goes to the AI service with every request. This page is not encrypted, so use a key with a spending limit." }),
      ]).filter(Boolean), el("button", { className: "go", textContent: "Done", onclick: () => { save(); show(false); } }));
    }

    // ---- requests ----
    let open = null;                  // a session that is waiting for the user's answer
    let busy = false;
    const setBusy = b => { busy = b; send.disabled = b; };
    async function submit() {
      const typed = box.value.trim();
      if (!typed || busy) return;
      if (!ready()) { show(true); return; }
      // Choices already made in a plan go along with what the user types.
      const text = open?.choices ? open.choices(typed) : typed;
      box.value = "";
      request(text);
    }
    // Shows that the work goes on: what is being done, and for how long already.
    let step = () => {};
    function working(text) {
      const what = el("span", { textContent: text }), clock = el("span", { className: "ai-clock", textContent: "0:00" }), long = el("p", { className: "ai-wait", hidden: true, textContent: "Still working. A large application can take a few minutes." });
      clock.setAttribute("aria-hidden", "true");                // a screen reader need not read every second
      const box = card("", el("p", { className: "ai-wait ai-busy" }, el("span", { className: "ai-spin" }), what, clock), long), t0 = Date.now();
      what.setAttribute("role", "status");
      const timer = setInterval(() => {
        if (!box.isConnected) return clearInterval(timer);
        const s = Math.floor((Date.now() - t0) / 1000);
        clock.textContent = Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
        if (long.hidden && s >= 45) { long.hidden = false; log.scrollTop = log.scrollHeight; }
      }, 500);
      step = t => { what.textContent = t; };
      return box;
    }
    // text null: go on with the open conversation after a failure.
    async function request(text, shown = text) {
      if (busy) return;
      if (!ready()) { show(true); return; }
      if (text !== null) add(el("div", { className: "ai-you", textContent: shown }));
      setBusy(true);
      const wait = working("Asking the AI...");
      try {
        open ||= { ...await o.start(), said: [] };
        if (text !== null) open.said.push(text);
        if (text !== null && o.units && !open.begun) {          // a new application: the user says in which units, before the AI starts
          if (open.card) open.card.inert = true;
          text = open.said.join("\n\n");
          if (needsUnits(open.base, text)) { wait.remove(); unitsCard(); setBusy(false); return; }
          open.said = [text];
        }
        open.begun = true;
        if (cfg.service === "paste") await pasteRound(text + (text !== null && open.tail || ""), wait);      // tail: a correction to a change under review
        else {
          open.session ||= new Session({ provider: { send: m => provider().send(m) }, base: open.base, tools: o.tools, fix: o.fix, change: o.change, log: t => { step(t); } });
          const s = open.session, r = await (text === null && s.messages.length ? s.retry() : s.ask(text ?? open.said.join("\n\n")));
          wait.remove();
          await finish(r, s.messages.at(-1).text);
          used(s.usage);
        }
      } catch (e) { wait.remove(); failed(o.none + ": " + e.message, []); }
      setBusy(false);
    }

    // What this request has cost so far, below the latest card.
    function used({ input, output, cached }) {
      const n = x => x.toLocaleString("en-US");
      const card = log.lastElementChild;
      if (!card || !(input + output)) return;
      card.append(el("p", { className: "ai-wait ai-used", textContent: `${n(input + output)} tokens for this request so far: ${n(input)} read${cached ? ` (${n(cached)} of them repeated, at a lower price)` : ""}, ${n(output)} written.` }));
      log.scrollTop = card.offsetTop - log.offsetTop - 8;
    }

    // The conversation stays open, so "Try again" goes on with the plan and the choices.
    function failed(title, problems) {
      const mine = open;
      const go = (textContent, act) => el("button", { textContent, onclick: () => { if (busy || open !== mine) return; row.inert = true; act(); } });
      const row = el("div", { className: "row" }, mine && go("Try again", () => request(null)),
        mine && go("Start over", () => { if (mine.card) mine.card.inert = true; open = null; say("", "Closed. " + o.none + "."); }));
      card("bad", el("p", { textContent: title }), problems.length && list(problems),
        mine && el("p", { className: "ai-wait", textContent: "Your request and choices are kept." }), row);
    }

    const ioTable = io => el("table", { className: "ai-io" }, ...io.map(p => el("tr", { title: p.why || "" },
      el("td", { textContent: p.terminal }), el("td", {}, p.name, p.optional && el("i", { textContent: " optional" })), el("td", { textContent: p.signal }))));
    // Tab-separated, so it pastes into a spreadsheet.
    const copyIo = io => el("button", { textContent: "Copy I/O list", onclick: e => copy(["Terminal\tPoint\tSignal\tNote", ...io.map(p => [p.terminal, p.name, p.signal, [p.optional && "optional", p.why, p.bacnet && "BACnet " + p.bacnet].filter(Boolean).join("; ")].join("\t"))].join("\n"), e.target) });

    function unitsCard() {
      const mine = open;
      const pick = (label, units) => el("button", { className: "go", textContent: label, onclick: () => { if (busy || open !== mine) return; request(unitsLine(units), label); } });
      const drop = el("button", { textContent: "Discard", onclick: () => { if (busy || open !== mine) return; open = null; mine.card.inert = true; say("", "Discarded. " + o.none + "."); } });
      mine.card = card("plan", el("p", {}, el("b", { textContent: "Metric or imperial units?" })),
        el("p", { className: "ai-wait", textContent: "Metric: \u00b0C, Pa, L/s. Imperial: \u00b0F, in. w.c., CFM. This sets the sensors, setpoints and BACnet units of the whole application." }),
        el("div", { className: "row" }, pick("Metric", "metric"), pick("Imperial", "imperial"), drop));
    }

    // The I/O the application needs, and the choices that are still open. Nothing is built yet.
    function planCard(r) {
      const { io, questions, count, over } = r.plan, mine = open, id = "aiq" + Math.random().toString(36).slice(2);
      let touched = false;
      const fields = questions.map((q, i) => {
        const boxes = q.options.map((o, k) => el("input", { type: q.multi ? "checkbox" : "radio", name: id + i, value: o, checked: q.recommended.includes(k) }));
        const other = el("input", { placeholder: q.options.length ? "Other" : "Your answer", maxLength: 300, ariaLabel: q.ask });
        if (!q.multi) { other.oninput = () => { if (other.value) boxes.forEach(b => { b.checked = false; }); }; boxes.forEach(b => { b.addEventListener("change", () => { other.value = ""; }); }); }
        return { q, read: () => [...boxes.filter(b => b.checked).map(b => b.value), other.value.trim()].filter(Boolean).join("; ") || (q.multi && q.options.length ? "None of these." : ""),
          node: el("fieldset", {}, el("legend", { textContent: q.ask }), ...boxes.map((b, k) => el("label", {}, b, q.options[k], q.recommended.includes(k) && el("i", { textContent: " recommended" }))), other) };
      });
      const answers = note => answerText(questions, fields.map(f => f.read()), note);
      const build = el("button", { className: "go", textContent: o.build, onclick: () => { if (busy || open !== mine) return; mine.choices = null; request(o.build + (questions.length ? " now with these choices:\n" + answers() : " now.")); } });
      const drop = el("button", { textContent: "Discard", onclick: () => { if (busy || open !== mine) return; open = null; c.inert = true; say("", "Discarded. " + o.none + "."); } });
      const c = card("plan", el("p", { textContent: r.reply.summary || "" }),
        ...(io.length ? [el("h4", { textContent: "I/O needed" }), ioTable(io), el("p", { className: "ai-wait", textContent: Object.keys(LIMITS).map(k => `${count[k]} of ${LIMITS[k]} ${k}`).join(", ") + (mine.base.objects?.length ? " in use after this change" : "") })] : []),
        ...some("Does not fit the board", over), ...some("Will assume", r.reply.assumptions),
        ...fields.map(f => f.node),
        el("p", { className: "ai-wait", textContent: o.none + " yet. You can also type a correction below." }),
        el("div", { className: "row" }, build, drop, io.length && copyIo(io)));
      c.addEventListener("change", () => { touched = true; });
      mine.tail = "";
      mine.choices = note => touched ? "My choices so far:\n" + answers(note) : note;
      mine.card = c;
      log.scrollTop = c.offsetTop - log.offsetTop - 8;
    }

    async function finish(r, answer) {
      if (open.card) open.card.inert = true;                      // answered
      if (r.plan) { planCard(r); return; }                        // keep the session
      if (r.problems.length) { failed(o.none + ". The AI's answer did not pass the checks:", r.problems); return; }
      const mine = open;
      if (o.review(r, answer, api) === "done") { open = null; return; }
      log.scrollTop = mine.card.offsetTop - log.offsetTop - 8;
    }
    // The card of a checked result: `use` accepts it, a typed correction goes to the AI with `tail`.
    function result(r, use, tail, ...kids) {
      const mine = open, by = mine.session?.model;
      const go = el("button", { className: "go", textContent: use.label, onclick: async () => {
        if (busy || open !== mine) return;
        setBusy(true); go.disabled = true;
        try { if (await use.run(mine, go)) { open = null; for (const e of mine.card.querySelectorAll(".ai-open")) e.remove(); } }      // the lists stay readable
        catch (e) { say("bad", o.none + ": " + e.message); }
        go.disabled = false; setBusy(false);
      } });
      const drop = el("button", { textContent: "Discard", onclick: () => { if (busy || open !== mine) return; open = null; mine.card.inert = true; say("", "Discarded. " + o.none + "."); } });
      const tests = fold(`${r.tests.length} simulated test${r.tests.length === 1 ? "" : "s"} passed`, list(r.reply.tests.map(testText))); tests.open = true;
      mine.card = card("review", el("p", { className: "ai-open" }, el("b", { textContent: use.state })), el("p", { textContent: r.reply.summary || "" }),
        by && by !== model() && cfg.service !== "paste" && el("p", { className: "ai-wait", textContent: `Built by ${by}, because ${model()} was busy or needed help.` }),
        ...kids, tests,
        el("p", { className: "ai-wait ai-open", textContent: "The AI wrote these tests itself. Is everything you asked for in them? If not, type what is missing below." }),
        el("div", { className: "row ai-open" }, go, drop));
      mine.choices = null; mine.tail = tail;
    }

    // What a test does, in words, so the user can see what it does not cover.
    const pairs = o => Object.entries(o || {}).map(([k, v]) => `${k} ${v}`).join(", ");
    const testText = t => `${t.name}: ${t.steps.map(s => `at ${s.t} s ${pairs(s.set)}`).join("; ")} \u2192 ${t.expect.map(e => `${e.t !== undefined ? `at ${e.t} s` : `${e.from} to ${e.to} s`} ${pairs(e.is)}`).join("; ")}`;

    // ---- without a key: the user carries the text to a chat website and back ----
    async function pasteRound(text, wait) {
      const first = !open.asked;
      let out = text;
      if (first) { const p = await o.tools.open(text, open.base); out = p.system + "\n\n" + p.text; open.asked = true; }
      wait.remove();
      if (first) pasteCard("Copy this prompt into a new chat, then paste the whole answer here.", "Copy prompt", out);
      else pasteCard("Send your answer in the same chat, then paste the new reply here.", "Copy my answer", out);
    }
    function pasteCard(info, label, out) {
      const mine = open, answer = el("textarea", { placeholder: "Paste the AI's answer", rows: 3 });
      const use = el("button", { className: "go", textContent: "Use this answer", onclick: async () => {
        if (busy || !answer.value.trim()) return;
        if (open !== mine) { say("bad", "This request is closed. Send a new one."); return; }
        setBusy(true); use.disabled = true;
        try {
          const r = await o.tools.evaluate(open.base, answer.value, mine.judged ? undefined : mine.said[0], unitsOf(open.base, mine.said.join("\n")));
          mine.judged = true;
          if (r.problems.length) {
            card("bad", el("p", { textContent: o.none + ". The answer did not pass the checks:" }), list(r.problems));
            pasteCard("Copy this back into the same chat, then paste the new answer here.", "Copy the problems", o.fix(r.problems, r.hints));
          } else await finish(r, answer.value);
        } catch (e) { say("bad", o.none + ": " + e.message); use.disabled = false; }
        setBusy(false);
      } });
      card("", el("p", { textContent: info }), el("div", { className: "row" }, el("button", { textContent: label, onclick: e => copy(out, e.target) })),
        el("p", {}), answer, el("div", { className: "row" }, use));
    }
    send.onclick = submit;
    box.onkeydown = e => { e.stopPropagation(); if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); submit(); } };
    settings.hidden = true;
    say("", o.intro);
    const api = { log, settings, ask, card, say, result, copyIo, ioTable,
      base: () => open.base, settingsOpen: () => show(settings.hidden), focus: () => { if (!log.hidden) box.focus(); },
      write: text => { show(false); box.value = text; box.focus(); } };
    return api;
  }

  // ---- the wiresheet's AI: objects, wires and settings ----
  async function sheet() {
    const r = await fetch("/api/program").catch(() => null);
    if (!r?.ok) throw new Error("cannot reach the controller");
    return r.json();
  }
  const main = chat({
    placeholder: "Describe an application or a change", build: "Build it", none: "Nothing was changed", units: true, tools: tools.sheet, fix: fixText, change: changeText,
    intro: "Describe what you want, for example \u201c4-pipe fan coil with a room sensor on UI1 and an occupancy contact on UI2\u201d, or a change such as \u201cadd a window contact on UI6 that stops the heating and cooling\u201d.\n\nNot sure of the details? Say only \u201cair handling unit for an office\u201d or ask \u201cwhat I/O do I need for two duty/standby pumps?\u201d. You get the I/O list and the choices to make first.\n\nYou see every change and its tests before anything happens. It goes live when you press Put it live, and Undo puts it back.\n\nThis AI works with the objects on the wiresheet. For the text of a script, use the AI tab in the script editor.",
    start: async () => { const from = await sheet(); return { from, base: fromProgram(from) }; },
    review(r, answer, c) {
      if (r.script) { scriptCard(r, c); return "done"; }
      const ch = r.changes, count = ch.added.length + ch.changed.length + ch.removed.length;
      const changes = fold(`${count} change${count === 1 ? "" : "s"}`, ...some("Added", ch.added), ...some("Changed", ch.changed), ...some("Removed", ch.removed)); changes.open = count <= 12;
      c.result(r, { label: "Put it live", state: "Not live yet", run: mine => putLive(r, answer, mine, c) },
        "\n\nYour last answer passed the checks but is not live. Reply with the complete JSON object again, corrected, with all edits and tests. The edits are applied to the original wiresheet.",
        ...some("Please check", r.check.warnings), ...some("Assumed", r.reply.assumptions), changes,
        r.io.length && fold(`I/O list: ${r.io.length} point${r.io.length === 1 ? "" : "s"}`, c.ioTable(r.io), el("div", { className: "row" }, c.copyIo(r.io))));
    },
  });
  // It needs the text of a script: that is the other AI's work.
  function scriptCard(r, c) {
    const { name, request } = r.script, known = eng.scripts().has(name);
    c.card("plan", el("p", { textContent: r.reply.summary || "" }), el("p", { textContent: known ? `The AI in the script editor changes ${name}. Your request goes along; press Send there.` : "The AI in the script editor writes it. This button adds a new script object and takes your request along; press Send there. Wire the object afterwards, by hand or by asking here." }),
      el("div", { className: "row" }, el("button", { className: "go", textContent: known ? "Open " + name : "New script", onclick: () => eng.askScript(known ? name : "", request) })));
  }
  async function putLive(r, answer, mine, c) {
    let from = mine.from, program = r.program;
    const now = await sheet();
    if (now.rev !== from.rev) {                                 // edited since: the checks must hold for that sheet too
      const again = await tools.sheet.evaluate(fromProgram(now), answer);
      if (again.problems.length) {
        mine.card.inert = true;
        c.card("bad", el("p", { textContent: "Nothing was changed. The wiresheet was edited in the meantime, and this change no longer passes the checks. Send the request again:" }), list(again.problems));
        return true;
      }
      from = now; program = again.program;
    }
    const done = await eng.applyAiChange(from, program);
    if (!done.ok) throw new Error("the controller refused it: " + done.error);
    const undo = el("button", { textContent: "Undo", onclick: async () => { undo.disabled = true; const ok = await eng.undoAiChange(done); undo.textContent = ok ? "Undone" : "Undo"; undo.disabled = ok; } });
    for (const b of c.log.querySelectorAll("button.ai-undo")) b.remove();     // only the latest change
    undo.classList.add("ai-undo");
    c.card("ok", el("p", { textContent: "Live on the controller." }), el("div", { className: "row" }, undo));
    return true;
  }

  // ---- the script editor's AI: the text of one script ----
  // ed: {script() -> {name, src, users, wired}, use(src)}; the result is text in the editor, not yet saved.
  function script(ed) {
    const c = chat({
      placeholder: "Describe what the script should do, or a change", build: "Write it", none: "The script was not changed", tools: tools.script, fix: scriptFix, change: scriptChange,
      intro: "Say what this script should do, for example \u201ckeep the fan running for 5 minutes after the cooling request ends; the time is a setting\u201d, or a change such as \u201cadd an alarm when the status is missing for 10 seconds\u201d.\n\nThis AI writes only the text of this script. It adds no objects or wires. You see the changed lines and tests first, then the text goes into the editor. It runs on the controller when you press Save.",
      start: () => ({ base: ed.script() }),
      review(r, answer, c) {
        const was = c.base().src, same = r.src.trimEnd() === was.trimEnd(), old = new Set(was.split("\n").map(l => l.trim()).filter(l => l.length > 1)),
          lines = r.src.split("\n").map(l => l.trim()).filter(l => l.length > 1), fresh = lines.filter(l => old.has(l)).length < lines.length * 0.3;      // then marks would only hide the new text
        const text = fold(same ? "The text stays as it is" : fresh ? "The new text, which replaces all of the old one" : "The new text", scriptText(fresh ? undefined : was, r.src)); text.open = !same;
        let sure = false;
        c.result(r, { label: "Use this text", state: "Not in the editor yet", run: (mine, go) => {
          if (ed.script().src !== mine.base.src && !sure) { sure = true; go.textContent = "Replace my newer text"; c.say("", "You changed the text after you sent the request. Press the button again to replace it, or discard this answer."); return false; }
          ed.use(r.src);
          c.card("ok", el("p", { textContent: "The text is in the editor. Try it in the Test tab, then press Save to run it on the controller. Discard changes goes back to the saved text." }));
          return true;
        } }, "\n\nYour last answer passed the checks but is not used yet. Reply with the complete JSON object again, corrected, with the whole text in \"src\" and all tests.",
          ...some("Please check", r.warnings), ...some("Assumed", r.reply.assumptions), text);
      },
    });
    const node = el("div", { className: "ai-chat" }, c.log, c.settings, c.ask);
    return { node, settings: c.settingsOpen, write: c.write, focus: c.focus };
  }

  const panel = el("aside", { id: "aiPanel" },
    el("div", { className: "ai-head" }, el("span", { textContent: "AI" }),
      el("button", { textContent: "Settings", onclick: main.settingsOpen }),
      el("button", { textContent: "\u2715", title: "Close", ariaLabel: "Close", onclick: () => toggle() })),
    main.log, main.settings, main.ask);
  panel.setAttribute("aria-label", "AI");
  document.getElementById("app").append(panel);
  panel.addEventListener("keydown", e => e.stopPropagation());       // the wiresheet's own shortcuts stay out
  const toggle = () => { panel.hidden = !panel.hidden; panel.style.display = panel.hidden ? "none" : ""; if (!panel.hidden) main.focus(); window.dispatchEvent(new Event("resize")); };
  panel.hidden = true; panel.style.display = "none";
  return { toggle, script, ashrae: () => ashraeWindow({ el, copy, sheet, check: tools.ashrae, eng }) };
}
