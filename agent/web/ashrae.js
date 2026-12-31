// The window of the ASHRAE check. Everything runs in the browser and nothing is sent to an AI.
import { ashraeText } from "../src/ashrae.js";

const STATES = [["not met", "Not met"], ["engineer", "For the engineer"], ["met", "Met"]];
export async function ashraeWindow({ el, copy, sheet, check, eng }) {
  document.getElementById("ashrae")?.remove();
  const body = el("div", { className: "as-body" }, el("p", { textContent: "Checking the program in the controller …" }));
  const close = () => box.close(), again = el("button", { textContent: "Check again", onclick: () => run() });
  const text = el("button", { textContent: "Copy list", disabled: true });
  const box = el("dialog", { id: "ashrae" }, el("div", { className: "as-head" }, el("span", { textContent: "ASHRAE check" }), text, again, el("button", { textContent: "\u2715", title: "Close", ariaLabel: "Close", onclick: close })), body,
    el("p", { className: "as-foot", textContent: "This checks the control program only. It does not show that a building complies with a standard." }));
  box.setAttribute("aria-label", "ASHRAE check");
  box.addEventListener("keydown", e => e.stopPropagation());                // the wiresheet's own shortcuts stay out
  box.addEventListener("close", () => box.remove());
  document.body.append(box); box.showModal();
  async function run() {
    again.disabled = text.disabled = true;
    try {
      const r = await check(await sheet());
      if (!r.items.length) body.replaceChildren(el("p", { textContent: "The wiresheet is empty, so there is nothing to check." }));
      else body.replaceChildren(...STATES.flatMap(([state, title]) => {
        const items = r.items.filter(i => i.state === state);
        return items.length ? [el("h4", { textContent: `${title} (${items.length})` }), ...items.map(i => el("div", { className: "as-item " + state.replace(" ", "-") },
          el("b", { textContent: i.topic }), el("i", { textContent: i.standard === "All" ? "All standards" : /^\d/.test(i.standard) ? "Standard " + i.standard : i.standard }), el("p", { textContent: i.text }),
          i.objects.length > 0 && el("div", { className: "as-obj" }, ...i.objects.map(name => el("button", { textContent: name, title: "Show it on the wiresheet", onclick: () => { close(); eng.showObject(name); } })))))] : [];
      }));
      text.disabled = !r.items.length; text.onclick = e => copy(ashraeText(r), e.target, box);
    } catch (e) { body.replaceChildren(el("p", { className: "as-bad", textContent: `The check did not run: ${e.message}` })); }
    again.disabled = false;
  }
  await run();
}
