// route.js - finds a path for every wiresheet link that goes around the objects.
//
// Links run on a grid of horizontal and vertical lines. Each link is an A* search in
// which distance, bends, crossing another link and lying on top of another link all cost
// something, and passing through an object costs so much that it only happens when there
// is no other way (for example a port that is covered by another object).
// Used by app.js, and by the agent's tests and SVG preview.
const ROUTE = (() => {
  "use strict";
  const G = 8;                       // grid pitch, px
  const MX = 12, MY = 8;             // clearance beside and above/below an object
  const STEP = 10, OWN = 6;          // cost of one grid step; on a line of the same output
  const BEND = 40, CROSS = 25, OVERLAP = 120, THROUGH = 20000;
  const DX = [1, 0, -1, 0], DY = [0, 1, 0, -1];   // right, down, left, up

  // boxes: [{x,y,w,h}]. links: [{key, net, x1,y1, x2,y2}]; net is the same for all links
  // of one output, so those may share a line. Returns Map(key -> [[x,y],..]).
  function routeAll(boxes, links) {
    const out = new Map();
    if (!links.length) return out;
    let maxX = 0, maxY = 0;
    for (const b of boxes) { maxX = Math.max(maxX, b.x + b.w); maxY = Math.max(maxY, b.y + b.h); }
    for (const l of links) { maxX = Math.max(maxX, l.x1, l.x2); maxY = Math.max(maxY, l.y1, l.y2); }
    const W = Math.ceil(maxX / G) + 14, H = Math.ceil(maxY / G) + 14, N = W * H;
    const X = c => c * G + 4, Y = r => r * G + 4;            // grid line positions
    const colAfter = x => Math.min(W - 1, Math.max(0, Math.ceil((x - 4) / G)));
    const colBefore = x => Math.min(W - 1, Math.max(0, Math.floor((x - 4) / G)));
    const rowAt = y => Math.min(H - 1, Math.max(0, Math.round((y - 4) / G)));

    const wall = new Uint8Array(N);
    for (const b of boxes) {
      const c0 = Math.max(0, Math.floor((b.x - MX - 4) / G) + 1), c1 = Math.min(W - 1, Math.ceil((b.x + b.w + MX - 4) / G) - 1);
      const r0 = Math.max(0, Math.floor((b.y - MY - 4) / G) + 1), r1 = Math.min(H - 1, Math.ceil((b.y + b.h + MY - 4) / G) - 1);
      for (let r = r0; r <= r1; r++) wall.fill(1, r * W + c0, r * W + c1 + 1);
    }
    // Which output already has a line through a cell, per orientation. 0 = none, -1 = several.
    const useH = new Int32Array(N), useV = new Int32Array(N);
    const nets = new Map();
    const netId = n => { if (!nets.has(n)) nets.set(n, nets.size + 1); return nets.get(n); };

    const cost = new Int32Array(N * 4), seen = new Int32Array(N * 4), from = new Int8Array(N * 4);
    let run = 0;

    function search(l, net) {
      run++;
      const r1 = rowAt(l.y1), r2 = rowAt(l.y2);
      const start = r1 * W + colAfter(l.x1 + MX), ec = colBefore(l.x2 - MX), end = r2 * W + ec;
      const heap = new Heap();
      const h = (c, r) => STEP * (Math.abs(c - ec) + Math.abs(r - r2)) + (r !== r2 ? BEND : 0);
      const push = (cell, d, g, prev) => {
        const s = cell * 4 + d;
        if (seen[s] === run && cost[s] <= g) return;
        seen[s] = run; cost[s] = g; from[s] = prev;
        heap.push(g + h(cell % W, (cell / W) | 0), s, g);
      };
      push(start, 0, 0, -1);
      while (heap.n) {
        const s = heap.pop(), g = heap.g;
        if (cost[s] !== g) continue;                         // an older, worse entry
        const cell = s >> 2, d = s & 3;
        if (cell === end && d !== 2) return trace(s, start);  // must arrive heading right, or from above/below
        const c = cell % W, r = (cell / W) | 0;
        for (let e = 0; e < 4; e++) {
          if (((e + 2) & 3) === d) continue;                 // no turning back on itself
          const nc = c + DX[e], nr = r + DY[e];
          if (nc < 0 || nr < 0 || nc >= W || nr >= H) continue;
          const next = nr * W + nc, along = e & 1 ? useV : useH, across = e & 1 ? useH : useV;
          let k = along[next] === net && along[cell] === net ? OWN : STEP;
          if (e !== d) { k += BEND; if (across[cell] && across[cell] !== net || along[cell] && along[cell] !== net) k += CROSS; }
          if (wall[next]) k += THROUGH;
          if (along[next] && along[next] !== net) k += OVERLAP;
          if (across[next] && across[next] !== net) k += CROSS;
          push(next, e, g + k, d);
        }
      }
      return null;
    }
    function trace(s, start) {
      const cells = [];
      for (;;) {
        const cell = s >> 2, d = s & 3, p = from[s];
        cells.push(cell);
        if (cell === start && p < 0) break;
        s = (cell - DY[d] * W - DX[d]) * 4 + p;
      }
      return cells.reverse();
    }
    function mark(cells, net) {
      const set = (a, i) => { a[i] = !a[i] || a[i] === net ? net : -1; };
      for (let i = 1; i < cells.length; i++) {
        const a = Math.abs(cells[i] - cells[i - 1]) === 1 ? useH : useV;
        set(a, cells[i - 1]); set(a, cells[i]);
      }
      set(useH, cells[0]); set(useH, cells[cells.length - 1]);
    }

    // Short links first: they have the least room to go elsewhere.
    const len = l => Math.abs(l.x2 - l.x1) + Math.abs(l.y2 - l.y1);
    for (const l of [...links].sort((a, b) => len(a) - len(b) || (a.key < b.key ? -1 : 1))) {
      const net = netId(l.net), cells = search(l, net);
      if (!cells) continue;
      mark(cells, net);
      // Corners only. The first and last level runs sit exactly at the ports' height.
      const pts = cells.map(i => [X(i % W), Y((i / W) | 0)]);
      let a = 0, b = pts.length - 1;
      while (a < b && pts[a + 1][1] === pts[0][1]) a++;
      while (b > 0 && pts[b - 1][1] === pts[pts.length - 1][1]) b--;
      if (a >= b) {                                           // level all the way
        const mid = pts[pts.length >> 1][0];
        out.set(l.key, l.y1 === l.y2 ? [[l.x1, l.y1], [l.x2, l.y2]] : [[l.x1, l.y1], [mid, l.y1], [mid, l.y2], [l.x2, l.y2]]);
        continue;
      }
      const p = [[l.x1, l.y1], [pts[a][0], l.y1]];
      for (let i = a + 1; i < b; i++) if (!(pts[i - 1][0] === pts[i][0] && pts[i][0] === pts[i + 1][0]) && !(pts[i - 1][1] === pts[i][1] && pts[i][1] === pts[i + 1][1])) p.push(pts[i]);
      p.push([pts[b][0], l.y2], [l.x2, l.y2]);
      out.set(l.key, p);
    }
    return out;
  }

  // A binary heap in plain arrays: priority, state, cost so far.
  class Heap {
    constructor() { this.n = 0; this.f = []; this.s = []; this.c = []; this.g = 0; }
    push(f, s, c) {
      let i = this.n++;
      while (i) { const p = (i - 1) >> 1; if (this.f[p] <= f) break; this.f[i] = this.f[p]; this.s[i] = this.s[p]; this.c[i] = this.c[p]; i = p; }
      this.f[i] = f; this.s[i] = s; this.c[i] = c;
    }
    pop() {
      const top = this.s[0]; this.g = this.c[0];
      const n = --this.n, f = this.f[n], s = this.s[n], c = this.c[n];
      let i = 0;
      for (;;) {
        let k = 2 * i + 1;
        if (k >= n) break;
        if (k + 1 < n && this.f[k + 1] < this.f[k]) k++;
        if (this.f[k] >= f) break;
        this.f[i] = this.f[k]; this.s[i] = this.s[k]; this.c[i] = this.c[k]; i = k;
      }
      this.f[i] = f; this.s[i] = s; this.c[i] = c;
      return top;
    }
  }

  // SVG path data with rounded corners.
  function path(p, radius = 6) {
    let d = `M ${p[0][0]} ${p[0][1]}`;
    for (let i = 1; i < p.length - 1; i++) {
      const [x, y] = p[i], a = p[i - 1], b = p[i + 1];
      const la = Math.abs(x - a[0]) + Math.abs(y - a[1]), lb = Math.abs(b[0] - x) + Math.abs(b[1] - y);
      const r = Math.min(radius, la / 2, lb / 2);
      if (!r) continue;
      d += ` L ${x + Math.sign(a[0] - x) * r} ${y + Math.sign(a[1] - y) * r} Q ${x} ${y} ${x + Math.sign(b[0] - x) * r} ${y + Math.sign(b[1] - y) * r}`;
    }
    const e = p[p.length - 1];
    return d + ` L ${e[0]} ${e[1]}`;
  }
  // The plain curve, for a link that is being dragged.
  function curve(x1, y1, x2, y2) {
    const dx = Math.max(30, Math.abs(x2 - x1) / 2);
    return `M ${x1} ${y1} C ${x1 + dx} ${y1}, ${x2 - dx} ${y2}, ${x2} ${y2}`;
  }
  return { routeAll, path, curve };
})();
