/* =====================================================================
   RX_panel.ino   --  RECEIVER, DUAL CHANNEL
   Drives TWO independent chains of P10 panels (channel A and channel B)
   and takes its text and settings over ESP-NOW from TX_dashboard.ino,
   which is a second ESP32 with no panels attached.

   Flash this UNCHANGED to every receiver. They are told apart by their
   MAC addresses, which the transmitter learns by itself, and each one is
   named from the dashboard. Nothing here needs editing per board.

   FOUR LINK MODES per receiver, set from the dashboard:
     Separate      A and B are two independent displays
     Side by side  one wide display, A left, B right
     Stacked       one tall display, A on top
     Mirror        B repeats what A shows

   It also works completely on its own: the last message and all settings
   live in flash, so a receiver that loses the transmitter keeps
   displaying, and serial control still works over USB.

   WIRING
   ------
                 CHANNEL A                 CHANNEL B
     OE   pin 1       GPIO22                  GPIO26
     A    pin 2       GPIO32                  GPIO27
     B    pin 4       GPIO33                  GPIO21
     CLK  pin 8       GPIO18  (VSPI)          GPIO14  (HSPI)
     LAT  pin 10      GPIO4                   GPIO25
     DR   pin 12      GPIO23  (VSPI)          GPIO13  (HSPI)
     GND  pin 3       GND                     GND

   Each channel's first panel gets its own ribbon from the ESP32;
   panels after it chain OUT -> IN exactly as before.
   Power every panel in PARALLEL from the supply (about 4 A per panel at
   full white). Never chain power through a panel. All grounds common,
   including the ESP32 ground to BOTH ribbons.
   GPIO14 pulses briefly at power-up on the ESP32, so channel B may flash
   for a moment while booting. That is harmless.

   WHICH PANEL IS WHICH
   --------------------
   Press "Identify panels". Every panel shows its label (A1, A2 ... B1,
   B2 ...). Compare with the numbers drawn on the dashboard and flip the
   path switches for that channel until they match.
   ===================================================================== */

#include <Arduino.h>
#include <SPI.h>
#include "esp_timer.h"
#include "driver/gpio.h"
#include "soc/gpio_struct.h"   // direct OE register writes from an ISR
#include <WiFi.h>
#include <Preferences.h>
#include "fonts.h"   // glyph tables - MUST be in the same sketch folder
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_idf_version.h"

/* =====================================================================
   1. CONFIGURATION
   ===================================================================== */
#define NCH        2           // number of output channels

struct Pins { int oe, a, b, clk, lat, data; };
static const Pins PINS[NCH] = {
  { 22, 32, 33, 18,  4, 23 },  // channel A  (VSPI: clk 18, data 23)
  { 26, 27, 21, 14, 25, 13 },  // channel B  (HSPI: clk 14, data 13)
};

#define PANEL_W    32
#define PANEL_H    16
#define SCAN        4
#define MAX_PANELS 32          // per channel

// Measured on your panel. Do not change without retesting.
#define OE_ON_HIGH          1
#define DATA_ON_LOW         1
#define SPI_EDGE_MODE       SPI_MODE0
#define ROWMAP_INTERLEAVED  1
#define SECTION_HIGH_FIRST  1
#define COLBLOCK_OUTER      1

// This receiver runs NO access point. The transmitter joins a router for
// internet access, and the router decides the radio channel. ESPNOW_CHANNEL
// is only where a new board starts: if the transmitter is not heard, the
// receiver tries the other channels until it finds it.
#define ESPNOW_CHANNEL 1
#define TX_SILENT_MS   10000     // no transmitter for this long: start looking
#define HOP_MS         1300      // listen on each channel (TX calls every 1000)

/* ---------------------------------------------------------------------
   ESP-NOW PROTOCOL TYPES  --  these live up here on purpose.
   The Arduino builder generates a prototype for every function in a .ino
   and inserts them ALL before the first function definition, so any type
   used in a signature must be declared above that point, or the build
   fails with "'Msg' was not declared in this scope".
   Must stay byte-identical to the same block in TX_dashboard.ino.
   --------------------------------------------------------------------- */
#define PROTO_MAGIC 0xA7
#define PROTO_VER   6            // 6 = ... + pixel text height + row offset

enum { MSG_ANNOUNCE = 1, MSG_DISCOVER = 2, MSG_STATE = 3, MSG_ACK = 4 };

typedef struct __attribute__((packed)) {
  uint8_t  magic, type, ver, flags;
  uint8_t  ch;                   // which channel this packet describes
  uint8_t  linkMode, spiMHz, ident;        // node level
  char     name[16];                       // node level
  uint8_t  px, py, serp, right, below, rev, bright;        // per channel
  uint8_t  sizePx, modeSel, font;          // per surface; sizePx 0 = fit
  int8_t   yOff;                           // per surface; rows from centre, + is down
  uint8_t  custom;                         // per channel: ord[] was edited
  uint8_t  ord[MAX_PANELS];                // per channel: grid cell -> module
  uint16_t speed;
  uint32_t uptime;
  char     text[160];
} Msg;

