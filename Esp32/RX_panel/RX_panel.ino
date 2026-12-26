/* =====================================================================
   RX_panel.ino   --  RECEIVER, one per cabinet
   Drives two chains of P10 panels on an ESP32 (channels A and B) or three on
   an ESP32-S3 (A, B and C), and takes its text and settings over ESP-NOW from
   the radio board (Radio.ino).

   ONE SKETCH, TWO BOARDS. Pick the board in the Arduino IDE:
     ESP32 Dev Module     2 outputs   wiring in driver_esp32.h   core 2.0.x
     ESP32S3 Dev Module   3 outputs   wiring in driver_s3.h      core 2.0.17 or 3.x
                          (USB CDC On Boot: Enabled)
   Before each flash set CAB_PRESET in cabinet.h: that is who this board is.

   LINK MODES, set from the dashboard:
     Separate      every channel is its own display
     Side by side  one wide display, A left
     Stacked       one tall display, A on top
     Mirror        the others repeat what A shows
   With three outputs, two can be joined and the third left on its own.

   It also works completely on its own: all settings live in flash, so a
   receiver that loses the radio board keeps displaying what it has, and
   serial control still works over USB. The SCORE is not kept in flash (a
   flash write makes the panel flash): after a power cut the radio board
   sends it again within a few seconds.

   Each channel's first panel gets its own ribbon from the board; panels after
   it chain OUT -> IN. Power every panel in PARALLEL from the supply (about 4 A
   per panel at full white). Never chain power through a panel. All grounds
   common, including the board's ground to EVERY ribbon.

   WHICH PANEL IS WHICH
   Press "Identify" on the dashboard. Every panel shows its label (A1, A2 ...
   B1 ... C1 ...). Compare with the numbers drawn on the dashboard and flip the
   path switches for that channel, or tap two panels to swap them.

   FILES  proto.h fonts.h fonts_win.h (copies of Esp32/shared/), cabinet.h, panel.h,
          driver_esp32.h, driver_s3.h - all in this folder
   ===================================================================== */

#include <WiFi.h>
#include <Preferences.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_idf_version.h"
#include "fonts.h"      // glyph tables
#include "proto.h"      // radio protocol, same file in every sketch
#include "panel.h"      // board choice, panel facts, types (all types live there:
                        // the Arduino builder puts prototypes before the first function)
#include "cabinet.h"    // WHO THIS BOARD IS: set CAB_PRESET there
#if NCH == 3
  #include "driver_s3.h"
#else
  #include "driver_esp32.h"
#endif

/* =====================================================================
   1. CONFIGURATION
   ===================================================================== */
// This receiver runs NO access point. The radio board sits on one fixed
// channel (ESPNOW_CHANNEL in proto.h) and never leaves it, so a receiver
// normally finds it at once. If it is not heard, the receiver tries the other
// channels until it is.
#define TX_SILENT_MS   10000     // no radio board for this long: start looking
#define HOP_MS         1300      // listen on each channel (radio board calls every 1000)

// A received packet waiting for loop(). See onRecv().
typedef struct { uint8_t mac[6]; Msg m; } RxItem;

static int  testMode   = 0;         // 0 off, 1 identify, 2 all LEDs on, 3 panel edges
static int  selCh      = 0;         // channel the SERIAL console is editing
static const char nodeName[CAB_NAME_LEN] = CAB_NAME;   // set in cabinet.h, never from the radio

// The bold face of a font, or null when it has none.
static inline const GFont *boldFace(int font) {
  const GFont *b = &GFONTS_BOLD[fontExists(font) ? font : FONT_DEFAULT];
  return b->name ? b : nullptr;
}
// LEDs added to every stroke when bold is on but the font has no bold face.
static inline int boldPx(const Surf &s) {
  if (!s.bold || boldFace(s.font)) return 0;
  return s.msgPx < 24 ? 1 : (s.msgPx + 8) / 16;
}
// Font and bold in the one byte that travels (see FONT in proto.h).
static inline uint8_t fontByte(const Surf &s) { return (uint8_t)(s.font | (s.bold ? FONT_BOLD : 0)); }
static void setFontByte(Surf &s, uint8_t v) {
  v = fontFix(v);
  s.font = v & ~FONT_BOLD;
  s.bold = (v & FONT_BOLD) != 0;
}

// The size record of a surface's current message (see resolvePx).
static inline Sz szOf(const Surf &s) {
  Sz z = s.sz;
  z.sm = boldPx(s);
  return z;
}

// Row offset is a signed byte on the wire; -128 is not used so that it can be negated.
static inline int clampY(long v) { return v < -127 ? -127 : (v > 127 ? 127 : (int)v); }

/* =====================================================================
   4. CHANNEL DRAWING  (a channel's own pixels, grid mapping included)
   ===================================================================== */
// The cable path the four switches describe. Used ONLY to build ord[].
static int pathToModule(const Chan &c, int gx, int gy) {
  int row = c.below ? (c.panelsY - 1 - gy) : gy;
  int col = c.right ? (c.panelsX - 1 - gx) : gx;
  if (c.serp && (row & 1)) col = c.panelsX - 1 - col;
  int pos = row * c.panelsX + col;           // 0 = nearest the ESP32
  return c.rev ? pos : (c.nPanels - 1 - pos);
}

static void buildOrder(Chan &c) {
  for (int gy = 0; gy < c.panelsY; gy++)
    for (int gx = 0; gx < c.panelsX; gx++)
      c.ord[gy * c.panelsX + gx] = (uint8_t)pathToModule(c, gx, gy);
  c.custom = false;
}

// A table that is not a permutation of 0..n-1 would push pixels outside the
// framebuffer and corrupt the heap, so EVERY path that can set one - NVS,
// the web, the serial console, an ESP-NOW packet - checks it first.
static bool orderValid(const uint8_t *o, int n) {
  if (n < 1 || n > MAX_PANELS) return false;
  bool seen[MAX_PANELS];
  for (int i = 0; i < MAX_PANELS; i++) seen[i] = false;
  for (int i = 0; i < n; i++) {
    if (o[i] >= n || seen[o[i]]) return false;
    seen[o[i]] = true;
  }
  return true;
}

static inline int gridToModule(const Chan &c, int gx, int gy) {
  int i = gy * c.panelsX + gx;
  if (i < 0 || i >= c.nPanels) return 0;     // never index past the buffer
  return c.ord[i];
}

// Exchange where two panel NUMBERS sit in the grid. Addressing by the number
// printed on the panel in identify mode is what the dashboard and the serial
// console both do, so there is one primitive rather than two.
static bool swapModules(Chan &c, int a, int b) {
  if (a == b || a < 0 || b < 0 || a >= c.nPanels || b >= c.nPanels) return false;
  int ia = -1, ib = -1;
  for (int i = 0; i < c.nPanels; i++) {
    if (c.ord[i] == a) ia = i;
    if (c.ord[i] == b) ib = i;
  }
  if (ia < 0 || ib < 0) return false;
  uint8_t t = c.ord[ia]; c.ord[ia] = c.ord[ib]; c.ord[ib] = t;
  c.custom = true;
  return true;
}

static inline void chanPixel(Chan &c, int cx, int cy, bool on) {
  uint8_t m = 0x80 >> (cx & 7);
  int i = cy * c.bytesRow + (cx >> 3);
  if (on) c.fbDraw[i] |= m; else c.fbDraw[i] &= ~m;
}

