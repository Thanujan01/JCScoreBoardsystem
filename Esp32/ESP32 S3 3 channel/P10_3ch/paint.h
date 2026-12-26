/* =====================================================================
   paint.h - drawing text onto a surface
   ---------------------------------------------------------------------
   A surface is one picture on one channel, or on several joined channels.
   Everything below sPixel() is the text painter of the P10 scoreboard
   receiver, kept as it was proven there: sized by target pixel height,
   overshoot folded into the cap row, glyph edges pinned to whole LEDs,
   and an output pixel lit when at least half of it is ink.
   ===================================================================== */
#pragma once
#include "config.h"
#include "driver.h"

/* ---------- surface primitives ---------- */
static inline void sPixel(Surf &s, int x, int y, bool on) {
  if (x < 0 || y < 0 || x >= s.W || y >= s.H) return;
  for (int i = 0; i < s.nPl; i++) {
    const Place &p = s.pl[i];
    chanLogPixel(*p.c, x - p.ox, y - p.oy, on);
  }
}

static void sClear(Surf &s, bool on) {
  for (int i = 0; i < s.nPl; i++) chanClear(*s.pl[i].c, on);
}

static void sPresent(Surf &s) {
  for (int i = 0; i < s.nPl; i++) chanPresent(*s.pl[i].c);
}

static void sFillRect(Surf &s, int x, int y, int w, int h, bool on) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) sPixel(s, i, j, on);
}

// ---------------------------------------------------------------------
// Fonts. Font 0 is the 5x7 that was always here; 1..N came from the
// uploaded header files. All of them share one storage layout, so there
// is exactly one decoder (see fonts.h for the format).
// ---------------------------------------------------------------------
static inline const GFont &gf(int i) {
  return GFONTS[(i >= 0 && i < GFONT_COUNT) ? i : 0];
}

// Advance for one character. A code outside the font, or one the font
// leaves blank (space), advances by spaceW and draws nothing.
static inline int glyphW(const GFont &f, char c) {
  int i = (int)(uint8_t)c - f.first;
  if (i < 0 || i >= f.count) return f.spaceW;
  uint8_t w = f.widths[i];
  return w ? w : f.spaceW;
}

// ---------------------------------------------------------------------
// Text is sized by TARGET PIXEL HEIGHT, not by an integer multiple, so a
// 44 px font can be asked for at 30 px and actually land in 30 rows.
//
// The fonts are one fixed bitmap each, so every other size is a resample.
// The old resampler lit an output pixel if ANY source pixel under it was lit
// and spread each glyph over its own width, which gave two visible faults:
//
//   * round letters (0 3 6 8 9 O C S) overshoot the cap line by a row, flat
//     ones (1 4 7 H E I) do not, and the window included the overshoot, so the
//     two kinds came out one LED row apart in height;
//   * a stem landed on the LED grid at a different fraction in every letter,
//     and "any" rounds a partly covered column up, so the same stem was 3 LEDs
//     wide in one letter and 4 in the next.
//
// What it does now:
//   1. OVERSHOOT FOLD. A glyph whose ink goes at most `os` rows past the cap
//      line (and not further: no descender, no ascender) has those rows folded
//      into the cap row, so round and flat capitals and digits are the same
//      height at every size. The window in sizeFor() leaves the overshoot out.
//   2. EDGES PINNED. The first and last ink column of a glyph are placed on
//      whole LED columns (the ink is scaled to round(ink*px/h) columns), so a
//      left stem and a right stem start on a column boundary and round alike.
//   3. COVERAGE. An output pixel is lit when at least half of its area is ink,
//      measured exactly in integers. When shrinking below half size a pixel
//      on a glyph's own top or bottom row lights on any ink, so thin tips
//      (the point of a V or a 4) survive.
// An exact multiple of the font height is still bit-identical to integer
// scaling, so nothing that already worked changes.
// ---------------------------------------------------------------------

static inline int rnd2(int a, int b) { return (a * 2 + b) / (2 * b); }   // a / b rounded, a >= 0

