/* =====================================================================
   config.h - constants, pin map and shared types
   ---------------------------------------------------------------------
   P10 3-CHANNEL DISPLAY CONTROLLER  (ESP32-S3)

   Three independent HUB12 outputs (channel A, B, C), each driving one chain
   of P10 panels. Any of them can be used on its own, or joined into one
   bigger display (A+B, B+C, A+C or A+B+C) from the web page.

   This project is standalone: it shares no code or settings with the
   scoreboard sketches. The panel facts below were measured on the real
   panels in that project and are kept as they were.
   ===================================================================== */
#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "soc/soc.h"
#include "soc/gpio_reg.h"
#include "fonts.h"            // glyph tables, same folder

/* ---------- the dashboard network ---------- */
#define AP_SSID        "P10-3CH"
#define AP_PASS        "12345678"     // 8 characters or more, or "" for an open network
#define AP_WIFI_CH     6
#define AP_MAX_CLIENTS 4

/* ---------- panels ---------- */
#define NCH         3
#define MAX_PANELS  32            // per channel
#define PANEL_W     32
#define PANEL_H     16
#define SCAN        4
#define PHASES      SCAN
#define ROWS_PER_PHASE (PANEL_H / SCAN)

// Measured on the real panels. Do not change without retesting.
#define OE_ON_HIGH          1     // OE lights the panel when HIGH
#define DATA_ON_LOW         1     // the data line is inverted
#define ROWMAP_INTERLEAVED  1     // phase p lights rows p, p+4, p+8, p+12
#define SECTION_HIGH_FIRST  1     // highest row of a group goes first
#define COLBLOCK_OUTER      1     // 8 columns of a row, then the next row up

/* ---------- pins ----------
   Three physical outputs. Each has its own six lines, so a ribbon cable is
   never shared. Every pin is below GPIO32 (they are written with the fast
   GPIO set/clear registers) and none is a boot, USB, flash or PSRAM pin of
   an ESP32-S3-DevKitC (not used: 0 3 19 20 26-32 35-37 43-46).

   Which OUTPUT a channel drives can be changed on the web page ("Wiring"), so
   a ribbon plugged into the wrong socket needs no re-wiring.

        output     OE   A    B    CLK  LAT  DATA   (HUB12 pins 1 2 4 8 10 12)
        OUT1       4    5    6    7    15   16
        OUT2       17   18   8    9    10   11
        OUT3       1    2    12   13   14   21
   Ground: any GND pin of the board to HUB12 pin 3 (and the other odd pins).     */
struct Pins6 { uint8_t oe, a, b, clk, lat, data; };
static const Pins6 OUT_PINS[NCH] = {
  {  4,  5,  6,  7, 15, 16 },
  { 17, 18,  8,  9, 10, 11 },
  {  1,  2, 12, 13, 14, 21 },
};

/* ---------- types ----------
   All types live here, above every function: the Arduino builder inserts
   generated prototypes before the first function definition.            */

// One channel: one chain of panels and everything the scan needs about it.
// The scan task and the blank interrupt only touch DRAM (never flash).
struct Chan {
  int panelsX, panelsY, nPanels;
  int bytesRow, bytesPhase;
  int logW, logH;
  bool serp, right, below, rev;      // cable path, only BUILDS ord[]
  bool custom;                       // ord[] was edited by hand
  uint8_t ord[MAX_PANELS];           // grid cell -> chain position (a permutation)
  uint8_t *bufA, *bufB, *txbuf;
  uint8_t *volatile fbShow;          // the frame being scanned
  uint8_t *fbDraw;                   // the frame being drawn
  int  brightness;                   // 1..100
  volatile bool enabled;             // has buffers and may be scanned
  // pin masks of the physical output this channel currently drives
  uint32_t mOe, mA, mB, mClk, mLat, mData;
  volatile uint32_t blankAt;         // when to switch OE off (brightness < 100)
  volatile bool     lit;
};

struct Place { Chan *c; int ox, oy; };

// A size is "px output rows for h source rows starting at source row top".
struct Sz { int px, h, top, capT, capB, os; };

// Where one glyph lands at a given size.
struct GGeom { int w, l, inkSrc, Lo, inkOut, adv; };

// A surface is one picture: one channel, or several joined.
struct Surf {
  Place    pl[NCH];
  int      nPl;
  uint8_t  mask;                     // which channels (bit 0 = A)
  int      W, H;
  char     msg[200];
  int      sizePx, modeSel, msgPx;   // sizePx 0 = fit the surface
  int      msgTop, msgH;
  int      msgCapT, msgCapB, msgOs;
  int      yOff;                     // rows from centre, + is down
  int      font;
  bool     scrolling;
  int      scrollX, scrollMs;
  uint32_t lastScroll;
};

/* ---------- globals ---------- */
static Chan ch[NCH];
static Surf sf[NCH];
static int  nSurf     = 1;
static int  surfSlot[NCH] = { 0, 1, 2 };   // display number -> its entry in sf[], see relayout()
static int  layoutSel = 0;   // 0 A|B|C  1 A+B|C  2 A|B+C  3 A+C|B  4 A+B+C
static int  joinDir   = 0;   // 0 side by side, 1 stacked, 2 mirror
static int  testMode  = 0;   // 0 off, 1 identify panels, 2 all on, 3 panel edges
static int  clkLevel  = 3;   // 1 slowest .. 5 fastest
static int  outMap[NCH] = { 0, 1, 2 };   // channel -> physical output

// Groups of channels per layout (bit 0 = A, 1 = B, 2 = C), 0 ends the list.
static const uint8_t LAYOUT_MASKS[5][3] = {
  { 1, 2, 4 }, { 3, 4, 0 }, { 1, 6, 0 }, { 5, 2, 0 }, { 7, 0, 0 },
};

static inline Surf &surfAt(int i) { return sf[surfSlot[i]]; }

static const int GAP_PX = 10;       // smallest gap between two copies of a scrolling message
static inline int clampY(long v) { return v < -127 ? -127 : (v > 127 ? 127 : (int)v); }