static inline void chanLogPixel(Chan &c, int lx, int ly, bool on) {
  if (!c.fbDraw || lx < 0 || ly < 0 || lx >= c.logW || ly >= c.logH) return;
  int gx = lx / PANEL_W, gy = ly / PANEL_H;
  int ox = lx % PANEL_W, oy = ly % PANEL_H;
  chanPixel(c, gridToModule(c, gx, gy) * PANEL_W + ox, oy, on);
}

static void chanClear(Chan &c, bool on) {
  if (!c.fbDraw) return;                  // channel disabled for lack of memory
  memset(c.fbDraw, on ? 0xFF : 0x00, (size_t)PANEL_H * c.bytesRow);
}

static void chanPresent(Chan &c) {
  // One pointer store, so the scan task always sees a complete frame.
  // There is deliberately NO copy-forward into the new back buffer: every
  // draw path here clears first (drawStatic, stepScroll, drawIdentify), and
  // copying into the buffer an in-flight scan callback may still be reading
  // is exactly the tear that double buffering is supposed to remove.
  if (!c.fbDraw) return;
  uint8_t *t = c.fbShow;
  c.fbShow = c.fbDraw;
  c.fbDraw = t;
}

/* =====================================================================
   5. SURFACES  (what the application draws on)
   =====================================================================
   A surface is one logical picture that lands on one or more channels. It
   lives in the sf[] entry of its first channel (linkSurf in proto.h), so a
   channel that is not joined keeps its own message in every link mode.
   ===================================================================== */
static Surf sf[NCH];
static int  linkMode = 0;        // see LINK MODE in proto.h
static const int GAP_PX = 10;    // smallest gap between two copies of a scrolling message

static inline int  surfIndexFor(int c) { return linkSurf(linkMode, c); }
static inline bool surfUsed(int i)     { return surfIndexFor(i) == i; }

static void stripFree(Surf &s) { free(s.strip); s.strip = nullptr; }

static void relayout() {
  const int dir = linkMode & 3;
  for (int i = 0; i < NCH; i++) {
    if (!surfUsed(i)) { stripFree(sf[i]); continue; }
    Surf &s = sf[i];
    s.nPl = 0; s.W = 0; s.H = 0;
    for (int c = 0; c < NCH; c++) {
      if (surfIndexFor(c) != i) continue;
      int ox = 0, oy = 0;
      if (dir == 1)      { ox = s.W; s.W += ch[c].logW; s.H = max(s.H, ch[c].logH); }
      else if (dir == 2) { oy = s.H; s.H += ch[c].logH; s.W = max(s.W, ch[c].logW); }
      else if (!s.nPl)   { s.W = ch[c].logW; s.H = ch[c].logH; }   // alone, or the one being mirrored
      s.pl[s.nPl++] = Place{ &ch[c], ox, oy };
    }
  }
}