static GGeom glyphGeom(const GFont &f, char c, const Sz &z) {
  GGeom g = { glyphW(f, c), 0, 0, 0, 0, 0 };
  int adv = rnd2(g.w * z.px, z.h);
  const int i = (int)(uint8_t)c - f.first;
  if (i >= 0 && i < f.count && f.widths[i]) {
    const int w = f.widths[i], bands = (f.height + 7) >> 3;
    const uint8_t *gb = f.bits + f.offs[i];
    const uint8_t lastMask = (f.height & 7) ? (uint8_t)((1u << (f.height & 7)) - 1) : 0xFF;
    int l = -1, r = -1;
    for (int x = 0; x < w; x++) {
      uint8_t any = 0;
      for (int b = 0; b < bands - 1; b++) any |= gb[x * bands + b];
      any |= gb[x * bands + bands - 1] & lastMask;
      if (any) { if (l < 0) l = x; r = x; }
    }
    if (l >= 0) {
      g.w = w; g.l = l; g.inkSrc = r - l + 1;
      g.inkOut = rnd2(g.inkSrc * z.px, z.h); if (g.inkOut < 1) g.inkOut = 1;
      g.Lo = rnd2(l * z.px, z.h);
      if (adv < g.Lo + g.inkOut) adv = g.Lo + g.inkOut;
    }
  }
  g.adv = adv < 1 ? 1 : adv;
  return g;
}
static inline int glyphOutW(const GFont &f, char c, const Sz &z) {
  return glyphGeom(f, c, z).adv;
}
static inline int gapOut(const GFont &f, const Sz &z) {
  int g = (f.gap * z.px) / z.h;
  return g > 0 ? g : 1;
}

// Lowest and highest lit source row of one glyph, merged into *top / *bot.
static void inkRows(const GFont &f, char c, int *top, int *bot) {
  int i = (int)(uint8_t)c - f.first;
  if (i < 0 || i >= f.count) return;
  const int w = f.widths[i];
  if (!w) return;
  const int bands = (f.height + 7) >> 3;
  const uint8_t *g = f.bits + f.offs[i];
  for (int x = 0; x < w; x++)
    for (int y = 0; y < f.height; y++)
      if ((g[x * bands + (y >> 3)] >> (y & 7)) & 1) {
        if (y < *top) *top = y;
        if (y > *bot) *bot = y;
      }
}

// Window for one message: the rows its letters actually light, widened to
// at least the font's capital (or digit) height so that a message such as
// "-" or "." is not blown up to full height. Returns px output rows for it.
// Overshoot: does a glyph whose ink spans rows gt..gb only poke past the cap
// line by at most z.os rows? Then it is a round capital or digit, and the
// overshoot is folded into the cap row (see the comment above glyphGeom).
static inline bool foldTop(const Sz &z, int gt) { return z.capT >= 0 && gt < z.capT && z.capT - gt <= z.os; }
static inline bool foldBot(const Sz &z, int gb) { return z.capB >= 0 && gb > z.capB && gb - z.capB <= z.os; }

static Sz sizeFor(const char *str, int px, const GFont &f) {
  Sz z;
  z.px = px; z.capT = z.capB = -1; z.os = 0;
  int ht = 1 << 20, hb = -1;
  inkRows(f, 'H', &ht, &hb);
  if (hb < 0) inkRows(f, '0', &ht, &hb);
  if (hb >= 0) {
    z.capT = ht; z.capB = hb;
    z.os = ((hb - ht + 1) + 8) >> 4;                 // about 1/16 of the cap height
    if (z.os < 1) z.os = 1;
  }
  int top = 1 << 20, bot = -1;
  for (const char *p = str; *p; p++) {
    int gt = 1 << 20, gb = -1;
    inkRows(f, *p, &gt, &gb);
    if (gb < 0) continue;
    const int et = foldTop(z, gt) ? z.capT : gt;     // the rows it will really light
    const int eb = foldBot(z, gb) ? z.capB : gb;
    if (et < top) top = et;
    if (eb > bot) bot = eb;
  }
  if (hb >= 0) {                                      // never narrower than a capital
    if (ht < top) top = ht;
    if (hb > bot) bot = hb;
  }
  if (bot < 0) { z.h = f.height; z.top = 0; }
  else         { z.h = bot - top + 1; z.top = top; }
  return z;
}
static inline Sz boxSz(const GFont &f, int px) { Sz z = { px, f.height, 0, -1, -1, 0 }; return z; }

static inline bool srcBit(const uint8_t *col, int y) { return (col[y >> 3] >> (y & 7)) & 1; }

// One source pixel as the painter sees it: a round glyph's overshoot rows are
// read as part of its cap row and are empty on their own.
static inline bool srcEff(const uint8_t *col, int height, int y, bool fT, bool fB, const Sz &z) {
  if (fT) {
    if (y < z.capT) return false;
    if (y == z.capT) {
      for (int k = 0; k <= z.os; k++) if (z.capT - k >= 0 && srcBit(col, z.capT - k)) return true;
      return false;
    }
  }
  if (fB) {
    if (y > z.capB) return false;
    if (y == z.capB) {
      for (int k = 0; k <= z.os; k++) if (z.capB + k < height && srcBit(col, z.capB + k)) return true;
      return false;
    }
  }
  return srcBit(col, y);
}

