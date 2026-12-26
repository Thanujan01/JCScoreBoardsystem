/* =====================================================================
   scene.h - what is on the display: layout, messages, scrolling, test patterns
   ---------------------------------------------------------------------
   Runs on core 0 in the app task, never in the scan. It draws into each
   channel's back buffer and presents it with one pointer swap.
   ===================================================================== */
#pragma once
#include "config.h"
#include "driver.h"
#include "paint.h"

// The size record of a surface's current message (see resolvePx).
static inline Sz szOf(const Surf &s) {
  Sz z = { s.msgPx, s.msgH, s.msgTop, s.msgCapT, s.msgCapB, s.msgOs };
  return z;
}

/* =====================================================================
   1. LAYOUT: which channels make which display
   ===================================================================== */
// Groups the channels as the layout says and places them as the join direction
// says. A display uses the sf[] entry of its first channel, so an output that is
// not joined keeps its own message in every layout and no message is ever lost.
static void relayout() {
  nSurf = 0;
  for (int g = 0; g < 3; g++) {
    const uint8_t m = LAYOUT_MASKS[layoutSel][g];
    if (!m) break;
    surfSlot[nSurf++] = __builtin_ctz(m);         // first channel of the group
    Surf &s = surfAt(nSurf - 1);
    s.mask = m;
    s.nPl = 0;
    int x = 0, y = 0, W = 0, H = 0;
    for (int c = 0; c < NCH; c++) {
      if (!(m & (1 << c))) continue;
      Chan &k = ch[c];
      int ox = 0, oy = 0;
      if (joinDir == 0) {                       // side by side
        ox = x; x += k.logW;
        W = x; if (k.logH > H) H = k.logH;
      } else if (joinDir == 1) {                // stacked
        oy = y; y += k.logH;
        H = y; if (k.logW > W) W = k.logW;
      } else if (s.nPl == 0) {                  // mirror: everything repeats the first
        W = k.logW; H = k.logH;
      }
      s.pl[s.nPl++] = Place{ &k, ox, oy };
    }
    s.W = W; s.H = H;
  }
}

// "A", "A+B", "A+B+C"
static String surfName(const Surf &s) {
  String n;
  for (int c = 0; c < NCH; c++)
    if (s.mask & (1 << c)) { if (n.length()) n += "+"; n += (char)('A' + c); }
  return n;
}

/* =====================================================================
   2. DRAWING A MESSAGE
   ===================================================================== */
// Work out the size of the message on this surface. sizePx 0 means fit: the
// lit text fills the surface leaving one dark row at the top and bottom.
static void resolvePx(Surf &s, const GFont &f) {
  if (s.sizePx <= 0) {
    s.msgPx = s.H - 2;
    if (s.msgPx < 1) s.msgPx = s.H > 0 ? s.H : 1;
  } else {
    s.msgPx = s.sizePx;
  }
  if (s.msgPx < 1)   s.msgPx = 1;
  if (s.msgPx > 255) s.msgPx = 255;
  const Sz z = sizeFor(s.msg, s.msgPx, f);
  s.msgTop = z.top; s.msgH = z.h;
  s.msgCapT = z.capT; s.msgCapB = z.capB; s.msgOs = z.os;
}

// Columns until a scrolling message repeats: at least the display width, so the
// second copy always enters from the edge and never pops up in the middle.
static int scrollPeriod(const Surf &s) {
  const int w = textWidth(s.msg, szOf(s), gf(s.font)) + GAP_PX;
  return w > s.W ? w : s.W;
}

// Draws the scrolling picture where it is, so a change of row offset shows at
// once and the text does not jump back to the start.
static void drawScrollFrame(Surf &s) {
  const GFont &f = gf(s.font);
  const Sz z = szOf(s);
  const int y = (s.H - s.msgPx) / 2 + s.yOff;
  sClear(s, false);
  sText(s, s.scrollX, y, s.msg, z, true, f);
  sText(s, s.scrollX + scrollPeriod(s), y, s.msg, z, true, f);
  sPresent(s);
}

static void stepScroll(Surf &s) {
  drawScrollFrame(s);
  if (--s.scrollX <= -scrollPeriod(s)) s.scrollX = 0;
}

static void drawStatic(Surf &s) {
  sClear(s, false);
  const GFont &f = gf(s.font);
  const Sz z = szOf(s);
  // Centre the lit pixels, not the advance box.
  int a = 0, b = 0, x;
  if (inkSpan(s.msg, z, f, &a, &b)) x = (s.W - (b - a)) / 2 - a;
  else                              x = (s.W - textWidth(s.msg, z, f)) / 2;
  sText(s, x, (s.H - s.msgPx) / 2 + s.yOff, s.msg, z, true, f);
  sPresent(s);
}