static inline void sPixel(Surf &s, int x, int y, bool on) {
  if (x < 0 || y < 0 || x >= s.W || y >= s.H) return;
  if (s.paint) { s.paint[y * s.stripRow + (x >> 3)] |= 0x80 >> (x & 7); return; }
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
// Fonts. All of them share one storage layout, so there is exactly one
// decoder (see fonts.h for the format).
// ---------------------------------------------------------------------
static inline const GFont &gf(int i) {
  return GFONTS[fontExists(i) ? i : FONT_DEFAULT];
}

// The face a surface is drawn with.
static inline const GFont &sfFace(const Surf &s) {
  const GFont *b = s.bold ? boldFace(s.font) : nullptr;
  return b ? *b : gf(s.font);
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
// The fonts are one fixed bitmap each, so every other size is a resample:
//   1. SHARED LINES. All letters stand on one bottom line, and small letters,
//      tall letters and tails each share one line too. A glyph that misses its line
//      by at most `os` rows (round letters are drawn a row taller than flat ones)
//      is moved onto it, and every line is placed on a whole LED row, so no letter
//      sits one LED higher or lower than its neighbours. See topLine(), botLine()
//      and cutsFor(). The window in sizeFor() leaves the overshoot out.
//   2. EDGES PINNED. The first and last ink column of a glyph are placed on
//      whole LED columns (the ink is scaled to round(ink*px/h) columns), so a
//      left stem and a right stem start on a column boundary and round alike.
//   3. COVERAGE. An output pixel is lit when at least half of its area is ink,
//      measured exactly in integers. When shrinking below half size a pixel
//      on a glyph's own top or bottom row lights on any ink, so thin tips
//      (the point of a V or a 4) survive.
// An exact multiple of the font height is still bit-identical to integer
// scaling.
//
// BOLD draws the font's own bold face. A font that has none is thickened: every
// lit run in a row grows z.sm LEDs to the right, but always leaves one dark LED
// before the next stroke, so the holes in 8, B and e do not fill up.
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
      adv += z.sm;                         // room for the thicker last stroke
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

// The lines a character stands between, as source rows (-1 = it keeps its own).
static inline bool isTail(char c) { return c == 'g' || c == 'j' || c == 'p' || c == 'q' || c == 'y'; }
static inline bool isLow(char c)  { return c >= 'a' && c <= 'z'; }
static inline bool isAlnum(char c) { return isLow(c) || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static int topLine(char c, const Sz &z) {
  if (!isLow(c)) return z.capT;
  switch (c) {
    case 'b': case 'd': case 'f': case 'h': case 'k': case 'l': return z.ascT;
    case 'i': case 'j': case 't': return -1;
    default: return z.xT;
  }
}
static inline int botLine(char c, const Sz &z) { return isTail(c) ? z.tailB : z.capB; }

// The row a glyph's first (gt) or last (gb) ink row is moved to. Letters and
// digits are moved both ways, signs only inwards.
static int snapTop(const Sz &z, char c, int gt) {
  const int line = topLine(c, z);
  if (line < 0) return gt;
  if (gt < line) return line - gt <= z.os ? line : gt;
  return isAlnum(c) && gt - line <= z.os ? line : gt;
}
static int snapBot(const Sz &z, char c, int gb) {
  const int line = botLine(c, z);
  if (line < 0) return gb;
  if (gb > line) return gb - line <= z.os ? line : gb;
  return isAlnum(c) && line - gb <= z.os ? line : gb;
}

// Window for one message: the rows its letters actually light, widened to
// at least the font's capital (or digit) height so that a message such as
// "-" or "." is not blown up to full height. Returns px output rows for it.
static Sz sizeFor(const char *str, int px, const GFont &f) {
  Sz z = { px, f.height, 0, -1, -1, 0, 0, -1, -1, -1 };
  int ht = 1 << 20, hb = -1;
  inkRows(f, 'H', &ht, &hb);
  if (hb < 0) inkRows(f, '0', &ht, &hb);
  if (hb >= 0) {
    z.capT = ht; z.capB = hb;
    z.os = ((hb - ht + 1) + 8) >> 4;                 // about 1/16 of the cap height
    if (z.os < 1) z.os = 1;
    int t = 1 << 20, b = -1;
    inkRows(f, 'x', &t, &b); if (b >= 0) z.xT = t;
    t = 1 << 20; b = -1;
    inkRows(f, 'h', &t, &b); if (b >= 0) z.ascT = abs(t - ht) <= z.os ? ht : t;
    t = 1 << 20; b = -1;
    inkRows(f, 'p', &t, &b); if (b >= 0) z.tailB = b;
  }
  int top = 1 << 20, bot = -1;
  for (const char *p = str; *p; p++) {
    int gt = 1 << 20, gb = -1;
    inkRows(f, *p, &gt, &gb);
    if (gb < 0) continue;
    const int et = snapTop(z, *p, gt), eb = snapBot(z, *p, gb);   // the rows it will really light
    if (et < top) top = et;
    if (eb > bot) bot = eb;
  }
  if (hb >= 0) {                                      // never narrower than a capital
    if (ht < top) top = ht;
    if (hb > bot) bot = hb;
  }
  if (bot >= 0) { z.h = bot - top + 1; z.top = top; }
  return z;
}

// Cuts a glyph at its lines and puts each cut on a whole LED row. Between two
// cuts it is scaled evenly. A line too close to the last one is left out.
static void addCut(Cuts &k, const Sz &z, int s) {
  const int o = rnd2((s - z.top) * z.px, z.h);
  if (s > k.s[k.n - 1] && s < z.top + z.h && o > k.o[k.n - 1] && o < z.px) { k.s[k.n] = s; k.o[k.n] = o; k.n++; }
}
static Cuts cutsFor(char c, const Sz &z) {
  Cuts k = { 1, { z.top }, { 0 } };
  if (z.capT >= 0) {
    const int t = topLine(c, z);
    if (t >= 0) addCut(k, z, t);
    if (z.xT >= 0 && isLow(c) && t != z.xT) addCut(k, z, z.xT);
    addCut(k, z, z.capB + 1);
    if (isTail(c) && z.tailB >= 0) addCut(k, z, z.tailB + 1);
  }
  k.s[k.n] = z.top + z.h; k.o[k.n] = z.px;            // the end, not counted in n
  return k;
}
static inline Sz boxSz(const GFont &f, int px) { Sz z = { px, f.height, 0, -1, -1, 0, 0, -1, -1, -1 }; return z; }

static inline bool srcBit(const uint8_t *col, int y) { return (col[y >> 3] >> (y & 7)) & 1; }

// One source pixel as the painter sees it, with the glyph's first and last ink row
// (gt, gb) moved to eT and eB: extra rows are folded in, a missing row is repeated.
static inline bool srcEff(const uint8_t *col, int y, int gt, int gb, int eT, int eB) {
  if (y < eT || y > eB) return false;
  if (y == eT && gt < eT) { for (int k = gt; k <= eT; k++) if (srcBit(col, k)) return true; return false; }
  if (y == eB && gb > eB) { for (int k = eB; k <= gb; k++) if (srcBit(col, k)) return true; return false; }
  return srcBit(col, y < gt ? gt : y > gb ? gb : y);
}

// HAIRLINES. The 46-row fonts have strokes 1 to 3 rows thick. Drawn small, such a
// stroke can fall across two LED rows, cover under half of each, and vanish: an e
// turns into a c and a 4 into a 1. So below full size the whole glyph is measured
// first, and where a thin stroke lit nothing its best-covered LED is lit.
#define HAIR_ROWS 64
#define HAIR_COLS 80
#define HAIR_MIN  40                                  // 100 = the half LED that normally lights
static uint8_t cv[HAIR_COLS][HAIR_ROWS];              // coverage; 100 or more is lit
static inline bool thin(int p, int a, int b) {        // p between its two neighbours a and b
  return a < 100 && b < 100 && p > a && p >= b && p + a + b >= HAIR_MIN;
}
static bool hairline(int x, int y, int w, int h) {
  const int p = cv[x][y];
  return p >= 100
      || thin(p, y > 0 ? cv[x][y - 1] : 0, y < h - 1 ? cv[x][y + 1] : 0)
      || thin(p, x > 0 ? cv[x - 1][y] : 0, x < w - 1 ? cv[x + 1][y] : 0);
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

  int gt = 1 << 20, gb = -1;
  inkRows(f, c, &gt, &gb);
  const int eT = snapTop(z, c, gt), eB = snapBot(z, c, gb);   // its first and last row, on the shared lines
  const Cuts k = cutsFor(c, z);
  // Any ink lights a glyph's first or last LED row when shrinking a lot, or when it
  // is a point narrower than two LEDs (the flag of a 1, the foot of a V).
  auto point = [&](int row) {
    int n = 0;
    for (int cx = q.l; cx < q.l + q.inkSrc; cx++) if (srcEff(g + cx * bands, row, gt, gb, eT, eB)) n++;
    return n * q.inkOut < 2 * q.inkSrc;
  };
  const bool ptT = point(eT), ptB = point(eB), shrink = 2 * z.px < z.h;

  // Clip the output rectangle to the surface first. A 176 px glyph on a
  // 32 px wall then costs 32 rows, not 176 with 144 of them thrown away
  // inside sPixel(). Purely a speed guard - sPixel() rejects the same
  // pixels either way, so the picture is unchanged.
  int ox0 = q.Lo, ox1 = q.Lo + q.inkOut;
  if (x + ox0 < 0) ox0 = max(ox0, -x - z.sm);          // its thickening may still show
  if (x + ox1 > s.W) ox1 = min(ox1, s.W - x + (z.sm ? 1 : 0));
  int oy0 = y < 0 ? -y : 0, oy1 = z.px;
  if (y + z.px > s.H) oy1 = s.H - y;

  const bool hair = f.hair && z.px <= HAIR_ROWS && z.px < z.h && q.inkOut <= HAIR_COLS;
  const int vx0 = ox0, vx1 = ox1, vy0 = oy0, vy1 = oy1;
  if (hair) { ox0 = q.Lo; ox1 = q.Lo + q.inkOut; oy0 = 0; oy1 = z.px; }   // it looks at neighbours

  // Lights one LED, and its thickening. Called right to left along a row, so
  // room[] holds the dark LEDs before the next stroke.
  uint8_t room[256];
  if (z.sm) memset(room, 255, sizeof(room));
  auto put = [&](int ox, int oy, bool lit) {
    if (lit) sPixel(s, x + ox, y + oy, on);
    if (!z.sm) return;
    if (!lit) { if (room[oy] < 255) room[oy]++; return; }
    for (int k = 1; k <= z.sm && k < room[oy]; k++) sPixel(s, x + ox + k, y + oy, on);
    room[oy] = 0;
  };

  // Units: along x a source column is inkOut wide and an output column is
  // inkSrc wide; along y, between two cuts len source rows make n LED
  // rows, so a source row is n tall and an output row is len tall.
  // Every overlap below is then a whole number and no division is rounded.
  for (int ox = ox1 - 1; ox >= ox0; ox--) {
    const int xa = q.l * q.inkOut + (ox - q.Lo) * q.inkSrc, xb = xa + q.inkSrc;
    const int cx0 = xa / q.inkOut;
    int cx1 = (xb - 1) / q.inkOut;
    if (cx1 >= q.w) cx1 = q.w - 1;
    for (int oy = oy0, j = 0; oy < oy1; oy++) {
      while (oy >= k.o[j + 1]) j++;
      const int n = k.o[j + 1] - k.o[j], len = k.s[j + 1] - k.s[j];
      const int need = q.inkSrc * len;     // the area of one LED
      const int ya = k.s[j] * n + (oy - k.o[j]) * len, yb = ya + len;
      const int cy0 = ya / n, cy1 = (yb - 1) / n;
      const bool first = cy0 <= eT && eT <= cy1 && ya <= eT * n, last = cy0 <= eB && eB <= cy1 && yb >= (eB + 1) * n;
      int cov = 0, edge = 0;               // edge: ink of its first and last row
      for (int cx = cx0; cx <= cx1; cx++) {
        int ovx = (xb < (cx + 1) * q.inkOut ? xb : (cx + 1) * q.inkOut) - (xa > cx * q.inkOut ? xa : cx * q.inkOut);
        if (ovx <= 0) continue;
        const uint8_t *col = g + cx * bands;
        for (int cy = cy0; cy <= cy1; cy++) {
          int ovy = (yb < (cy + 1) * n ? yb : (cy + 1) * n) - (ya > cy * n ? ya : cy * n);
          if (ovy > 0 && srcEff(col, cy, gt, gb, eT, eB)) {
            cov += ovx * ovy;
            if ((first && cy == eT) || (last && cy == eB)) edge += ovx;
          }
        }
      }
      const bool tip = (ptT && first) || (ptB && last) || (shrink && ((cy0 <= eT && eT <= cy1) || (cy0 <= eB && eB <= cy1)));
      // The edge keeps a thin serif and a thick one ending on the same LED row.
      const bool lit = cov * 2 >= need || (cov > 0 && tip) || edge * 2 >= q.inkSrc;
      if (hair) cv[ox - q.Lo][oy] = lit ? 100 : (uint8_t)(cov * 200 / need);
      else      put(ox, oy, lit);
    }
  }
  if (hair)
    for (int ox = vx1 - 1; ox >= vx0; ox--)
      for (int oy = vy0; oy < vy1; oy++) put(ox, oy, hairline(ox - q.Lo, oy, q.inkOut, z.px));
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
// after the call.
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

/* =====================================================================
   7. (RE)CONFIGURING A CHANNEL'S GRID
   ===================================================================== */
static bool setGrid(Chan &c, int px, int py) {
  px = constrain(px, 1, MAX_PANELS);
  py = constrain(py, 1, MAX_PANELS);
  if (px * py > MAX_PANELS) return false;

  drvPause(c);                // returns once no scan is using the buffers

  c.panelsX = px; c.panelsY = py;
  c.nPanels = px * py;
  c.bytesRow   = (PANEL_W * c.nPanels) / 8;
  c.bytesPhase = c.bytesRow * ROWS_PER_PHASE;
  c.logW = PANEL_W * px;
  c.logH = PANEL_H * py;
  buildOrder(c);              // a resize invalidates any hand-edited order

  free(c.bufA); free(c.bufB); free(c.txbuf);
  size_t fbBytes = (size_t)PANEL_H * c.bytesRow;
  c.bufA  = (uint8_t *)calloc(1, fbBytes);
  c.bufB  = (uint8_t *)calloc(1, fbBytes);
  c.txbuf = (uint8_t *)calloc(1, c.bytesPhase);
  if (!c.bufA || !c.bufB || !c.txbuf) {
    Serial.println(F("!! out of memory, trying 1 panel"));
    free(c.bufA); free(c.bufB); free(c.txbuf);
    c.panelsX = c.panelsY = c.nPanels = 1;
    buildOrder(c);
    c.bytesRow = PANEL_W / 8;
    c.bytesPhase = c.bytesRow * ROWS_PER_PHASE;
    c.logW = PANEL_W; c.logH = PANEL_H;
    fbBytes = (size_t)PANEL_H * c.bytesRow;
    c.bufA  = (uint8_t *)calloc(1, fbBytes);
    c.bufB  = (uint8_t *)calloc(1, fbBytes);
    c.txbuf = (uint8_t *)calloc(1, c.bytesPhase);
  }
  // The fallback can fail too. Re-enabling the scan with a null buffer
  // dereferences it inside the timer task and panics the board, so leave
  // the channel dark and stopped instead.
  if (!c.bufA || !c.bufB || !c.txbuf) {
    free(c.bufA); free(c.bufB); free(c.txbuf);
    c.bufA = c.bufB = c.txbuf = nullptr;
    c.fbShow = c.fbDraw = nullptr;
    drvDark(c);
    Serial.printf("!! channel %c disabled: no memory for framebuffers\n",
                  'A' + (int)(&c - ch));
    return false;
  }
  c.fbShow = c.bufA; c.fbDraw = c.bufB;

  drvResume(c);

  int chIdx = (int)(&c - ch);
  Serial.printf("[grid %c] %d x %d panels = %d x %d px, %d bytes/phase, %lu Hz frame\n",
                'A' + chIdx, c.panelsX, c.panelsY, c.logW, c.logH, c.bytesPhase,
                (unsigned long)(1000000UL / (rowPeriodUs(chIdx) * PHASES)));
  return true;
}

/* =====================================================================
   8. DRAWING THE MESSAGE
   ===================================================================== */
// Painting letters is the dearest job here and a scrolling message needs it at
// every step. So it is painted once, into a strip, and each step copies the part
// that shows. Too long, or too little memory left: it is painted every time.
#define STRIP_MAX   24576        // bytes, for one message
#define HEAP_SPARE  40000        // always left free

static void stripBuild(Surf &s) {
  stripFree(s);
  s.stripOld = false;
  const Sz z = szOf(s);
  const GFont &f = sfFace(s);
  const int w = textWidth(s.msg, z, f), row = (w + 7) / 8;
  const size_t need = (size_t)row * s.msgPx;
  if (!need || need > STRIP_MAX || ESP.getFreeHeap() < need + HEAP_SPARE) return;
  uint8_t *bits = (uint8_t *)calloc(1, need);
  if (!bits) return;
  Surf t = {};                              // only W, H, paint and stripRow are read
  t.W = w; t.H = s.msgPx; t.paint = bits; t.stripRow = row;
  sText(t, 0, 0, s.msg, z, true, f);
  s.strip = bits; s.stripRow = row; s.stripW = w;
}

// Copies the visible part of the strip, its left edge at column x0.
static void stripDraw(Surf &s, int x0, int y0) {
  const int first = x0 < 0 ? -x0 / 8 : 0, last = min(s.stripRow, (s.W - x0 + 7) / 8);
  for (int r = max(0, -y0); r < s.msgPx && y0 + r < s.H; r++) {
    const uint8_t *row = s.strip + r * s.stripRow;
    for (int b = first; b < last; b++)
      for (uint8_t v = row[b], k = 0; v; v <<= 1, k++)
        if (v & 0x80) sPixel(s, x0 + b * 8 + k, y0 + r, true);
  }
}

// Columns until a scrolling message repeats: at least the display width, so the
// second copy always enters from the edge and never pops up in the middle.
static int scrollPeriod(const Surf &s) {
  const int w = (s.strip ? s.stripW : textWidth(s.msg, szOf(s), sfFace(s))) + GAP_PX;
  return w > s.W ? w : s.W;
}

// Draws the scrolling picture at the current position without moving it, so a
// change of row offset shows at once and the text does not jump back to the start.
static void drawScrollFrame(Surf &s) {
  if (s.stripOld) stripBuild(s);
  const int y = (s.H - s.msgPx) / 2 + s.yOff, x2 = s.scrollX + scrollPeriod(s);
  sClear(s, false);
  if (s.strip) {
    stripDraw(s, s.scrollX, y);
    stripDraw(s, x2, y);
  } else {
    const GFont &f = sfFace(s);
    const Sz z = szOf(s);
    sText(s, s.scrollX, y, s.msg, z, true, f);
    sText(s, x2, y, s.msg, z, true, f);
  }
  sPresent(s);
}

static void stepScroll(Surf &s) {
  drawScrollFrame(s);
  if (--s.scrollX <= -scrollPeriod(s)) s.scrollX = 0;
}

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
      b = x + q.Lo + q.inkOut + z.sm;
    }
    x += q.adv + gp;
  }
  if (a < 0) return false;
  *first = a; *last = b;
  return true;
}

static void drawStatic(Surf &s) {
  sClear(s, false);
  const GFont &f = sfFace(s);
  const Sz z = szOf(s);
  // Centre the lit pixels, not the advance box: a "1" or a ">" has empty
  // space on one side and would otherwise sit visibly off centre.
  int a = 0, b = 0, x;
  if (inkSpan(s.msg, z, f, &a, &b)) x = (s.W - (b - a)) / 2 - a;
  else                              x = (s.W - textWidth(s.msg, z, f)) / 2;
  sText(s, x, (s.H - s.msgPx) / 2 + s.yOff, s.msg, z, true, f);
  sPresent(s);
}

// A label on every panel of every channel: A1, A2 ... B1, B2 ...
static void drawIdentify() {
  for (int ci = 0; ci < NCH; ci++) {
    Chan &c = ch[ci];
    if (!c.fbDraw) continue;              // channel disabled, nothing to draw on
    Surf t = {};                          // only nPl/pl/W/H are read
    t.nPl = 1;
    t.pl[0] = Place{ &c, 0, 0 };
    t.W = c.logW; t.H = c.logH;
    chanClear(c, false);
    for (int gy = 0; gy < c.panelsY; gy++)
      for (int gx = 0; gx < c.panelsX; gx++) {
        char lab[12];
        snprintf(lab, sizeof(lab), "%c%d", 'A' + ci, gridToModule(c, gx, gy) + 1);
        const GFont &f0 = LABEL_FONT;      // small enough for one panel, whatever font is chosen
        int hpx = (PANEL_H >= 16 && textWidth(lab, boxSz(f0, f0.height * 2), f0) <= PANEL_W - 2)
                  ? f0.height * 2 : f0.height;
        const Sz lz = boxSz(f0, hpx);
        int w = textWidth(lab, lz, f0);
        sText(t, gx * PANEL_W + (PANEL_W - w) / 2,
              gy * PANEL_H + (PANEL_H - hpx) / 2, lab, lz, true, f0);
        sFillRect(t, gx * PANEL_W + 2, gy * PANEL_H + PANEL_H - 2,
                  PANEL_W - 4, 1, true);   // underline marks the panel edge
      }
    chanPresent(c);
  }
}

// Test patterns: 2 = every LED on (dead LEDs, power supply), 3 = a one-LED
// frame round every panel (chain, panel count, a panel in the wrong place).
static void drawPattern(int mode) {
  for (int ci = 0; ci < NCH; ci++) {
    Chan &c = ch[ci];
    if (!c.fbDraw) continue;
    chanClear(c, mode == 2);
    if (mode == 3)
      for (int y = 0; y < c.logH; y++)
        for (int x = 0; x < c.logW; x++) {
          const int px = x % PANEL_W, py = y % PANEL_H;
          if (px == 0 || px == PANEL_W - 1 || py == 0 || py == PANEL_H - 1) chanLogPixel(c, x, y, true);
        }
    chanPresent(c);
  }
}

// Work out the size of the message on this surface. sizePx 0 means fit: the
// lit text fills the surface leaving exactly one dark row at the top and
// one at the bottom. Anything else is the height of the lit text in pixels.
static void resolvePx(Surf &s, const GFont &f) {
  if (s.sizePx <= 0) {
    s.msgPx = s.H - 2;
    if (s.msgPx < 1) s.msgPx = s.H > 0 ? s.H : 1;
  } else {
    s.msgPx = s.sizePx;
  }
  if (s.msgPx < 1)   s.msgPx = 1;
  if (s.msgPx > 255) s.msgPx = 255;
  s.sz = sizeFor(s.msg, s.msgPx, f);
  s.stripOld = true;
}

static void applySurf(Surf &s) {
  const GFont &f = sfFace(s);
  resolvePx(s, f);
  const Sz z = szOf(s);
  int w = textWidth(s.msg, z, f);
  if (s.modeSel == 0) s.scrolling = (w > s.W);
  else                s.scrolling = (s.modeSel == 2);

  s.scrollX = 0; s.lastScroll = 0;
  if (s.scrolling) stepScroll(s);
  else             { stripFree(s); drawStatic(s); }
}

// Recompute a surface's scale and scroll decision without drawing it, so
// the reported state stays truthful while a test pattern owns the panels.
static void resolveSurf(Surf &s) {
  const GFont &f = sfFace(s);
  resolvePx(s, f);
  const Sz z = szOf(s);
  int w = textWidth(s.msg, z, f);
  s.scrolling = (s.modeSel == 0) ? (w > s.W) : (s.modeSel == 2);
}

static void applyAll() {
  if (testMode) {
    // Keep scale/scrolling in step with any grid or link change made while a
    // pattern is on, otherwise the first frame after leaving it is drawn at
    // the old geometry's scale.
    for (int i = 0; i < NCH; i++) if (surfUsed(i)) resolveSurf(sf[i]);
    if (testMode == 1) drawIdentify(); else drawPattern(testMode);
    return;
  }
  for (int i = 0; i < NCH; i++) if (surfUsed(i)) applySurf(sf[i]);
}

/* =====================================================================
   9. SAVED SETTINGS
   ===================================================================== */
static Preferences prefs;

// Reads "<key><channel>"; channel A falls back to the old single-channel key
// so settings saved by P4 carry over.
static int geti(const char *k, int i, int def) {
  char n[16];
  snprintf(n, sizeof(n), "%s%d", k, i);
  if (prefs.isKey(n)) return prefs.getInt(n, def);
  if (i == 0 && prefs.isKey(k)) return prefs.getInt(k, def);
  return def;
}

// setGrid() rebuilds the order from the switches, and setup() calls it AFTER
// settingsLoad(), so a saved hand-edited order is staged here and applied
// once the geometry is final. It is only restored if it is still a valid
// permutation for the grid that actually came up.
static uint8_t savedOrd[NCH][MAX_PANELS];
static bool    savedCustom[NCH];

static void applySavedOrder(int i) {
  Chan &c = ch[i];
  if (!savedCustom[i]) return;
  if (!orderValid(savedOrd[i], c.nPanels)) {
    Serial.printf("[order %c] saved order does not fit %d panels, using the cable path\n",
                  'A' + i, c.nPanels);
    return;
  }
  memcpy(c.ord, savedOrd[i], c.nPanels);
  c.custom = true;
}

static void settingsLoad() {
  prefs.begin("p10", true);
  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i]; Surf &s = sf[i];
    char n[16];
    // The message is NOT loaded: it comes from the radio board a moment after
    // power-up, and an old saved score would only ever be wrong.

    int gx = geti("px", i, CAB_FIRST_PX(i)), gy = geti("py", i, CAB_FIRST_PY(i));   // read once:
    c.panelsX    = constrain(gx, 1, MAX_PANELS);        // constrain() is a
    c.panelsY    = constrain(gy, 1, MAX_PANELS);        // macro, 3 evaluations
    if (c.panelsX * c.panelsY > MAX_PANELS) c.panelsX = c.panelsY = 1;
    s.sizePx     = constrain(geti("spx", i, 0), 0, 255);
    s.yOff       = clampY(geti("yo", i, 0));
    setFontByte(s, (uint8_t)((geti("fn4", i, FONT_DEFAULT) & 0x7F) | (geti("bold", i, 0) ? FONT_BOLD : 0)));
    s.modeSel    = geti("mode", i, 0);
    int sp = geti("speed", i, 40), br = geti("bright", i, 100);
    s.scrollMs   = constrain(sp, 10, 500);
    c.brightness = constrain(br, 1, 100);
    c.serp       = geti("serp", i, 1);
    c.right      = geti("right", i, 0);
    c.below      = geti("below", i, 0);
    c.rev        = geti("rev", i, 0);

    snprintf(n, sizeof(n), "ord%d", i);
    savedCustom[i] = false;
    if (prefs.isKey(n)) {
      size_t got = prefs.getBytes(n, savedOrd[i], MAX_PANELS);
      savedCustom[i] = (got > 0);
    }
  }
  spiMHz   = geti("spi", 0, 4);             // setSpeed() checks it
  linkMode = prefs.getInt("link", CAB_FIRST_LINK);
  if (!linkValid(linkMode, NCH)) linkMode = CAB_FIRST_LINK;
  outSel   = prefs.getInt("flip", 0);
  if (outSel < 0 || outSel >= outMapCount(NCH)) outSel = 0;
  prefs.end();
  // Joined channels are always driven at one brightness, but they are stored
  // separately. Without this a board saved in Separate mode with A at 100% and
  // B at 20%, then switched to joined and saved, comes back as a visibly
  // two-tone wall until someone touches the slider.
  for (int i = 0; i < NCH; i++) ch[i].brightness = ch[surfIndexFor(i)].brightness;
}

