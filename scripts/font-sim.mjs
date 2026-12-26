// A line-for-line copy of the receiver's text painter (Esp32/RX_panel/RX_panel.ino:
// glyphGeom, sizeFor, srcEff, sChar) running on the real glyph tables in
// Esp32/shared/fonts.h and fonts_win.h. There is no C compiler for the PC on this project, so this
// is how the painter is exercised: test/fonts.test.js measures what it draws.
// If you change the painter in the sketch, change it here too.
import fs from 'node:fs';
import { fileURLToPath } from 'node:url';

const read = (name) => fs.readFileSync(fileURLToPath(new URL(`../Esp32/shared/${name}`, import.meta.url)), 'utf8');
const src = read('fonts.h') + read('fonts_win.h');

const table = (name) => {
  const m = src.match(new RegExp(`static const u?int\\d+_t ${name}\\[\\] = \\{([\\s\\S]*?)\\};`));
  return m[1].split(',').map((s) => s.trim()).filter(Boolean).map(Number);
};

// The rows of one GFont table; {} (a font with no bold face) becomes null.
function faces(tableName) {
  const list = src.match(new RegExp(`static const GFont ${tableName}\\[\\] = \\{([\\s\\S]*?)\\n\\};`))[1]
    .replace(/GF_(\w+)\(("[^"]+")\)/g, (_, sym, name) =>
      src.match(new RegExp(`#define GF_${sym}\\(name\\) (\\{.*\\})`))[1].replace('name', name));
  return [...list.matchAll(/\{\}|\{ "([^"]+)", (\w+), (\w+), (\w+), (\d+), (\d+), (\d+), (\d+), (\d+)(?:, (\d))? \}/g)].map((m) => m[1] ? {
    name: m[1], widths: table(m[2]), offs: table(m[3]), bits: table(m[4]),
    height: +m[5], first: +m[6], count: +m[7], gap: +m[8], spaceW: +m[9], hair: +(m[10] || 0),
  } : null);
}
export const fonts = faces('GFONTS');              // by font number, null = removed
export const boldFonts = faces('GFONTS_BOLD');
export const meta = [...src.matchAll(/^  \{ "([^"]+)", (\d+), (\d+), (\d+) \},/gm)].map((m) => ({ name: m[1], height: +m[2] }));

// Mirrors sfFace() and boldPx(): what a font is drawn with when bold is on.
export const bold = (i, px) => (boldFonts[i] ? { face: boldFonts[i], sm: 0 }
  : { face: fonts[i], sm: px < 24 ? 1 : Math.floor((px + 8) / 16) });

const idx = (f, c) => c.charCodeAt(0) - f.first;
const has = (f, c) => idx(f, c) >= 0 && idx(f, c) < f.count && f.widths[idx(f, c)] > 0;
const glyphW = (f, c) => (has(f, c) ? f.widths[idx(f, c)] : f.spaceW);
const bit = (f, c, x, y) => (f.bits[f.offs[idx(f, c)] + x * ((f.height + 7) >> 3) + (y >> 3)] >> (y & 7)) & 1;
const rnd2 = (a, b) => Math.floor((a * 2 + b) / (2 * b));

function inkRows(f, c, t, b) {
  if (!has(f, c)) return [t, b];
  for (let x = 0; x < f.widths[idx(f, c)]; x++)
    for (let y = 0; y < f.height; y++) if (bit(f, c, x, y)) { t = Math.min(t, y); b = Math.max(b, y); }
  return [t, b];
}

export function glyphGeom(f, c, z) {
  const g = { w: glyphW(f, c), l: 0, inkSrc: 0, Lo: 0, inkOut: 0, adv: 0 };
  let adv = rnd2(g.w * z.px, z.h);
  if (has(f, c)) {
    const w = f.widths[idx(f, c)];
    let l = -1, r = -1;
    for (let x = 0; x < w; x++) {
      let any = 0;
      for (let y = 0; y < f.height; y++) any |= bit(f, c, x, y);
      if (any) { if (l < 0) l = x; r = x; }
    }
    if (l >= 0) {
      g.w = w; g.l = l; g.inkSrc = r - l + 1;
      g.inkOut = Math.max(1, rnd2(g.inkSrc * z.px, z.h));
      g.Lo = rnd2(l * z.px, z.h);
      if (adv < g.Lo + g.inkOut) adv = g.Lo + g.inkOut;
      adv += z.sm;
    }
  }
  g.adv = Math.max(1, adv);
  return g;
}

const inkOf = (f, c) => { const [t, b] = inkRows(f, c, 1 << 20, -1); return b < 0 ? null : [t, b]; };

// The lines a character stands between, as source rows (-1 = it keeps its own).
function linesFor(c, z) {
  const tail = 'gjpqy'.includes(c);
  let top = z.capT;
  if (c >= 'a' && c <= 'z') top = 'bdfhkl'.includes(c) ? z.ascT : 'ijt'.includes(c) ? -1 : z.xT;
  return [top, tail ? z.tailB : z.capB];
}
const alnum = (c) => /[A-Za-z0-9]/.test(c);
const snapTop = (z, c, gt, line) => (line >= 0 && line - gt <= z.os && (gt < line || (alnum(c) && gt - line <= z.os)) ? line : gt);
const snapBot = (z, c, gb, line) => (line >= 0 && gb - line <= z.os && (gb > line || (alnum(c) && line - gb <= z.os)) ? line : gb);

export function sizeFor(f, str, px, sm = 0) {
  const z = { px, capT: -1, capB: -1, xT: -1, ascT: -1, tailB: -1, os: 0, sm };
  const cap = inkOf(f, 'H') || inkOf(f, '0');
  if (cap) {
    [z.capT, z.capB] = cap;
    z.os = Math.max(1, (cap[1] - cap[0] + 1 + 8) >> 4);
    const x = inkOf(f, 'x'), h = inkOf(f, 'h'), p = inkOf(f, 'p');
    if (x) z.xT = x[0];
    if (h) z.ascT = Math.abs(h[0] - z.capT) <= z.os ? z.capT : h[0];
    if (p) z.tailB = p[1];
  }
  let top = 1 << 20, bot = -1;
  for (const c of str) {
    const r = inkOf(f, c);
    if (!r) continue;
    const [lt, lb] = linesFor(c, z);
    top = Math.min(top, snapTop(z, c, r[0], lt));
    bot = Math.max(bot, snapBot(z, c, r[1], lb));
  }
  if (cap) { top = Math.min(top, cap[0]); bot = Math.max(bot, cap[1]); }
  if (bot < 0) { z.h = f.height; z.top = 0; } else { z.h = bot - top + 1; z.top = top; }
  return z;
}

// The source rows a character is cut into and the LED row each cut lands on.
function cutsFor(c, z) {
  const cuts = [[z.top, 0]], end = z.top + z.h;
  const [lt] = linesFor(c, z);
  const add = (s) => {
    const [ps, po] = cuts[cuts.length - 1];
    const o = rnd2((s - z.top) * z.px, z.h);
    if (s > ps && s < end && o > po && o < z.px) cuts.push([s, o]);
  };
  if (z.capT >= 0) {
    if (lt >= 0) add(lt);
    if (z.xT >= 0 && c >= 'a' && c <= 'z' && lt !== z.xT) add(z.xT);
    add(z.capB + 1);
    if ('gjpqy'.includes(c) && z.tailB >= 0) add(z.tailB + 1);
  }
  cuts.push([end, z.px]);
  return cuts;
}

// Reads one source pixel with the glyph's first and last ink row (gt, gb) moved
// to the rows eT and eB: extra rows are folded in, a missing row is repeated.
function srcEff(f, c, x, y, gt, gb, eT, eB) {
  if (y < eT || y > eB) return 0;
  if (y === eT && gt < eT) { for (let k = gt; k <= eT; k++) if (bit(f, c, x, k)) return 1; return 0; }
  if (y === eB && gb > eB) { for (let k = eB; k <= gb; k++) if (bit(f, c, x, k)) return 1; return 0; }
  return bit(f, c, x, Math.max(gt, Math.min(gb, y)));
}

const HAIR_ROWS = 64, HAIR_COLS = 80, HAIR_MIN = 40;
// Returns the glyph as rows of 0/1, z.px rows by glyphGeom(...).adv columns.
export function renderGlyph(f, c, z) {
  const q = glyphGeom(f, c, z);
  const out = Array.from({ length: z.px }, () => new Array(q.adv).fill(0));
  if (!q.inkSrc) return out;
  const [gt, gb] = inkRows(f, c, 1 << 20, -1);
  const [lt, lb] = linesFor(c, z);
  const eT = snapTop(z, c, gt, lt), eB = snapBot(z, c, gb, lb);
  const cuts = cutsFor(c, z);
  // Any ink lights a glyph's first or last LED row when shrinking a lot, or when it
  // is a point narrower than two LEDs (the flag of a 1, the foot of a V).
  const point = (y) => {
    let n = 0;
    for (let x = q.l; x < q.l + q.inkSrc; x++) n += srcEff(f, c, x, y, gt, gb, eT, eB) ? 1 : 0;
    return n * q.inkOut < 2 * q.inkSrc;
  };
  const ptT = point(eT), ptB = point(eB), shrink = 2 * z.px < z.h;
  const hair = f.hair && z.px <= HAIR_ROWS && z.px < z.h && q.inkOut <= HAIR_COLS;
  const cv = Array.from({ length: q.inkOut }, () => new Array(z.px).fill(0));
  for (let ox = q.Lo; ox < q.Lo + q.inkOut; ox++) {
    const xa = q.l * q.inkOut + (ox - q.Lo) * q.inkSrc, xb = xa + q.inkSrc;
    const cx0 = Math.floor(xa / q.inkOut);
    const cx1 = Math.min(Math.floor((xb - 1) / q.inkOut), q.w - 1);
    for (let oy = 0, k = 0; oy < z.px; oy++) {
      while (oy >= cuts[k + 1][1]) k++;
      const n = cuts[k + 1][1] - cuts[k][1], len = cuts[k + 1][0] - cuts[k][0];
      const need = q.inkSrc * len;                     // the area of one LED
      const ya = cuts[k][0] * n + (oy - cuts[k][1]) * len, yb = ya + len;
      const cy0 = Math.floor(ya / n), cy1 = Math.floor((yb - 1) / n);
      const first = cy0 <= eT && eT <= cy1 && ya <= eT * n, last = cy0 <= eB && eB <= cy1 && yb >= (eB + 1) * n;
      let cov = 0, edge = 0;
      for (let cx = cx0; cx <= cx1; cx++) {
        const ovx = Math.min(xb, (cx + 1) * q.inkOut) - Math.max(xa, cx * q.inkOut);
        if (ovx <= 0) continue;
        for (let cy = cy0; cy <= cy1; cy++) {
          const ovy = Math.min(yb, (cy + 1) * n) - Math.max(ya, cy * n);
          if (ovy > 0 && srcEff(f, c, cx, cy, gt, gb, eT, eB)) { cov += ovx * ovy; if ((first && cy === eT) || (last && cy === eB)) edge += ovx; }
        }
      }
      const tip = (ptT && first) || (ptB && last) || (shrink && ((cy0 <= eT && eT <= cy1) || (cy0 <= eB && eB <= cy1)));
      const lit = cov * 2 >= need || (cov > 0 && tip) || edge * 2 >= q.inkSrc;
      cv[ox - q.Lo][oy] = lit ? 100 : Math.floor((cov * 200) / need);
      if (lit) out[oy][ox] = 1;
    }
  }
  if (hair) {
    const at = (x, y) => (x < 0 || y < 0 || x >= q.inkOut || y >= z.px ? 0 : cv[x][y]);
    const thin = (p, a, b) => a < 100 && b < 100 && p > a && p >= b && p + a + b >= HAIR_MIN;
    for (let x = 0; x < q.inkOut; x++) for (let y = 0; y < z.px; y++) {
      const p = cv[x][y];
      if (p < 100 && (thin(p, at(x, y - 1), at(x, y + 1)) || thin(p, at(x - 1, y), at(x + 1, y)))) out[y][q.Lo + x] = 1;
    }
  }
  if (z.sm) for (const row of out) {
    let room = 255;
    for (let ox = q.Lo + q.inkOut - 1; ox >= q.Lo; ox--) {
      if (!row[ox]) { room++; continue; }
      for (let k = 1; k <= z.sm && k < room; k++) row[ox + k] = 1;
      room = 0;
    }
  }
  return out;
}

// Mirrors inkSpan() and the centring in drawStatic(): where the first and last lit
// column of a message land, and the x that puts the ink in the middle of width W.
export function centreX(f, str, z, W) {
  const gp = Math.max(1, Math.floor((f.gap * z.px) / z.h));
  let x = 0, a = -1, b = -1;
  for (const c of str) {
    const q = glyphGeom(f, c, z);
    if (q.inkSrc) { if (a < 0) a = x + q.Lo; b = x + q.Lo + q.inkOut + z.sm; }
    x += q.adv + gp;
  }
  return a < 0 ? null : { x: Math.floor((W - (b - a)) / 2) - a, a, b, gp };
}

export const inkHeight = (g) => {
  const rows = g.map((r, y) => (r.some(Boolean) ? y : -1)).filter((y) => y >= 0);
  return rows.length ? rows[rows.length - 1] - rows[0] + 1 : 0;
};
export const litRuns = (row) => {
  const runs = [];
  let n = 0;
  for (const v of row) { if (v) n++; else if (n) { runs.push(n); n = 0; } }
  if (n) runs.push(n);
  return runs;
};
