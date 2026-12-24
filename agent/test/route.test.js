// No link may pass over an object, and every link must join its two ports.
import "../src/node.js";
import { test } from "node:test";
import assert from "node:assert/strict";
import { applyEdits, emptyDraft } from "../src/draft.js";
import { layout } from "../src/layout.js";
import { example } from "../src/prompt.js";
import { sheetBoxes, sheetRoutes } from "../src/preview.js";
import { ROUTE } from "../src/route.js";

const crossed = (pts, boxes, gap = 0) => boxes.filter(b => pts.slice(1).some(([x2, y2], i) => {
  const [x1, y1] = pts[i];
  return Math.max(x1, x2) > b.x - gap && Math.min(x1, x2) < b.x + b.w + gap && Math.max(y1, y2) > b.y - gap && Math.min(y1, y2) < b.y + b.h + gap;
}));
function verify(boxes, links, routes) {
  for (const l of links) {
    const p = routes.get(l.key);
    assert.ok(p, "no route for " + l.key);
    assert.deepEqual([p[0], p.at(-1)], [[l.x1, l.y1], [l.x2, l.y2]]);
    for (let i = 1; i < p.length; i++) assert.ok(p[i][0] === p[i - 1][0] || p[i][1] === p[i - 1][1], "a diagonal piece in " + l.key);
    assert.deepEqual(crossed(p, boxes), [], `${l.key} passes over an object`);
    assert.deepEqual(crossed(p.slice(1, -1), boxes, 3.9), [], `${l.key} touches an object`);
  }
}

for (const name of ["fcu", "rtu", "ahu"]) test(`${name}: every link goes around the objects`, () => {
  const d = layout(applyEdits(emptyDraft(), example(name).edits).draft), boxes = sheetBoxes(d), routes = sheetRoutes(d);
  assert.equal(routes.size, d.links.length);
  for (const [i, p] of routes) {
    assert.deepEqual(crossed(p, boxes), [], JSON.stringify(d.links[i]));
    assert.deepEqual(crossed(p.slice(1, -1), boxes, 3.9), [], JSON.stringify(d.links[i]));
  }
});

// Hand-placed sheets: any position and size, links in every direction, loops included.
test("300 random sheets", () => {
  let seed = 1;
  const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
  for (let k = 0; k < 300; k++) {
    const boxes = [];
    for (let t = 0; t < 400 && boxes.length < 5 + k % 40; t++) {
      const b = { x: 32 + rnd(1500), y: 26 + rnd(1100), w: 172, h: 50 + 20 * rnd(7) };
      // Objects that a user leaves less than this apart have no room for a line between them.
      if (boxes.every(o => b.x + b.w + 44 <= o.x || o.x + o.w + 44 <= b.x || b.y + b.h + 26 <= o.y || o.y + o.h + 26 <= b.y)) boxes.push(b);
    }
    const links = [];
    for (let i = 0; i < boxes.length * 2; i++) {
      const s = boxes[rnd(boxes.length)], e = boxes[rnd(boxes.length)];
      links.push({ key: i, net: s.x + "/" + s.y, x1: s.x + s.w, y1: s.y + 34, x2: e.x, y2: e.y + 34 + 20 * rnd((e.h - 30) / 20 | 0) });
    }
    verify(boxes, links, ROUTE.routeAll(boxes, links));
  }
});

test("a covered port still gets a link", () => {
  const boxes = [{ x: 40, y: 40, w: 172, h: 60 }, { x: 150, y: 50, w: 172, h: 60 }, { x: 500, y: 40, w: 172, h: 60 }];
  assert.ok(ROUTE.routeAll(boxes, [{ key: 1, net: 1, x1: 212, y1: 74, x2: 500, y2: 74 }]).get(1).length >= 2);
});
test("different outputs do not lie on top of each other when there is room", () => {
  const boxes = [0, 1, 2, 3].flatMap(i => [{ x: 40, y: 40 + 100 * i, w: 172, h: 60 }, { x: 320, y: 40 + 100 * i, w: 172, h: 60 }]);
  const links = [0, 1, 2, 3].map(i => ({ key: i, net: i, x1: 212, y1: 74 + 100 * i, x2: 320, y2: 74 + 100 * (3 - i) }));
  const r = ROUTE.routeAll(boxes, links), xs = [0, 1, 2, 3].map(i => r.get(i)[1][0]);
  assert.equal(new Set(xs).size, 4, "each upright run has its own line: " + xs);
});