static void settingsSave() {
  prefs.begin("p10", false);
  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i]; Surf &s = sf[i];
    char n[16];
    #define PUT_I(key, val) do { snprintf(n, sizeof(n), "%s%d", key, i); prefs.putInt(n, (val)); } while (0)
    snprintf(n, sizeof(n), "msg%d", i);
    if (prefs.isKey(n)) prefs.remove(n);     // older firmware stored the score here
    PUT_I("px", c.panelsX);  PUT_I("py", c.panelsY);
    PUT_I("spx", s.sizePx);    PUT_I("mode", s.modeSel); PUT_I("fn4", s.font); PUT_I("yo", s.yOff);
    PUT_I("bold", s.bold ? 1 : 0);
    PUT_I("speed", s.scrollMs); PUT_I("bright", c.brightness);
    PUT_I("serp", c.serp);   PUT_I("right", c.right);
    PUT_I("below", c.below); PUT_I("rev", c.rev);
    #undef PUT_I
    snprintf(n, sizeof(n), "ord%d", i);
    if (c.custom) prefs.putBytes(n, c.ord, c.nPanels);
    else          prefs.remove(n);
  }
  prefs.putInt("spi0", spiMHz);
  prefs.putInt("link", linkMode);
  prefs.putInt("flip", outSel);
  prefs.end();
  Serial.println(F("[saved to flash]"));
}

