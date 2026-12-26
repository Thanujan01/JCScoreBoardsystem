/* =====================================================================
   panel.h - the panels, the two kinds of board, and the shared types
   ---------------------------------------------------------------------
   One receiver sketch, two boards. The board picked in the Arduino IDE
   chooses the driver:

     ESP32 Dev Module     2 outputs (A, B)      driver_esp32.h
     ESP32S3 Dev Module   3 outputs (A, B, C)   driver_s3.h

   Everything else (radio, drawing, settings) is the same code. Each driver
   supplies: driverBegin, driverStart, driverLoop, driverDiag, drvPause,
   drvResume, drvDark, applyOutMap, setSpeed, setBrightness, rowPeriodUs.
   ===================================================================== */
#pragma once
#include <Arduino.h>
#include "esp_timer.h"
#include "driver/gpio.h"
#include "proto.h"

#if CONFIG_IDF_TARGET_ESP32S3
  #define NCH 3
#elif CONFIG_IDF_TARGET_ESP32
  #define NCH 2
#else
  #error "RX_panel runs on an ESP32 (2 outputs) or an ESP32-S3 (3 outputs)"
#endif

#define PANEL_W    32
#define PANEL_H    16
#define SCAN        4
#define PHASES          SCAN
#define ROWS_PER_PHASE  (PANEL_H / SCAN)

// Measured on your panel. Do not change without retesting.
#define OE_ON_HIGH          1
#define DATA_ON_LOW         1
#define ROWMAP_INTERLEAVED  1
#define SECTION_HIGH_FIRST  1
#define COLBLOCK_OUTER      1

struct Pins { uint8_t oe, a, b, clk, lat, data; };

// One channel: one chain of panels and everything the scan needs about it.
// The scan and its interrupts read only this (DRAM), never flash.
struct Chan {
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
  volatile int      brightness;    // 1..100
  volatile bool     scanEnabled;   // has buffers and may be scanned
  volatile uint32_t blankAt;       // when to switch OE off (brightness < 100)
  volatile bool     lit;           // OE is on and waiting for blankAt
#if CONFIG_IDF_TARGET_ESP32S3
  // pin masks of the socket this channel drives now
  uint32_t mOe, mA, mB, mClk, mLat, mData;
#else
  const Pins       *pin;
  class SPIClass   *spi;
  int               oePin;         // DRAM copy: PINS[] lives in flash
  volatile int      phase;
  volatile uint32_t phaseUs;
  volatile bool     scanBusy;      // set while a scan callback is running
  bool              timerRun;
  hw_timer_t       *hwt;           // the scan tick
  // How late the scan task started after its tick. Worst case since the last
  // report, in microseconds. This is what the eye sees as flicker.
  volatile uint32_t tickUs;
  volatile uint32_t lateMax;
#endif
};

// A surface is one logical picture that lands on one or more channels.
struct Place { Chan *c; int ox, oy; };

// A size is "px output rows for h source rows starting at source row top".
// The source window is the ink of the message (see sizeFor), so px is the
// height of the lit text itself, not of the font's line box.
// capT/capB are the font's capital-letter rows (-1 = none) and os is how many
// rows a round letter may overshoot them; see sizeFor() and sChar().
// sm is how many LEDs to thicken the strokes: bold for a font with no bold face.
// xT, ascT and tailB are the top of small letters (x), the top of tall ones (h)
// and the bottom of tails (p). Every letter is fitted to these lines.
struct Sz { int px, h, top, capT, capB, os, sm, xT, ascT, tailB; };

// A glyph is cut at its lines; cut k is source row s[k] and lands on LED row o[k].
struct Cuts { int n; int s[6], o[6]; };

// Where one glyph lands at a given size (see glyphGeom).
struct GGeom { int w, l, inkSrc, Lo, inkOut, adv; };

struct Surf {
  Place    pl[NCH];
  int      nPl;
  int      W, H;
  char     msg[200];
  int      sizePx, modeSel, msgPx;   // sizePx 0 = fit the surface
  Sz       sz;                       // how the message is drawn (see sizeFor)
  int      yOff;                     // rows moved from centre, + is down
  int      font;                     // index into GFONTS[]
  bool     bold;
  bool     scrolling;
  int      scrollX, scrollMs;
  uint32_t lastScroll;
  // A scrolling message, painted once: msgPx rows of stripRow bytes, stripW pixels
  // wide. Null when it is not scrolling, or when there was no memory for it.
  // stripOld: the message or its size changed, so it must be painted again.
  uint8_t *strip;
  bool     stripOld;
  int      stripRow, stripW;
  uint8_t *paint;                    // set while painting INTO a strip (see sPixel)
};

static Chan ch[NCH];
static int  spiMHz = 4;
static int  outSel = 0;            // row of OUT_MAPS: which socket each channel drives

/* ---------- one phase of one channel, in the order the panel wants ---------- */
static inline int IRAM_ATTR rowForSection(int p, int k) {
#if ROWMAP_INTERLEAVED
  return p + k * PHASES;
#else
  return p * ROWS_PER_PHASE + k;
#endif
}

static void IRAM_ATTR packPhase(const Chan &c, int p) {
  const uint8_t *src = c.fbShow;
  uint8_t *out = c.txbuf;
  const int bytesPhase = c.bytesPhase, bytesRow = c.bytesRow;
  for (int slot = 0; slot < bytesPhase; slot++) {
#if COLBLOCK_OUTER
    const int b = slot / ROWS_PER_PHASE;
    const int n = slot % ROWS_PER_PHASE;
#else
    const int n = slot / bytesRow;
    const int b = slot % bytesRow;
#endif
#if SECTION_HIGH_FIRST
    const int k = ROWS_PER_PHASE - 1 - n;
#else
    const int k = n;
#endif
    const uint8_t v = src[rowForSection(p, k) * bytesRow + b];
    out[slot] = DATA_ON_LOW ? (uint8_t)~v : v;
  }
}