// Decide static or scrolling and draw the first frame.
static void applySurf(Surf &s) {
  const GFont &f = gf(s.font);
  resolvePx(s, f);
  const Sz z = szOf(s);
  const int w = textWidth(s.msg, z, f);
  if (s.modeSel == 0) s.scrolling = (w > s.W);     // auto: scroll only when it does not fit
  else                s.scrolling = (s.modeSel == 2);
  s.scrollX = 0; s.lastScroll = 0;
  if (s.scrolling) stepScroll(s); else drawStatic(s);
}

// Same decision without drawing, so the page stays truthful during a test pattern.
static void resolveSurf(Surf &s) {
  const GFont &f = gf(s.font);
  resolvePx(s, f);
  const Sz z = szOf(s);
  const int w = textWidth(s.msg, z, f);
  s.scrolling = (s.modeSel == 0) ? (w > s.W) : (s.modeSel == 2);
}

/* =====================================================================
   3. TEST PATTERNS
   ===================================================================== */
// A label on every panel: A1, A2 ... B1 ... C1 ... Each panel shows the chain
// number it really has, whatever the order table says, so the wall can be
// compared with the grid on the page and corrected.
static void drawIdentify() {
  for (int ci = 0; ci < NCH; ci++) {
    Chan &c = ch[ci];
    if (!c.fbDraw) continue;
    Surf t;
    memset(&t, 0, sizeof(t));
    t.nPl = 1;
    t.pl[0] = Place{ &c, 0, 0 };
    t.W = c.logW; t.H = c.logH;
    chanClear(c, false);
    for (int gy = 0; gy < c.panelsY; gy++)
      for (int gx = 0; gx < c.panelsX; gx++) {
        char lab[12];
        snprintf(lab, sizeof(lab), "%c%d", 'A' + ci, gridToModule(c, gx, gy) + 1);
        const GFont &f0 = gf(0);     // always font 0: the label has letters in it
        const int hpx = (textWidth(lab, boxSz(f0, f0.height * 2), f0) <= PANEL_W - 2)
                        ? f0.height * 2 : f0.height;
        const Sz lz = boxSz(f0, hpx);
        const int w = textWidth(lab, lz, f0);
        sText(t, gx * PANEL_W + (PANEL_W - w) / 2, gy * PANEL_H + (PANEL_H - hpx) / 2, lab, lz, true, f0);
        sFillRect(t, gx * PANEL_W + 2, gy * PANEL_H + PANEL_H - 1, PANEL_W - 4, 1, true);
      }
    chanPresent(c);
  }
}

// 2 = every LED on (check power and dead LEDs), 3 = a one-LED frame around
// every panel (check the chain and the panel count).
static void drawPattern(int mode) {
  for (int ci = 0; ci < NCH; ci++) {
    Chan &c = ch[ci];
    if (!c.fbDraw) continue;
    chanClear(c, mode == 2);
    if (mode == 3) {
      for (int ly = 0; ly < c.logH; ly++)
        for (int lx = 0; lx < c.logW; lx++) {
          const int ox = lx % PANEL_W, oy = ly % PANEL_H;
          if (ox == 0 || ox == PANEL_W - 1 || oy == 0 || oy == PANEL_H - 1) chanLogPixel(c, lx, ly, true);
        }
    }
    chanPresent(c);
  }
}

/* =====================================================================
   4. EVERYTHING AT ONCE
   ===================================================================== */
static void applyAll() {
  for (int i = 0; i < nSurf; i++) resolveSurf(surfAt(i));
  if (testMode == 1)      { drawIdentify(); return; }
  if (testMode >= 2)      { drawPattern(testMode); return; }
  for (int i = 0; i < nSurf; i++) applySurf(surfAt(i));
}

// Runs in the app loop: advances every scrolling message at its own speed.
static void animate() {
  if (testMode != 0) return;
  const uint32_t now = millis();
  for (int i = 0; i < nSurf; i++) {
    Surf &s = surfAt(i);
    if (s.scrolling && now - s.lastScroll >= (uint32_t)s.scrollMs) {
      s.lastScroll = now;
      stepScroll(s);
    }
  }
}

// Printable ASCII only: that is all the fonts have.
static void setMessage(Surf &s, const char *text) {
  size_t n = 0;
  for (; text[n] && n < sizeof(s.msg) - 1 && n < 160; n++) {
    const unsigned char ch1 = (unsigned char)text[n];
    s.msg[n] = (ch1 >= 32 && ch1 <= 126) ? (char)ch1 : '?';
  }
  s.msg[n] = 0;
}