/* =====================================================================
   10. ESP-NOW LINK
   =====================================================================
   One transmitter, many receivers, each addressed individually, and each
   receiver driving two or three channels of panels.

   Discovery is automatic: a receiver announces itself every few seconds
   and whenever asked, so the transmitter builds its device list on its
   own. You never type a MAC address.

   The transmitter sends ONE PACKET PER CHANNEL, each carrying that
   channel's complete state plus the node-level settings. Whole state,
   never an incremental change: a dropped packet then costs one late
   update instead of leaving a cabinet permanently out of step, and a
   receiver that reboots is repaired by the next push.

   BOTH ENDS MUST BE ON THE SAME WIFI CHANNEL (ESPNOW_CHANNEL). This is
   the number one ESP-NOW failure and it is completely silent.
   ===================================================================== */
static uint8_t  txMac[6]      = {0,0,0,0,0,0};
static QueueHandle_t rxQueue  = nullptr;
static uint8_t  radioCh       = ESPNOW_CHANNEL;
static uint32_t lastTxHeard   = 0;
static uint32_t lastHop       = 0;
static bool     haveTx        = false;
static uint32_t lastAnnounce  = 0;
static uint32_t saveDue       = 0;
static const uint8_t BCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

static void ensurePeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;                           // 0 = whatever the radio is on now
  p.encrypt = false;
  p.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&p);
}

