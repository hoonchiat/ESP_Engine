// The AI panel beside the wiresheet. It talks to the chosen AI service straight from the
// browser; the controller only receives the finished, checked change.
import { Session } from "../src/agent.js";
import { gemini, DEFAULT_MODEL } from "../src/providers/gemini.js";
import { claude } from "../src/providers/claude.js";
import { openai, DEFAULT_URL } from "../src/providers/openai.js";
import { fromProgram } from "../src/draft.js";
import { workerTools } from "./worker.js";
import css from "./panel.css";

const SERVICES = {
  gemini: { label: "Google Gemini (free or paid key)", make: gemini, model: DEFAULT_MODEL, key: "https://aistudio.google.com/apikey" },
  claude: { label: "Anthropic Claude (API key)", make: claude, key: "https://platform.claude.com/settings/keys" },
  openai: { label: "OpenAI or compatible (API key)", make: openai, url: true, key: "https://platform.openai.com/api-keys" },
  paste:  { label: "Copy and paste (no key)" },
};
const STORE = "ai_wiresheet";

const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids.filter(k => k != null && k !== false)); return e; };
const list = items => el("ul", {}, ...items.map(t => el("li", { textContent: t })));
const some = (title, items) => items?.length ? [el("h4", { textContent: title }), list(items)] : [];
const fold = (title, ...kids) => el("details", {}, el("summary", { textContent: title }), ...kids);