static void sChar(Surf &s, int x, int y, char c, const Sz &z, bool on, const GFont &f) {
  int i = (int)(uint8_t)c - f.first;
  if (i < 0 || i >= f.count) return;
  const int w = f.widths[i];
  if (!w || z.px < 1) return;              // space, or no glyph in this font
  const int bands = (f.height + 7) >> 3;
  const uint8_t *g = f.bits + f.offs[i];
  const GGeom q = glyphGeom(f, c, z);
  if (!q.inkSrc) return;                   // a glyph with no ink at all

  // Does this glyph only overshoot the cap line? Then fold it (see above).
  int gt = 1 << 20, gb = -1;
  inkRows(f, c, &gt, &gb);
  const bool fT = foldTop(z, gt), fB = foldBot(z, gb);
  const int eT = fT ? z.capT : gt, eB = fB ? z.capB : gb;   // its first and last lit row
  const bool shrink = (2 * z.px < z.h);

  // Clip the output rectangle to the surface first. A 176 px glyph on a
  // 32 px wall then costs 32 rows, not 176 with 144 of them thrown away
  // inside sPixel(). Purely a speed guard - sPixel() rejects the same
  // pixels either way, so the picture is unchanged.
  int ox0 = q.Lo, ox1 = q.Lo + q.inkOut;
  if (x + ox0 < 0) ox0 = -x;
  if (x + ox1 > s.W) ox1 = s.W - x;
  int oy0 = y < 0 ? -y : 0, oy1 = z.px;
  if (y + z.px > s.H) oy1 = s.H - y;

  // Units: along x a source column is inkOut wide and an output column is
  // inkSrc wide; along y a source row is px tall and an output row is h tall.
  // Every overlap below is then a whole number and no division is rounded.
  for (int ox = ox0; ox < ox1; ox++) {
    const int xa = q.l * q.inkOut + (ox - q.Lo) * q.inkSrc, xb = xa + q.inkSrc;
    const int cx0 = xa / q.inkOut;
    int cx1 = (xb - 1) / q.inkOut;
    if (cx1 >= q.w) cx1 = q.w - 1;
    for (int oy = oy0; oy < oy1; oy++) {
      const int ya = z.top * z.px + oy * z.h, yb = ya + z.h;
      const int cy0 = ya / z.px, cy1 = (yb - 1) / z.px;
      int cov = 0;
      for (int cx = cx0; cx <= cx1; cx++) {
        int ovx = (xb < (cx + 1) * q.inkOut ? xb : (cx + 1) * q.inkOut) - (xa > cx * q.inkOut ? xa : cx * q.inkOut);
        if (ovx <= 0) continue;
        const uint8_t *col = g + cx * bands;
        for (int cy = cy0; cy <= cy1; cy++) {
          int ovy = (yb < (cy + 1) * z.px ? yb : (cy + 1) * z.px) - (ya > cy * z.px ? ya : cy * z.px);
          if (ovy > 0 && srcEff(col, f.height, cy, fT, fB, z)) cov += ovx * ovy;
        }
      }
      const bool tip = shrink && ((cy0 <= eT && eT <= cy1) || (cy0 <= eB && eB <= cy1));
      if (cov * 2 >= q.inkSrc * z.h || (cov > 0 && tip)) sPixel(s, x + ox, y + oy, on);
    }
  }
}

// Proportional: every glyph has its own width, so this has to walk the
// string rather than multiply. The trailing gap is not counted.
static int textWidth(const char *str, const Sz &z, const GFont &f) {
  const int gp = gapOut(f, z);
  int w = 0;
  for (; *str; str++) w += glyphOutW(f, *str, z) + gp;
  return w ? w - gp : 0;
}

// Characters entirely off the surface are skipped WITHOUT being rasterised.
// Without this, a 190-character message at 4x in a mirrored link mode costs
// about 425,000 sPixel() calls per scroll step, almost all of them rejected
// after the call - which starves server.handleClient() and makes the
// dashboard stop responding.
static void sText(Surf &s, int x, int y, const char *str, const Sz &z, bool on,
                  const GFont &f) {
  const int gp = gapOut(f, z);
  for (; *str; str++) {
    const int gw = glyphOutW(f, *str, z);
    if (x >= s.W) break;            // entirely right, and so is everything after
    if (x + gw > 0) sChar(s, x, y, *str, z, on, f);      // else entirely left
    x += gw + gp;
  }
}

/* ---------- centring on the lit pixels ---------- */
// Where the lit pixels of a message start and end, counted from the start of
// its advance. Spaces and the empty edge of a glyph (its side bearings) do not
// count, so centring these puts the INK in the middle, not the invisible box.
// False when nothing is lit.
static bool inkSpan(const char *str, const Sz &z, const GFont &f, int *first, int *last) {
  const int gp = gapOut(f, z);
  int x = 0, a = -1, b = -1;
  for (; *str; str++) {
    const GGeom q = glyphGeom(f, *str, z);
    if (q.inkSrc) {
      if (a < 0) a = x + q.Lo;
      b = x + q.Lo + q.inkOut;
    }
    x += q.adv + gp;
  }
  if (a < 0) return false;
  *first = a; *last = b;
  return true;
}