static void fillMsg(Msg &m, uint8_t type, int ci) {
  memset(&m, 0, sizeof(m));
  m.magic = PROTO_MAGIC; m.type = type; m.ver = PROTO_VER;
  m.ch = ci;
  m.flags = NCH;                           // how many outputs this board has
  strncpy(m.name, nodeName, sizeof(m.name) - 1);
  strncpy(m.id, CAB_ID, sizeof(m.id) - 1);
  m.field = (ci == 0) ? CAB_FIELD : (ci == 1) ? CAB_FIELD_B : CAB_FIELD_C;
  m.flip = outSel;
  m.linkMode = linkMode;
  m.spiMHz   = spiMHz;
  m.ident    = testMode;
  Chan &c = ch[ci];
  Surf &s = sf[surfIndexFor(ci)];
  m.px = c.panelsX; m.py = c.panelsY;
  m.serp = c.serp; m.right = c.right; m.below = c.below; m.rev = c.rev;
  m.bright = c.brightness;
  m.custom = c.custom;
  memcpy(m.ord, c.ord, c.nPanels);         // only these bytes are ever compared
  m.sizePx = (uint8_t)s.sizePx; m.modeSel = s.modeSel; m.speed = s.scrollMs;
  m.font = fontByte(s); m.yOff = (int8_t)s.yOff;
  m.uptime = millis() / 1000;
  strncpy(m.text, s.msg, sizeof(m.text) - 1);
}

static void sendTo(const uint8_t *mac, uint8_t type, int ci) {
  Msg m; fillMsg(m, type, ci);
  ensurePeer(mac);
  esp_err_t e = esp_now_send(mac, (const uint8_t *)&m, sizeof(m));
  if (e != ESP_OK) Serial.printf("[now] send failed 0x%X\n", e);
}

// True when the pushed state already matches what this channel is doing.
// The transmitter re-pushes periodically so a rebooted receiver repairs
// itself; without this check every re-push would call applyAll() and jerk
// a scrolling message back to its start a few times a minute.
static bool sameSettings(const Msg &m) {
  if (m.ch >= NCH) return false;
  Chan &c = ch[m.ch];
  Surf &s = sf[surfIndexFor(m.ch)];
  return m.linkMode == linkMode && m.spiMHz == spiMHz
      && m.ident == testMode
      && m.flip == outSel
      && m.px == c.panelsX && m.py == c.panelsY
      && (bool)m.serp == c.serp && (bool)m.right == c.right
      && (bool)m.below == c.below && (bool)m.rev == c.rev
      && m.bright == (uint8_t)c.brightness
      && (bool)m.custom == c.custom
      && memcmp(m.ord, c.ord, c.nPanels) == 0
      && m.sizePx == s.sizePx && m.modeSel == s.modeSel
      && m.font == fontByte(s) && m.yOff == s.yOff
      && (int)m.speed == s.scrollMs;
}
static bool sameAsCurrent(const Msg &m) {
  return sameSettings(m)
      && strncmp(sf[surfIndexFor(m.ch)].msg, m.text, sizeof(m.text) - 1) == 0;
}