// A received packet waiting for loop(). See onRecv().
typedef struct { uint8_t mac[6]; Msg m; } RxItem;

static const int PHASES         = SCAN;
static const int ROWS_PER_PHASE = PANEL_H / SCAN;

/* =====================================================================
   2. CHANNEL STATE
   ===================================================================== */
struct Chan {
  const Pins *pin;
  SPIClass   *spi;
  // geometry
  int panelsX, panelsY, nPanels;
  int bytesRow, bytesPhase;
  int logW, logH;
  // cable path
  bool serp, right, below, rev;
  // Grid cell -> chain position. The four switches above only BUILD this
  // table; after that it is the single source of truth, and it can be
  // hand-edited from the dashboard so any physical arrangement can be
  // described without re-cabling. It is always a permutation of
  // 0..nPanels-1 - anything else would index outside the framebuffer.
  uint8_t ord[MAX_PANELS];
  bool    custom;             // true once the table was hand-edited
  // framebuffers. fbShow is volatile because the scan task latches it
  // while the foreground may be swapping it.
  uint8_t *bufA, *bufB, *txbuf;
  uint8_t *volatile fbShow;
  uint8_t *fbDraw;
  // scan
  volatile int      phase;
  volatile int      brightness;
  volatile uint32_t phaseUs;
  volatile bool     scanEnabled;
  volatile bool     scanBusy;      // set while a scan callback is running
  bool              timerRun;
  // cached in DRAM so the blank callback never touches flash: reading
  // PINS[] (which lives in .rodata) from an ISR crashes when the flash
  // cache is disabled.
  int               oePin;
  bool              oeOffLevel;
  esp_timer_handle_t tScan, tBlank;
};

// A surface is one logical picture that lands on one or two channels.
// (Defined here, before any function, so the Arduino IDE's auto-generated
// prototypes can see these types.)
struct Place { Chan *c; int ox, oy; };

// A size is "px output rows for h source rows starting at source row top".
// The source window is the ink of the message (see sizeFor), so px is the
// height of the lit text itself, not of the font's line box.
struct Sz { int px, h, top; };

struct Surf {
  Place    pl[NCH];
  int      nPl;
  int      W, H;
  char     msg[200];
  int      sizePx, modeSel, msgPx;   // sizePx 0 = fit the surface
  int      msgTop, msgH;             // source-row window of the message ink
  int      yOff;                     // rows moved from centre, + is down
  int      font;                 // index into GFONTS[]
  bool     scrolling;
  int      scrollX, scrollMs;
  uint32_t lastScroll;
};

static Chan ch[NCH];

// Row offset is a signed byte on the wire; -128 is not used so that it can be negated.
static inline int clampY(long v) { return v < -127 ? -127 : (v > 127 ? 127 : (int)v); }
static SPIClass spiBus0(VSPI), spiBus1(HSPI);

static volatile uint32_t spiHz = 4000000UL;
static int  spiMHz     = 4;
static bool identifyOn = false;
static int  selCh      = 0;         // channel the SERIAL console is editing
static char nodeName[16] = "PANEL";  // set from the transmitter, kept in flash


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
  if (lx < 0 || ly < 0 || lx >= c.logW || ly >= c.logH) return;
  int gx = lx / PANEL_W, gy = ly / PANEL_H;
  int ox = lx % PANEL_W, oy = ly % PANEL_H;
  chanPixel(c, gridToModule(c, gx, gy) * PANEL_W + ox, oy, on);
}

static void chanClear(Chan &c, bool on) {
  memset(c.fbDraw, on ? 0xFF : 0x00, (size_t)PANEL_H * c.bytesRow);
}

static void chanPresent(Chan &c) {
  // One pointer store, so the scan task always sees a complete frame.
  // There is deliberately NO copy-forward into the new back buffer: every
  // draw path here clears first (drawStatic, stepScroll, drawIdentify), and
  // copying into the buffer an in-flight scan callback may still be reading
  // is exactly the tear that double buffering is supposed to remove.
  uint8_t *t = c.fbShow;
  c.fbShow = c.fbDraw;
  c.fbDraw = t;
}

/* =====================================================================
   5. SURFACES  (what the application draws on)
   =====================================================================
   A surface is one logical picture that lands on one or two channels.
     Separate:      two surfaces, one per channel
     Joined/Mirror: one surface placed on both channels
   ===================================================================== */
static Surf sf[NCH];
static int  nSurf    = 1;
static int  linkMode = 0;        // 0 separate, 1 side by side, 2 stacked, 3 mirror
static const int GAP_PX = 10;