export function startPanel(workerUrl) {
  document.head.append(el("style", { textContent: css }));
  const tools = workerTools(workerUrl), eng = window.ENG;

  // The key stays in this browser: for good if "remember" is ticked, else until the tab closes.
  let cfg = { service: "gemini", keys: {}, models: {}, url: "", remember: true };
  try { Object.assign(cfg, JSON.parse(sessionStorage.getItem(STORE) || localStorage.getItem(STORE) || "{}")); } catch { /* start with the defaults */ }
  const save = () => {
    try {
      localStorage.removeItem(STORE); sessionStorage.removeItem(STORE);
      (cfg.remember ? localStorage : sessionStorage).setItem(STORE, JSON.stringify(cfg));
    } catch { /* storage is blocked: the key lasts until the page is left */ }
  };
  const service = () => SERVICES[cfg.service] || SERVICES.gemini;
  const model = () => cfg.models[cfg.service] || service().model || "";
  const provider = () => service().make({ key: cfg.keys[cfg.service], model: model(), url: cfg.url });
  const ready = () => cfg.service === "paste" || !!model() && (!!cfg.keys[cfg.service] || service().url && !!cfg.url);

  const log = el("div", { className: "ai-log" }), settings = el("div", { className: "ai-set" });
  const box = el("textarea", { placeholder: "Describe an application or a change", rows: 3, maxLength: 8000 });
  const send = el("button", { className: "go", textContent: "Send" });
  const ask = el("div", { className: "ai-ask" }, box, send);
  const panel = el("aside", { id: "aiPanel" },
    el("div", { className: "ai-head" }, el("span", { textContent: "AI" }),
      el("button", { textContent: "Settings", onclick: () => show(settings.hidden) }),
      el("button", { textContent: "\u2715", title: "Close", ariaLabel: "Close", onclick: () => toggle() })),
    log, settings, ask);
  panel.setAttribute("aria-label", "AI");
  document.getElementById("app").append(panel);

  const add = node => { log.append(node); log.scrollTop = log.scrollHeight; return node; };
  const card = (kind, ...kids) => add(el("div", { className: "ai-it " + kind }, ...kids));
  const say = (kind, text) => card(kind, el("p", { textContent: text }));

  // ---- settings ----
  function show(open) {
    settings.hidden = !open; log.hidden = ask.hidden = open;
    if (open) drawSettings(); else box.focus();
  }
  function drawSettings() {
    const s = service(), note = el("p");
    const models = el("datalist", { id: "aiModels" });
    const pick = el("select", { onchange: () => { cfg.service = pick.value; save(); drawSettings(); } }, ...Object.entries(SERVICES).map(([k, v]) => el("option", { value: k, textContent: v.label, selected: k === cfg.service })));
    const field = (label, props, set) => { const i = el("input", props); i.onchange = () => { set(i.value.trim()); save(); }; return el("label", {}, label, i); };
    settings.replaceChildren(el("label", {}, "AI service", pick), ...(cfg.service === "paste" ? [
      el("p", { textContent: "Works with any chat website, including free ChatGPT and Gemini accounts and Claude Pro. You copy a prompt from here into the chat, then paste the answer back." }),
    ] : [
      s.url && field("Service address", { value: cfg.url || DEFAULT_URL }, v => { cfg.url = v; }),
      field("API key", { type: "password", autocomplete: "off", value: cfg.keys[cfg.service] || "" }, v => { cfg.keys[cfg.service] = v; }),
      el("p", {}, el("a", { href: s.key, target: "_blank", rel: "noopener noreferrer", textContent: "Get a key" })),
      (() => { const l = field("Model", { value: model(), autocomplete: "off" }, v => { cfg.models[cfg.service] = v; }); l.lastChild.setAttribute("list", "aiModels"); return l; })(), models,
      el("button", { textContent: "List models", onclick: async e => {
        e.target.disabled = true; note.textContent = "Asking...";
        try {
          const found = await provider().models();
          models.replaceChildren(...found.map(m => el("option", { value: m })));
          note.textContent = found.length ? `The key works. ${found.length} models: ${found.slice(0, 40).join(", ")}${found.length > 40 ? ", ..." : ""}` : "The key works but lists no models.";
        } catch (x) { note.textContent = x.message; }
        e.target.disabled = false;
      } }), note,
      el("label", {}, el("input", { type: "checkbox", checked: cfg.remember, onchange: e => { cfg.remember = e.target.checked; save(); } }), "Remember the key in this browser"),
      el("p", { textContent: "The key is sent only to the AI service, never to the controller. Your wiresheet goes to the AI service with every request. This page is not encrypted, so use a key with a spending limit." }),
    ]).filter(Boolean), el("button", { className: "go", textContent: "Done", onclick: () => { save(); show(false); } }));
  }

  // ---- requests ----
  let open = null;                  // a session that is waiting for the user's answer
  let busy = false;
  const setBusy = b => { busy = b; send.disabled = b; };
  async function sheet() {
    const r = await fetch("/api/program").catch(() => null);
    if (!r?.ok) throw new Error("cannot reach the controller");
    return r.json();
  }

  async function submit() {
    const text = box.value.trim();
    if (!text || busy) return;
    if (!ready()) { show(true); return; }
    box.value = "";
    add(el("div", { className: "ai-you", textContent: text }));
    setBusy(true);
    const wait = card("", el("p", { className: "ai-wait", textContent: "Reading the wiresheet..." }));
    try {
      if (!open) { const from = await sheet(); open = { from, base: fromProgram(from), text }; }
      if (cfg.service === "paste") await pasteRound(text, wait);
      else {
        open.session ||= new Session({ provider: { send: m => provider().send(m) }, base: open.base, tools, log: t => { wait.firstChild.textContent = t; } });
        const r = await open.session.ask(text);
        wait.remove();
        await finish(r, text);
      }
    } catch (e) { wait.remove(); open = null; say("bad", "Nothing was changed: " + e.message); if (!box.value) box.value = text; }
    setBusy(false);
  }

  async function finish(r, text) {
    if (r.questions?.length) { card("", el("p", { textContent: "The AI needs to know:" }), list(r.questions)); return; }   // keep the session
    const { from } = open;
    open = null;
    if (r.problems.length) {
      card("bad", el("p", { textContent: "Nothing was changed. The AI's answer did not pass the checks:" }), list(r.problems),
        el("div", { className: "row" }, el("button", { textContent: "Try again", onclick: () => { if (!busy) { box.value = text; submit(); } } })));
      return;
    }
    const done = await eng.applyAiChange(from, r.program);
    if (!done.ok) { say("bad", "Nothing was changed. The controller refused it: " + done.error); return; }
    const c = r.changes, count = c.added.length + c.changed.length + c.removed.length;
    const undo = el("button", { textContent: "Undo", onclick: async () => { undo.disabled = true; const ok = await eng.undoAiChange(done); undo.textContent = ok ? "Undone" : "Undo"; undo.disabled = ok; } });
    for (const b of log.querySelectorAll("button.ai-undo")) b.remove();       // only the latest change
    undo.classList.add("ai-undo");
    card("ok", el("p", { textContent: r.reply.summary || "Done." }), el("p", { textContent: `Live on the controller. ${r.tests.length} of ${r.tests.length} simulated tests passed.` }),
      ...some("Assumed", r.reply.assumptions), ...some("Please check", r.check.warnings),
      fold(`${count} change${count === 1 ? "" : "s"}`, ...some("Added", c.added), ...some("Changed", c.changed), ...some("Removed", c.removed)),
      fold("Tests", list(r.tests.map(t => t.name))),
      el("div", { className: "row" }, undo));
  }

  // ---- without a key: the user carries the text to a chat website and back ----
  async function pasteRound(text, wait) {
    const first = !open.asked;
    let out = text;
    if (first) { const p = await tools.open(text, open.base); out = p.system + "\n\n" + p.text; open.asked = true; }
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
        const r = await tools.evaluate(open.base, answer.value);
        if (r.problems.length) {
          card("bad", el("p", { textContent: "Nothing was changed. The answer did not pass the checks:" }), list(r.problems));
          pasteCard("Copy this back into the same chat, then paste the new answer here.", "Copy the problems", await tools.fixText(r.problems));
        } else await finish(r, open.text);
      } catch (e) { say("bad", "Nothing was changed: " + e.message); use.disabled = false; }
      setBusy(false);
    } });
    card("", el("p", { textContent: info }), el("div", { className: "row" }, el("button", { textContent: label, onclick: e => copy(out, e.target) })),
      el("p", {}), answer, el("div", { className: "row" }, use));
  }
  // The controller's page is plain http, where browsers do not offer navigator.clipboard.
  function copy(text, button) {
    const t = el("textarea", { value: text, style: "position:fixed;opacity:0" });
    document.body.append(t); t.select();
    const ok = document.execCommand("copy");
    t.remove();
    const was = button.dataset.label ||= button.textContent;
    button.textContent = ok ? "Copied" : "Copy failed"; setTimeout(() => { button.textContent = was; }, 1500);
  }

  send.onclick = submit;
  box.onkeydown = e => { e.stopPropagation(); if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); submit(); } };
  panel.addEventListener("keydown", e => e.stopPropagation());       // the wiresheet's own shortcuts stay out
  const toggle = () => { panel.hidden = !panel.hidden; panel.style.display = panel.hidden ? "none" : ""; if (!panel.hidden && !log.hidden) box.focus(); window.dispatchEvent(new Event("resize")); };

  settings.hidden = true;
  panel.hidden = true; panel.style.display = "none";
  say("", "Describe what you want, for example \u201c4-pipe fan coil with a room sensor on UI1 and an occupancy contact on UI2\u201d, or a change such as \u201cadd a window contact on UI6 that stops the heating and cooling\u201d.\n\nChanges that pass the checks go live at once. Undo puts them back.");
  return { toggle };
}