static void applyState(const Msg &m) {
  if (m.ch >= NCH) return;
  // Addressed by MAC but owned by ID: a state for another cabinet is not ours.
  if (m.id[0] && strncmp(m.id, CAB_ID, sizeof(m.id) - 1) != 0) return;
  if (sameAsCurrent(m)) return;           // nothing to do, do not disturb
  const bool settingsChanged = !sameSettings(m);

  Chan &c = ch[m.ch];

  // Node-level first: linkMode decides which surface this channel feeds,
  // so it must be settled before the surface fields are written.
  bool linkChanged = (m.linkMode != linkMode);
  if (linkValid(m.linkMode, NCH)) linkMode = m.linkMode; else linkChanged = false;

  if (constrain((int)m.spiMHz, 1, 20) != spiMHz) setSpeed(m.spiMHz);
  testMode = min((int)m.ident, TEST_MAX);
  if (m.flip != outSel) applyOutMap(m.flip);

  // Per channel
  bool gridChanged = (m.px != c.panelsX || m.py != c.panelsY);
  c.serp = m.serp; c.right = m.right; c.below = m.below; c.rev = m.rev;
  setBrightness(c, m.bright);
  if (gridChanged) setGrid(c, m.px, m.py);

  // Panel order last, because setGrid() rebuilds it from the switches and
  // the transmitter's table wins. A table that is not a permutation of
  // 0..nPanels-1 - a stale length after a grid change, or a corrupt packet -
  // would push pixels outside the framebuffer, so it is checked rather than
  // trusted and the cable path is used if the check fails.
  if (m.custom && orderValid(m.ord, c.nPanels)) {
    memcpy(c.ord, m.ord, c.nPanels);
    c.custom = true;
  } else {
    buildOrder(c);
  }

  if (gridChanged || linkChanged) relayout();

  // Per surface, resolved AFTER linkMode and the grid are settled
  Surf &s = sf[surfIndexFor(m.ch)];
  // Only the row offset changed on a scrolling surface: move it in place
  // instead of restarting the scroll from the left edge.
  const bool moveOnly = !gridChanged && !linkChanged && !testMode && s.scrolling
      && strncmp(s.msg, m.text, sizeof(m.text) - 1) == 0
      && m.sizePx == s.sizePx && m.modeSel == s.modeSel && m.font == fontByte(s)
      && (int)m.speed == s.scrollMs;
  strncpy(s.msg, m.text, sizeof(s.msg) - 1); s.msg[sizeof(s.msg) - 1] = 0;
  s.sizePx = m.sizePx;
  s.yOff   = clampY(m.yOff);
  s.modeSel  = constrain((int)m.modeSel, 0, 2);
  setFontByte(s, m.font);
  s.scrollMs = constrain((int)m.speed, 10, 500);

  if (moveOnly) drawScrollFrame(s); else applyAll();
  // A flash write stops the CPU's instruction cache for milliseconds and the
  // panels show it as a flash. The score changes every ball but is not saved
  // (the radio board re-sends it), so only a real SETTING change is written.
  if (settingsChanged) saveDue = millis() + 30000;   // debounced flash write
}

// Runs in the WiFi task, so it only queues. Drawing or resizing the grid
// here would race with loop(), which scrolls on the same framebuffers.
#if ESP_IDF_VERSION_MAJOR >= 5
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  const uint8_t *mac = info->src_addr;
#else
static void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
  if (len < (int)sizeof(Msg)) return;
  RxItem it;
  memcpy(it.mac, mac, 6);
  memcpy(&it.m, data, sizeof(it.m));
  if (it.m.magic != PROTO_MAGIC || it.m.ver != PROTO_VER) return;
  if (it.m.type != MSG_DISCOVER && it.m.type != MSG_STATE) return;
  it.m.font = fontFix(it.m.font);          // so a removed font never looks like a change
  xQueueSend(rxQueue, &it, 0);             // full queue: TX re-sends anyway
}