static void relayout() {
  Chan &a = ch[0], &b = ch[1];
  if (linkMode == 0) {
    nSurf = 2;
    for (int i = 0; i < NCH; i++) {
      sf[i].nPl = 1;
      sf[i].pl[0] = Place{ &ch[i], 0, 0 };
      sf[i].W = ch[i].logW;
      sf[i].H = ch[i].logH;
    }
    return;
  }
  nSurf = 1;
  Surf &s = sf[0];
  s.nPl = 2;
  s.pl[0] = Place{ &a, 0, 0 };
  if (linkMode == 1) {
    s.pl[1] = Place{ &b, a.logW, 0 };
    s.W = a.logW + b.logW;
    s.H = max(a.logH, b.logH);
  } else if (linkMode == 2) {
    s.pl[1] = Place{ &b, 0, a.logH };
    s.W = max(a.logW, b.logW);
    s.H = a.logH + b.logH;
  } else {
    s.pl[1] = Place{ &b, 0, 0 };
    s.W = a.logW;
    s.H = a.logH;
  }
}

static inline int surfIndexFor(int c) { return linkMode == 0 ? c : 0; }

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
// Output pixel (ox,oy) covers the source rectangle
//     [ox*w/outW, (ox+1)*w/outW)  x  [oy*F/px, (oy+1)*F/px)
// and lights if ANY source pixel inside it is lit. Two properties of that
// rule are the reason for it:
//
//   * when px is an exact multiple k*F every range is exactly one source
//     pixel, so the result is bit-identical to the old integer scaling -
//     nothing that already worked changes;
//   * when shrinking, a one-pixel stroke cannot fall between two sample
//     points and disappear. It comes out slightly bolder instead, which
//     on an LED wall is the right trade.
// ---------------------------------------------------------------------
static inline int scaleW(const GFont &f, int w, const Sz &z) {
  (void)f;
  int o = (w * z.px) / z.h;
  return o > 0 ? o : 1;
}
static inline int glyphOutW(const GFont &f, char c, const Sz &z) {
  return scaleW(f, glyphW(f, c), z);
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
static Sz sizeFor(const char *str, int px, const GFont &f) {
  int top = 1 << 20, bot = -1;
  for (const char *p = str; *p; p++) inkRows(f, *p, &top, &bot);
  inkRows(f, 'H', &top, &bot);
  if (bot < 0) inkRows(f, '0', &top, &bot);
  Sz z;
  z.px = px;
  if (bot < 0) { z.h = f.height; z.top = 0; }
  else         { z.h = bot - top + 1; z.top = top; }
  return z;
}
static inline Sz boxSz(const GFont &f, int px) { Sz z = { px, f.height, 0 }; return z; }

static void sChar(Surf &s, int x, int y, char c, const Sz &z, bool on, const GFont &f) {
  int i = (int)(uint8_t)c - f.first;
  if (i < 0 || i >= f.count) return;
  const int w = f.widths[i];
  if (!w || z.px < 1) return;              // space, or no glyph in this font
  const int bands = (f.height + 7) >> 3;
  const uint8_t *g = f.bits + f.offs[i];
  const int outW = scaleW(f, w, z);

  // Clip the output rectangle to the surface first. A 176 px glyph on a
  // 32 px wall then costs 32 rows, not 176 with 144 of them thrown away
  // inside sPixel(). Purely a speed guard - sPixel() rejects the same
  // pixels either way, so the picture is unchanged.
  int ox0 = x < 0 ? -x : 0, ox1 = outW;
  if (x + outW > s.W) ox1 = s.W - x;
  int oy0 = y < 0 ? -y : 0, oy1 = z.px;
  if (y + z.px > s.H) oy1 = s.H - y;

  const int lo = z.top, hi = z.top + z.h;
  for (int ox = ox0; ox < ox1; ox++) {
    int sx0 = (ox * w) / outW;
    int sx1 = ((ox + 1) * w) / outW;
    if (sx1 <= sx0) sx1 = sx0 + 1;
    if (sx1 > w) sx1 = w;
    for (int oy = oy0; oy < oy1; oy++) {
      int sy0 = lo + (oy * z.h) / z.px;
      int sy1 = lo + ((oy + 1) * z.h) / z.px;
      if (sy1 <= sy0) sy1 = sy0 + 1;
      if (sy1 > hi) sy1 = hi;
      bool lit = false;
      for (int cx = sx0; cx < sx1 && !lit; cx++) {
        const uint8_t *cb = g + cx * bands;
        for (int cy = sy0; cy < sy1; cy++)
          if ((cb[cy >> 3] >> (cy & 7)) & 1) { lit = true; break; }
      }
      if (lit) sPixel(s, x + ox, y + oy, on);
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

/* =====================================================================
   6. REFRESH  (one pair of timers per channel)
   ===================================================================== */
static inline void oeWrite(Chan &c, bool on) {
  digitalWrite(c.pin->oe, (on == (bool)OE_ON_HIGH) ? HIGH : LOW);
}

static int rowForSection(int p, int k) {
#if ROWMAP_INTERLEAVED
  return p + k * PHASES;
#else
  return p * ROWS_PER_PHASE + k;
#endif
}

// Drive OE to its off level using the GPIO registers directly, so this is
// safe to run from an ISR-dispatched timer. It touches only DRAM (the Chan
// struct) and memory-mapped registers - never flash.
static void IRAM_ATTR blankCb(void *arg) {
  Chan &c = *(Chan *)arg;
  const int pin = c.oePin;
  if (c.oeOffLevel) {
    if (pin < 32) GPIO.out_w1ts = (1u << pin);
    else          GPIO.out1_w1ts.val = (1u << (pin - 32));
  } else {
    if (pin < 32) GPIO.out_w1tc = (1u << pin);
    else          GPIO.out1_w1tc.val = (1u << (pin - 32));
  }
}

static void scanCb(void *arg) {
  Chan &c = *(Chan *)arg;
  // Claim busy BEFORE testing enabled. setGrid() clears enabled and then
  // waits for busy, so this ordering guarantees it can never free buffers
  // out from under a callback that has already passed the test.
  c.scanBusy = true;
  if (!c.scanEnabled) { c.scanBusy = false; return; }
  const int p = c.phase;
  const uint8_t *src = c.fbShow;

  for (int slot = 0; slot < c.bytesPhase; slot++) {
#if COLBLOCK_OUTER
    const int b = slot / ROWS_PER_PHASE;
    const int n = slot % ROWS_PER_PHASE;
#else
    const int n = slot / c.bytesRow;
    const int b = slot % c.bytesRow;
#endif
#if SECTION_HIGH_FIRST
    const int k = ROWS_PER_PHASE - 1 - n;
#else
    const int k = n;
#endif
    uint8_t v = src[rowForSection(p, k) * c.bytesRow + b];
    c.txbuf[slot] = DATA_ON_LOW ? (uint8_t)~v : v;
  }

  c.spi->beginTransaction(SPISettings(spiHz, MSBFIRST, SPI_EDGE_MODE));
  c.spi->writeBytes(c.txbuf, c.bytesPhase);
  c.spi->endTransaction();

  oeWrite(c, false);
  digitalWrite(c.pin->lat, HIGH);
  digitalWrite(c.pin->lat, LOW);
  digitalWrite(c.pin->a, (p >> 0) & 1);
  digitalWrite(c.pin->b, (p >> 1) & 1);
  oeWrite(c, true);

  // Fixed on-time, so a late callback dims a row rather than brightening it.
  // With TWO channels this only fully holds when the blank timer is
  // ISR-dispatched (see chanBegin): in task dispatch the blank can queue
  // behind the other channel's scan callback and the row stays lit longer.
  esp_timer_stop(c.tBlank);
  esp_timer_start_once(c.tBlank, ((uint64_t)c.phaseUs * 95 / 100) * c.brightness / 100);

  c.phase = (p + 1) % PHASES;
  c.scanBusy = false;
}

static void setBrightness(Chan &c, int percent) {
  c.brightness = constrain(percent, 1, 100);
}

// Phase length must exceed the time to shift a phase out. Recomputed when
// the panel count or SPI clock changes.
static void recomputeTiming(Chan &c) {
  uint32_t shiftUs = (uint32_t)(((uint64_t)c.bytesPhase * 8 * 1000000ULL) / spiHz);
  uint32_t want = shiftUs * 2 + 250;
  c.phaseUs = (want < 1200) ? 1200 : want;
  if (c.timerRun) {
    esp_timer_stop(c.tScan);
    esp_timer_start_periodic(c.tScan, c.phaseUs);
  }
}

static void recomputeAllTiming() {
  for (int i = 0; i < NCH; i++) recomputeTiming(ch[i]);
}

/* =====================================================================
   7. (RE)CONFIGURING A CHANNEL'S GRID
   ===================================================================== */
static bool setGrid(Chan &c, int px, int py) {
  px = constrain(px, 1, MAX_PANELS);
  py = constrain(py, 1, MAX_PANELS);
  if (px * py > MAX_PANELS) return false;

  // Stop the scan and WAIT for any in-flight callback to actually leave.
  // A fixed delay would only be a timing assumption: the callback's
  // duration scales with the panel count and inversely with the SPI clock,
  // both user-settable, so "long enough" today becomes a use-after-free
  // inside writeBytes() the moment someone picks 1 MHz on a long chain.
  c.scanEnabled = false;
  esp_timer_stop(c.tScan);
  c.timerRun = false;
  for (int w = 0; w < 500 && c.scanBusy; w++) delay(1);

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
    c.scanEnabled = false;
    c.timerRun = false;
    oeWrite(c, false);
    Serial.printf("!! channel %c disabled: no memory for framebuffers\n",
                  'A' + (int)(&c - ch));
    return false;
  }
  c.fbShow = c.bufA; c.fbDraw = c.bufB;

  recomputeTiming(c);
  esp_timer_start_periodic(c.tScan, c.phaseUs);
  c.timerRun = true;
  c.scanEnabled = true;

  int chIdx = (int)(&c - ch);
  Serial.printf("[grid %c] %d x %d panels = %d x %d px, %d bytes/phase, %lu Hz frame\n",
                'A' + chIdx, c.panelsX, c.panelsY, c.logW, c.logH, c.bytesPhase,
                (unsigned long)(1000000UL / (c.phaseUs * PHASES)));
  return true;
}

/* =====================================================================
   8. DRAWING THE MESSAGE
   ===================================================================== */
// Draws the scrolling picture at the current position without moving it, so a
// change of row offset shows at once and the text does not jump back to the start.
static void drawScrollFrame(Surf &s) {
  const GFont &f = gf(s.font);
  const Sz z = { s.msgPx, s.msgH, s.msgTop };
  int w = textWidth(s.msg, z, f);
  int y = (s.H - s.msgPx) / 2 + s.yOff;
  sClear(s, false);
  sText(s, s.scrollX, y, s.msg, z, true, f);
  sText(s, s.scrollX + w + GAP_PX, y, s.msg, z, true, f);
  sPresent(s);
}

static void stepScroll(Surf &s) {
  drawScrollFrame(s);
  const Sz z = { s.msgPx, s.msgH, s.msgTop };
  int w = textWidth(s.msg, z, gf(s.font));
  if (--s.scrollX <= -(w + GAP_PX)) s.scrollX = 0;
}

static void drawStatic(Surf &s) {
  sClear(s, false);
  const GFont &f = gf(s.font);
  const Sz z = { s.msgPx, s.msgH, s.msgTop };
  int w = textWidth(s.msg, z, f);
  sText(s, (s.W - w) / 2, (s.H - s.msgPx) / 2 + s.yOff, s.msg, z, true, f);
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
        // always font 0: the label has letters in it, and a digits-only
        // font would draw nothing at all for "A1".
        const GFont &f0 = gf(0);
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
  const Sz z = sizeFor(s.msg, s.msgPx, f);
  s.msgTop = z.top; s.msgH = z.h;
}

static void applySurf(Surf &s) {
  const GFont &f = gf(s.font);
  resolvePx(s, f);
  const Sz z = { s.msgPx, s.msgH, s.msgTop };
  int w = textWidth(s.msg, z, f);
  if (s.modeSel == 0) s.scrolling = (w > s.W);
  else                s.scrolling = (s.modeSel == 2);

  s.scrollX = 0; s.lastScroll = 0;
  if (s.scrolling) stepScroll(s); else drawStatic(s);
}

// Recompute a surface's scale and scroll decision without drawing it, so
// the reported state stays truthful while identify mode owns the panels.
static void resolveSurf(Surf &s) {
  const GFont &f = gf(s.font);
  resolvePx(s, f);
  const Sz z = { s.msgPx, s.msgH, s.msgTop };
  int w = textWidth(s.msg, z, f);
  s.scrolling = (s.modeSel == 0) ? (w > s.W) : (s.modeSel == 2);
}

static void applyAll() {
  if (identifyOn) {
    // Keep scale/scrolling in step with any grid or link change made while
    // identify is on, otherwise the first frame after leaving identify is
    // drawn at the old geometry's scale.
    for (int i = 0; i < nSurf; i++) resolveSurf(sf[i]);
    drawIdentify();
    return;
  }
  for (int i = 0; i < nSurf; i++) applySurf(sf[i]);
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
    snprintf(n, sizeof(n), "msg%d", i);
    if (prefs.isKey(n))                      prefs.getString(n, s.msg, sizeof(s.msg));
    else if (i == 0 && prefs.isKey("msg"))   prefs.getString("msg", s.msg, sizeof(s.msg));

    int gx = geti("px", i, 1), gy = geti("py", i, 1);   // read once:
    c.panelsX    = constrain(gx, 1, MAX_PANELS);        // constrain() is a
    c.panelsY    = constrain(gy, 1, MAX_PANELS);        // macro, 3 evaluations
    if (c.panelsX * c.panelsY > MAX_PANELS) c.panelsX = c.panelsY = 1;
    s.sizePx     = constrain(geti("spx", i, 0), 0, 255);
    s.yOff       = clampY(geti("yo", i, 0));
    s.font       = constrain(geti("fn4", i, 0), 0, GFONT_COUNT - 1);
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
  if (prefs.isKey("name")) prefs.getString("name", nodeName, sizeof(nodeName));
  int sp0  = geti("spi", 0, 4);
  spiMHz   = constrain(sp0, 1, 20);
  int lk   = prefs.getInt("link", 0);
  linkMode = constrain(lk, 0, 3);
  prefs.end();
  // In a joined mode both channels are always driven at one brightness, but
  // they are stored separately. Without this a board saved in Separate mode
  // with A at 100% and B at 20%, then switched to joined and saved, comes
  // back as a visibly two-tone wall until someone touches the slider.
  if (linkMode) for (int i = 1; i < NCH; i++) ch[i].brightness = ch[0].brightness;
  spiHz = (uint32_t)spiMHz * 1000000UL;
}

static void settingsSave() {
  prefs.begin("p10", false);
  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i]; Surf &s = sf[i];
    char n[16];
    #define PUT_I(key, val) do { snprintf(n, sizeof(n), "%s%d", key, i); prefs.putInt(n, (val)); } while (0)
    snprintf(n, sizeof(n), "msg%d", i); prefs.putString(n, s.msg);
    PUT_I("px", c.panelsX);  PUT_I("py", c.panelsY);
    PUT_I("spx", s.sizePx);    PUT_I("mode", s.modeSel); PUT_I("fn4", s.font); PUT_I("yo", s.yOff);
    PUT_I("speed", s.scrollMs); PUT_I("bright", c.brightness);
    PUT_I("serp", c.serp);   PUT_I("right", c.right);
    PUT_I("below", c.below); PUT_I("rev", c.rev);
    #undef PUT_I
    snprintf(n, sizeof(n), "ord%d", i);
    if (c.custom) prefs.putBytes(n, c.ord, c.nPanels);
    else          prefs.remove(n);
  }
  prefs.putString("name", nodeName);
  prefs.putInt("spi0", spiMHz);
  prefs.putInt("link", linkMode);
  prefs.end();
  Serial.println(F("[saved to flash]"));
}


/* =====================================================================
   10. ESP-NOW LINK
   =====================================================================
   One transmitter, many receivers, each addressed individually, and each
   receiver driving TWO channels of panels.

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
  // This receiver runs WIFI_STA, so the default ifidx (WIFI_IF_STA) is
  // correct here. On the AP-side transmitter it must be WIFI_IF_AP or
  // every send fails with ESP_ERR_ESPNOW_IF while receiving still works.
  p.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&p);
}

static void fillMsg(Msg &m, uint8_t type, int ci) {
  memset(&m, 0, sizeof(m));
  m.magic = PROTO_MAGIC; m.type = type; m.ver = PROTO_VER;
  m.ch = ci;
  strncpy(m.name, nodeName, sizeof(m.name) - 1);
  m.linkMode = linkMode;
  m.spiMHz   = spiMHz;
  m.ident    = identifyOn;
  Chan &c = ch[ci];
  Surf &s = sf[surfIndexFor(ci)];
  m.px = c.panelsX; m.py = c.panelsY;
  m.serp = c.serp; m.right = c.right; m.below = c.below; m.rev = c.rev;
  m.bright = c.brightness;
  m.custom = c.custom;
  memset(m.ord, 0, sizeof(m.ord));         // zero the tail; only the first
  memcpy(m.ord, c.ord, c.nPanels);         // nPanels bytes are ever compared
  m.sizePx = (uint8_t)s.sizePx; m.modeSel = s.modeSel; m.speed = s.scrollMs;
  m.font = s.font; m.yOff = (int8_t)s.yOff;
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
static bool sameAsCurrent(const Msg &m) {
  if (m.ch > 1) return false;
  Chan &c = ch[m.ch];
  Surf &s = sf[surfIndexFor(m.ch)];
  return strncmp(nodeName, m.name, sizeof(nodeName) - 1) == 0
      && m.linkMode == linkMode && m.spiMHz == spiMHz
      && (bool)m.ident == identifyOn
      && m.px == c.panelsX && m.py == c.panelsY
      && (bool)m.serp == c.serp && (bool)m.right == c.right
      && (bool)m.below == c.below && (bool)m.rev == c.rev
      && m.bright == (uint8_t)c.brightness
      && (bool)m.custom == c.custom
      && memcmp(m.ord, c.ord, c.nPanels) == 0
      && m.sizePx == s.sizePx && m.modeSel == s.modeSel
      && m.font == s.font && m.yOff == s.yOff
      && (int)m.speed == s.scrollMs
      && strncmp(s.msg, m.text, sizeof(m.text) - 1) == 0;
}

static void applyState(const Msg &m) {
  if (m.ch > 1) return;
  if (sameAsCurrent(m)) return;           // nothing to do, do not disturb

  Chan &c = ch[m.ch];

  if (m.name[0]) { strncpy(nodeName, m.name, sizeof(nodeName) - 1);
                   nodeName[sizeof(nodeName) - 1] = 0; }

  // Node-level first: linkMode decides which surface this channel feeds,
  // so it must be settled before the surface fields are written.
  bool linkChanged = (m.linkMode != linkMode);
  if (m.linkMode <= 3) linkMode = m.linkMode;

  int newSpi = constrain((int)m.spiMHz, 1, 20);
  if (newSpi != spiMHz) { spiMHz = newSpi;
                          spiHz = (uint32_t)spiMHz * 1000000UL;
                          recomputeAllTiming(); }
  identifyOn = m.ident;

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
  const bool moveOnly = !gridChanged && !linkChanged && !identifyOn && s.scrolling
      && strncmp(s.msg, m.text, sizeof(m.text) - 1) == 0
      && m.sizePx == s.sizePx && m.modeSel == s.modeSel && m.font == s.font
      && (int)m.speed == s.scrollMs;
  strncpy(s.msg, m.text, sizeof(s.msg) - 1); s.msg[sizeof(s.msg) - 1] = 0;
  s.sizePx = m.sizePx;
  s.yOff   = clampY(m.yOff);
  s.modeSel  = constrain((int)m.modeSel, 0, 2);
  s.font     = constrain((int)m.font, 0, GFONT_COUNT - 1);
  s.scrollMs = constrain((int)m.speed, 10, 500);

  if (moveOnly) drawScrollFrame(s); else applyAll();
  saveDue = millis() + 30000;             // debounced flash write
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
      case 'n': { const char *t = str + 2; while (*t == ' ') t++;
                  if (*t) { strncpy(nodeName, t, sizeof(nodeName) - 1);
                            nodeName[sizeof(nodeName) - 1] = 0; settingsSave();
                            for (int i = 0; i < NCH; i++) sendTo(BCAST, MSG_ANNOUNCE, i); }
                  Serial.printf("[name %s]\n", nodeName); return; }
      case 'h': selCh = constrain(atoi(str + 2), 0, NCH - 1);
                Serial.printf("[editing channel %c]\n", 'A' + selCh); return;
      case 'l': linkMode = constrain(atoi(str + 2), 0, 3);
                relayout(); applyAll();
                Serial.printf("[link %d]\n", linkMode); return;
      case 'g': { int a = 1, b = 1;
                  if (sscanf(str + 2, "%d %d", &a, &b) >= 1) {
                    setGrid(c, a, b); relayout(); applyAll(); }
                  return; }
      case 'b': setBrightness(c, atoi(str + 2));
                if (linkMode) for (int i = 0; i < NCH; i++) setBrightness(ch[i], atoi(str + 2));
                Serial.printf("[bright %d]\n", (int)c.brightness); return;
      case 'v': s.scrollMs = constrain(atoi(str + 2), 10, 500); return;
      case 'f': spiMHz = constrain(atoi(str + 2), 1, 20);
                spiHz = (uint32_t)spiMHz * 1000000UL; recomputeAllTiming(); return;
      case 't': s.font = constrain(atoi(str + 2), 0, GFONT_COUNT - 1);
                if (identifyOn) applyAll(); else applySurf(s);
                Serial.printf("[font %d %s]\n", s.font, gf(s.font).name); return;
      case 'o': { int a = 0, b = 0;                                         // /o 3 5
                  if (sscanf(str + 2, "%d %d", &a, &b) == 2) {
                    if (swapModules(c, a - 1, b - 1)) applyAll();
                    else Serial.println(F("[order: no such panel]"));
                  } else { buildOrder(c); applyAll(); }
                  Serial.printf("[order %c%s]", 'A' + selCh, c.custom ? " custom" : " cable path");
                  for (int k = 0; k < c.nPanels; k++) Serial.printf(" %d", c.ord[k] + 1);
                  Serial.println();
                  return; }
      case 'i': identifyOn = !identifyOn; applyAll(); return;
      case 's': s.modeSel = (s.modeSel == 2) ? 0 : 2;
                if (identifyOn) applyAll(); else applySurf(s); return;
      case 'c': s.msg[0] = 0;
                if (identifyOn) applyAll(); else applySurf(s); return;
      case 'w': settingsSave(); return;
      case 'm': Serial.printf("[mac %s]\n", WiFi.macAddress().c_str()); return;
      default:  Serial.println(F("[/n NAME /h CH /l LINK /g X Y /b /v /f /t FONT /o A B /i /s /c /w /m]"));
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
static void chanBegin(int i) {
  Chan &c = ch[i];
  c.pin = &PINS[i];
  c.spi = (i == 0) ? &spiBus0 : &spiBus1;

  c.oePin      = c.pin->oe;              // DRAM copies for the ISR blank
  c.oeOffLevel = OE_ON_HIGH ? false : true;

  pinMode(c.pin->oe, OUTPUT);  pinMode(c.pin->a, OUTPUT);
  pinMode(c.pin->b, OUTPUT);   pinMode(c.pin->lat, OUTPUT);
  oeWrite(c, false);
  digitalWrite(c.pin->lat, LOW);

  c.spi->begin(c.pin->clk, -1, c.pin->data, -1);   // MISO -1: never claim an address pin

  const int driven[] = { c.pin->oe, c.pin->a, c.pin->b, c.pin->clk, c.pin->lat, c.pin->data };
  for (unsigned k = 0; k < sizeof(driven) / sizeof(driven[0]); k++)
    gpio_set_drive_capability((gpio_num_t)driven[k], GPIO_DRIVE_CAP_3);

  esp_timer_create_args_t a = {};
  a.callback = &scanCb;  a.arg = &c; a.dispatch_method = ESP_TIMER_TASK;
  a.name = (i == 0) ? "scanA" : "scanB";
  esp_timer_create(&a, &c.tScan);
  // The blank timer must not be queued behind the OTHER channel's scan
  // callback, so ask for ISR dispatch where the core offers it.
  //
  // ESP_TIMER_ISR only EXISTS as an enumerator when the core was compiled
  // with CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD. Arduino-ESP32 2.x
  // normally is not, and then the name does not compile at all:
  //     error: 'ESP_TIMER_ISR' was not declared in this scope
  // So the choice has to be made by the preprocessor - a runtime fallback
  // cannot rescue a symbol that never compiled. Task dispatch is a correct
  // fallback; it only allows a little brightness variation between the two
  // channels on long chains at low SPI clocks.
  esp_timer_create_args_t b = {};
  b.callback = &blankCb; b.arg = &c;
  b.name = (i == 0) ? "blankA" : "blankB";
  c.tBlank = nullptr;
#ifdef CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD
  b.dispatch_method = ESP_TIMER_ISR;
  if (esp_timer_create(&b, &c.tBlank) != ESP_OK || !c.tBlank) {
    b.dispatch_method = ESP_TIMER_TASK;      // accepted but refused at runtime
    c.tBlank = nullptr;
    esp_timer_create(&b, &c.tBlank);
    if (i == 0) Serial.println(F("[timer] blank runs in task context"));
  }
#else
  b.dispatch_method = ESP_TIMER_TASK;        // this core has no ISR dispatch
  esp_timer_create(&b, &c.tBlank);
  if (i == 0) Serial.println(F("[timer] blank runs in task context"));
#endif
}

void setup() {
  Serial.begin(115200);
  delay(300);

  for (int i = 0; i < NCH; i++) {
    ch[i].panelsX = ch[i].panelsY = 1;
    ch[i].brightness = 100;
    ch[i].serp = true;
    sf[i].sizePx = 0; sf[i].yOff = 0; sf[i].modeSel = 0; sf[i].scrollMs = 40; sf[i].font = 0;
  }
  strcpy(sf[0].msg, "A");
  strcpy(sf[1].msg, "B");

  for (int i = 0; i < NCH; i++) chanBegin(i);
  settingsLoad();
  for (int i = 0; i < NCH; i++) setGrid(ch[i], ch[i].panelsX, ch[i].panelsY);
  for (int i = 0; i < NCH; i++) applySavedOrder(i);
  relayout();
  applyAll();
  nowBegin();

  Serial.printf("\n=== P10 RECEIVER \"%s\" ===\n", nodeName);
  Serial.printf("mac      %s   (the transmitter finds this by itself)\n",
                WiFi.macAddress().c_str());
  for (int i = 0; i < NCH; i++)
    Serial.printf("channel %c  %d x %d panels = %d x %d px, phase %u us, frame %lu Hz\n",
                  'A' + i, ch[i].panelsX, ch[i].panelsY, ch[i].logW, ch[i].logH,
                  (unsigned)ch[i].phaseUs,
                  (unsigned long)(1000000UL / (ch[i].phaseUs * PHASES)));
  Serial.printf("link %d, SPI %lu Hz, ESP-NOW channel %d (follows the transmitter)\n",
                linkMode, (unsigned long)spiHz, radioCh);
  Serial.println("serial: type text, or /n NAME /h CH /l LINK /g X Y /b /v /f /t FONT /o A B /i /s /c /w /m");
}

void loop() {
  pollSerial();

  static RxItem it;
  while (rxQueue && xQueueReceive(rxQueue, &it, 0) == pdTRUE) handleRx(it);
  findTx();

  // Announce periodically. This is what lets the transmitter discover a
  // receiver switched on later, and re-adopt one that rebooted.
  if (millis() - lastAnnounce > 3000) {
    lastAnnounce = millis() - random(500);     // spread the boards apart
    const bool linked = haveTx && millis() - lastTxHeard < TX_SILENT_MS;
    for (int i = 0; i < NCH; i++) sendTo(linked ? txMac : BCAST, MSG_ANNOUNCE, i);
  }

  if (saveDue && millis() >= saveDue) { saveDue = 0; settingsSave(); }

  if (identifyOn) return;
  for (int i = 0; i < nSurf; i++) {
    Surf &s = sf[i];
    if (s.scrolling && millis() - s.lastScroll >= (uint32_t)s.scrollMs) {
      s.lastScroll = millis();
      stepScroll(s);
    }
  }
}
