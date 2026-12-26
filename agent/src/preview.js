// Draws a draft as SVG in the wiresheet's own style, for viewing without a controller.
import { ROUTE } from "./route.js";
import { slotsOf, slotOf, typeOf, BOARD, useScripts } from "./catalog.js";
import { NODE_W, HEAD_H, ROW_H, nodeHeight } from "./layout.js";

const esc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const HEAD = { input: "#13331f", control: "#223049", output: "#33280f" };
const COLOR = { bool: "#a371f7", float: "#58a6ff" };

const at = (o, slot, dir) => {
  const i = slotsOf(o.type, dir).findIndex(s => s.name === slot);
  return [o.x + (dir === "out" ? NODE_W : 0), o.y + HEAD_H + i * ROW_H + ROW_H / 2];
};
export const sheetBoxes = d => d.objects.map(o => ({ x: o.x, y: o.y, w: NODE_W, h: nodeHeight(o) }));
export function sheetRoutes(d) {                              // Map(link index -> corner points)
  const by = new Map(d.objects.map(o => [o.name, o]));
  return ROUTE.routeAll(sheetBoxes(d), d.links.map((l, key) => {
    const [x1, y1] = at(by.get(l.src), l.srcSlot, "out"), [x2, y2] = at(by.get(l.dst), l.dstSlot, "in");
    return { key, net: l.src + "." + l.srcSlot, x1, y1, x2, y2 };
  }));
}

// highlight: names of new objects (green outline) and changed objects (amber outline).
export function toSvg(d, highlight = {}) {
  useScripts(d);
  const w = Math.max(400, ...d.objects.map(o => o.x + NODE_W)) + 40, h = Math.max(200, ...d.objects.map(o => o.y + nodeHeight(o))) + 40;
  const by = new Map(d.objects.map(o => [o.name, o])), p = [];
  p.push(`<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}" font-family="system-ui,Segoe UI,Arial,sans-serif">`,
    `<rect width="${w}" height="${h}" fill="#0e1116"/>`);
  const routes = sheetRoutes(d);
  for (const [i, l] of d.links.entries())
    p.push(`<path d="${ROUTE.path(routes.get(i))}" fill="none" stroke="${COLOR[slotOf(by.get(l.src).type, l.srcSlot).type]}" stroke-width="1.6" opacity=".75"/>`);
  for (const o of d.objects) {
    const t = typeOf(o.type), b = BOARD[o.type], hh = nodeHeight(o);
    const edge = highlight.added?.has(o.name) ? "#3fb950" : highlight.changed?.has(o.name) ? "#d29922" : "#30363d";
    p.push(`<g><title>${esc(o.name)} (${esc(o.type)})${o.expr ? " = " + esc(o.expr) : ""}</title>`,
      `<rect x="${o.x}" y="${o.y}" width="${NODE_W}" height="${hh}" rx="8" fill="#1b222b" stroke="${edge}" stroke-width="${edge === "#30363d" ? 1.5 : 2.5}"/>`,
      `<rect x="${o.x + 1}" y="${o.y + 1}" width="${NODE_W - 2}" height="${HEAD_H - 1}" rx="7" fill="${HEAD[t.category]}"/>`,
      `<text x="${o.x + 9}" y="${o.y + 16}" fill="#e6edf3" font-size="12" font-weight="700">${esc(o.name)}</text>`);
    if (b && o.slots.ch > 0) p.push(`<text x="${o.x + NODE_W - 9}" y="${o.y + 16}" fill="#8b949e" font-size="11" text-anchor="end">${b.term}${o.slots.ch}</text>`);
    for (const s of slotsOf(o.type, "in")) {
      const [x, y] = at(o, s.name, "in"), linked = d.links.some(l => l.dst === o.name && l.dstSlot === s.name);
      const v = o.slots[s.name];
      p.push(`<circle cx="${x}" cy="${y}" r="5" fill="${COLOR[s.type]}"${linked ? ' stroke="#e6edf3"' : ""}/>`,
        `<text x="${x + 11}" y="${y + 4}" fill="#e6edf3" font-size="11">${esc(s.name)}${!linked && v !== undefined ? ` <tspan fill="#8b949e">${esc(v)}</tspan>` : ""}</text>`);
    }
    for (const s of slotsOf(o.type, "out")) {
      const [x, y] = at(o, s.name, "out");
      p.push(`<circle cx="${x}" cy="${y}" r="5" fill="${COLOR[s.type]}"/>`, `<text x="${x - 11}" y="${y + 4}" fill="#8b949e" font-size="11" text-anchor="end">${esc(s.name)}</text>`);
    }
    p.push("</g>");
  }
  return p.join("\n") + "\n</svg>\n";
}