static void setRadioChannel(uint8_t c) {
  radioCh = c;
  esp_wifi_set_promiscuous(true);          // needed to pin the channel
  esp_wifi_set_channel(c, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
}

// The transmitter puts its real channel in "flags". Adjacent channels overlap,
// so hearing a packet is not proof of being on the right one.
static void followTx(uint8_t announced) {
  lastTxHeard = millis();
  if (announced < 1 || announced > 13) return;
  if (announced != radioCh) setRadioChannel(announced);
  static uint8_t saved = 0;
  if (saved != announced) {
    saved = announced;
    prefs.begin("p10", false);
    if (prefs.getInt("rfch", 0) != announced) prefs.putInt("rfch", announced);
    prefs.end();
    Serial.printf("[now] transmitter is on channel %d\n", announced);
  }
}

static void findTx() {
  uint32_t now = millis();
  if (now - lastTxHeard < TX_SILENT_MS || now - lastHop < HOP_MS) return;
  lastHop = now;
  setRadioChannel(radioCh % 13 + 1);
}

static void handleRx(const RxItem &it) {
  // A new transmitter (it changes address between modes) or one we had lost.
  // Only then answer its call: 19 boards answering every second would crowd
  // the air, and the announcement in loop() is enough otherwise.
  const bool fresh = !haveTx || memcmp(txMac, it.mac, 6) != 0 || millis() - lastTxHeard > 5000;
  memcpy(txMac, it.mac, 6); haveTx = true;
  followTx(it.m.flags);
  if (it.m.type == MSG_DISCOVER) {
    if (fresh) for (int i = 0; i < NCH; i++) sendTo(it.mac, MSG_ANNOUNCE, i);
  } else {
    applyState(it.m);
    sendTo(it.mac, MSG_ACK, it.m.ch);
    Serial.printf("[now] ch %c <- \"%s\"\n", 'A' + it.m.ch, it.m.text);
  }
}

static void nowBegin() {
  rxQueue = xQueueCreate(12, sizeof(RxItem));
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();                       // never join a router
  WiFi.setSleep(false);                    // it must hear the radio board at any moment
  prefs.begin("p10", true);
  int last = prefs.getInt("rfch", ESPNOW_CHANNEL);
  prefs.end();
  setRadioChannel(constrain(last, 1, 13));

  if (esp_now_init() != ESP_OK) { Serial.println(F("!! esp_now_init failed")); return; }
  esp_now_register_recv_cb(onRecv);
  ensurePeer(BCAST);
  for (int i = 0; i < NCH; i++) sendTo(BCAST, MSG_ANNOUNCE, i);
}

/* =====================================================================
   11. SERIAL FALLBACK  (works with no transmitter at all)
   ===================================================================== */
static char lineBuf[220];
static int  lineLen = 0;

static void handleLine(char *str) {
  while (*str == ' ') str++;
  int n = (int)strlen(str);
  while (n > 0 && (str[n - 1] == ' ' || str[n - 1] == '\r')) str[--n] = 0;
  if (n == 0) return;
  Chan &c = ch[selCh];
  Surf &s = sf[surfIndexFor(selCh)];
  if (str[0] == '/') {
    switch (str[1]) {
      case 'n': Serial.printf("[id %s  name %s: set CAB_PRESET in cabinet.h]\n", CAB_ID, nodeName); return;
      case 'h': selCh = constrain(atoi(str + 2), 0, NCH - 1);
                Serial.printf("[editing channel %c]\n", 'A' + selCh); return;
      case 'l': if (linkValid(atoi(str + 2), NCH)) linkMode = atoi(str + 2);
                relayout(); applyAll();
                Serial.printf("[link %d]\n", linkMode); return;
      case 'g': { int a = 1, b = 1;
                  if (sscanf(str + 2, "%d %d", &a, &b) >= 1) {
                    setGrid(c, a, b); relayout(); applyAll(); }
                  return; }
      case 'b': setBrightness(c, atoi(str + 2));
                for (int i = 0; i < NCH; i++) if (surfIndexFor(i) == surfIndexFor(selCh)) setBrightness(ch[i], c.brightness);
                Serial.printf("[bright %d]\n", (int)c.brightness); return;
      case 'v': s.scrollMs = constrain(atoi(str + 2), 10, 500); return;
      case 'f': setSpeed(atoi(str + 2)); return;
      case 't': setFontByte(s, (uint8_t)((atoi(str + 2) & 0x7F) | (s.bold ? FONT_BOLD : 0)));
                if (testMode) applyAll(); else applySurf(s);
                Serial.printf("[font %d %s]\n", s.font, gf(s.font).name); return;
      case 'k': s.bold = !s.bold;
                if (testMode) applyAll(); else applySurf(s);
                Serial.printf("[bold %s]\n", s.bold ? "on" : "off"); return;
      case 'o': { int a = 0, b = 0;                                         // /o 3 5
                  if (sscanf(str + 2, "%d %d", &a, &b) == 2) {
                    if (swapModules(c, a - 1, b - 1)) applyAll();
                    else Serial.println(F("[order: no such panel]"));
                  } else { buildOrder(c); applyAll(); }
                  Serial.printf("[order %c%s]", 'A' + selCh, c.custom ? " custom" : " cable path");
                  for (int k = 0; k < c.nPanels; k++) Serial.printf(" %d", c.ord[k] + 1);
                  Serial.println();
                  return; }
      case 'i': testMode = testMode ? 0 : 1; applyAll(); return;
      case 'p': testMode = constrain(atoi(str + 2), 0, TEST_MAX); applyAll();
                Serial.printf("[test %d: 0 off, 1 identify, 2 all on, 3 edges]\n", testMode); return;
      case 's': s.modeSel = (s.modeSel == 2) ? 0 : 2;
                if (testMode) applyAll(); else applySurf(s); return;
      case 'c': s.msg[0] = 0;
                if (testMode) applyAll(); else applySurf(s); return;
      case 'w': settingsSave(); return;
      case 'd': driverDiag();
                Serial.printf("[board] %u MHz, chip %.0f C, %u bytes free (lowest %u)\n", (unsigned)getCpuFrequencyMhz(),
                              temperatureRead(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
                return;
      case 'm': Serial.printf("[mac %s]\n", WiFi.macAddress().c_str()); return;
      default:  Serial.println(F("[/n NAME /h CH /l LINK /g X Y /b /v /f /t FONT /k BOLD /o A B /i /p TEST /s /c /w /d /m]"));
                return;
    }
  }
  strncpy(s.msg, str, sizeof(s.msg) - 1); s.msg[sizeof(s.msg) - 1] = 0;
  applyAll();
  Serial.printf("[serial] \"%s\"\n", s.msg);
}

static void pollSerial() {
  while (Serial.available()) {
    char x = (char)Serial.read();
    if (x == '\n' || x == '\r') {
      if (lineLen > 0) { lineBuf[lineLen] = 0; lineLen = 0; handleLine(lineBuf); }
    } else if (lineLen < (int)sizeof(lineBuf) - 1) lineBuf[lineLen++] = x;
  }
}

/* =====================================================================
   12. SETUP / LOOP
   ===================================================================== */
void setup() {
#if NCH == 2
  setCpuFrequencyMhz(160);                // cooler. The S3 stays at 240: its CPU makes the panel clock
#endif
  Serial.begin(115200);
  delay(300);

  for (int i = 0; i < NCH; i++) {
    ch[i].panelsX = ch[i].panelsY = 1;
    ch[i].brightness = 100;
    ch[i].serp = true;
    sf[i].sizePx = 0; sf[i].yOff = 0; sf[i].modeSel = 0; sf[i].scrollMs = 40; sf[i].font = FONT_DEFAULT;
  }
  for (int i = 0; i < NCH; i++) { sf[i].msg[0] = 'A' + i; sf[i].msg[1] = 0; }

  driverBegin();                          // pins dark, scan task and timers made
  settingsLoad();
  setSpeed(spiMHz);
  applyOutMap(outSel);                    // before any grid is scanned
  for (int i = 0; i < NCH; i++) setGrid(ch[i], ch[i].panelsX, ch[i].panelsY);
  for (int i = 0; i < NCH; i++) applySavedOrder(i);
  for (int i = 0; i < NCH; i++) setBrightness(ch[i], ch[i].brightness);   // starts the dimming timer if needed
  relayout();
  applyAll();
  driverStart();
  nowBegin();

  Serial.printf("\n=== P10 RECEIVER \"%s\" ===\n", nodeName);
  Serial.printf("mac      %s   (the transmitter finds this by itself)\n",
                WiFi.macAddress().c_str());
  for (int i = 0; i < NCH; i++)
    Serial.printf("channel %c  %d x %d panels = %d x %d px, phase %u us, frame %lu Hz\n",
                  'A' + i, ch[i].panelsX, ch[i].panelsY, ch[i].logW, ch[i].logH,
                  (unsigned)rowPeriodUs(i),
                  (unsigned long)(1000000UL / (rowPeriodUs(i) * PHASES)));
  Serial.printf("link %d, outputs %d, clock %d MHz, ESP-NOW channel %d (follows the radio board)\n",
                linkMode, NCH, spiMHz, radioCh);
  Serial.println("serial: type text, or /n NAME /h CH /l LINK /g X Y /b /v /f /t FONT /k BOLD /o A B /i /p TEST /s /c /w /d /m");
}

// How long loop() may sleep: until the next scroll step, 5 ms at most.
static uint32_t idleMs() {
  uint32_t wait = 5;
  if (!testMode)
    for (int i = 0; i < NCH; i++) {
      if (!surfUsed(i) || !sf[i].scrolling) continue;
      const uint32_t gone = millis() - sf[i].lastScroll, step = sf[i].scrollMs;
      wait = gone >= step ? 0 : min(wait, step - gone);
    }
  return wait;
}

void loop() {
  pollSerial();

  // The processor rests here. A packet ends the wait at once.
  static RxItem it;
  if (xQueueReceive(rxQueue, &it, pdMS_TO_TICKS(idleMs())) == pdTRUE)
    do handleRx(it); while (xQueueReceive(rxQueue, &it, 0) == pdTRUE);
  findTx();

  // Announce periodically. This is what lets the transmitter discover a
  // receiver switched on later, and re-adopt one that rebooted.
  if (millis() - lastAnnounce > 3000) {
    lastAnnounce = millis() - random(500);     // spread the boards apart
    const bool linked = haveTx && millis() - lastTxHeard < TX_SILENT_MS;
    for (int i = 0; i < NCH; i++) sendTo(linked ? txMac : BCAST, MSG_ANNOUNCE, i);
  }

  if (saveDue && (int32_t)(millis() - saveDue) >= 0) { saveDue = 0; settingsSave(); }

  driverLoop();                           // refresh timing and the flicker watch

  if (testMode) return;
  for (int i = 0; i < NCH; i++) {
    if (!surfUsed(i)) continue;
    Surf &s = sf[i];
    if (s.scrolling && millis() - s.lastScroll >= (uint32_t)s.scrollMs) {
      s.lastScroll = millis();
      stepScroll(s);
    }
  }
}
