/* =====================================================================
   driver.h - the panel driver: framebuffers, panel order, and the scan
   ---------------------------------------------------------------------
   HOW THE THREE CHANNELS ARE SCANNED
   All three chains are shifted AT THE SAME TIME. Each bit step sets the three
   data lines, then pulses the three clock lines with one register write, so
   three chains cost the time of one. They also share one phase counter and one
   latch moment, so a display made of two or three joined channels is always
   in step, with no seam.

   Chains of different length share one stream: the longest chain sets its
   length and a shorter chain gets padding FIRST. Bits clocked in first travel
   furthest, and the padding simply falls off the far end of the short chain,
   so its real data ends up where it belongs.

   WHAT RUNS WHERE
     core 1  scan task (priority 20) woken by a hardware timer every row period.
             Nothing else runs there, so Wi-Fi traffic and drawing on core 0
             cannot make a row late. A flash write is the exception: the ESP32
             pauses BOTH cores for it, so saving can hold one row for a moment.
     core 0  Wi-Fi, the web page, drawing text (see P10_3ch.ino).
   Brightness below 100% blanks OE early, from a 20 kHz timer interrupt.
   ===================================================================== */
#pragma once
#include "config.h"
#include "esp_timer.h"
#include "driver/gpio.h"

#if OE_ON_HIGH
  #define OE_ON_REG   GPIO_OUT_W1TS_REG
  #define OE_OFF_REG  GPIO_OUT_W1TC_REG
#else
  #define OE_ON_REG   GPIO_OUT_W1TC_REG
  #define OE_OFF_REG  GPIO_OUT_W1TS_REG
#endif

static volatile bool     g_busy    = false;   // a scan is running
static volatile int      g_phase   = 0;
static volatile uint32_t g_phaseUs = 3000;    // row period, adapted to the work (phaseAdapt)
static volatile uint32_t g_workUs  = 0;       // shortest scan since last look, 0 = none yet
static volatile int      g_nops    = 4;       // extra delay per clock edge, see setClkLevel()
static bool              g_blankOn = false;
static hw_timer_t       *tickTimer  = nullptr;
static hw_timer_t       *blankTimer = nullptr;
static TaskHandle_t      scanTaskH  = nullptr;

/* =====================================================================
   1. PANEL ORDER  (which physical panel is which position in the chain)
   ===================================================================== */
static int pathToModule(const Chan &c, int gx, int gy) {
  int row = c.below ? (c.panelsY - 1 - gy) : gy;
  int col = c.right ? (c.panelsX - 1 - gx) : gx;
  if (c.serp && (row & 1)) col = c.panelsX - 1 - col;
  int pos = row * c.panelsX + col;             // 0 = nearest the board
  return c.rev ? pos : (c.nPanels - 1 - pos);
}

static void buildOrder(Chan &c) {
  for (int gy = 0; gy < c.panelsY; gy++)
    for (int gx = 0; gx < c.panelsX; gx++)
      c.ord[gy * c.panelsX + gx] = (uint8_t)pathToModule(c, gx, gy);
  c.custom = false;
}

// Must be a permutation of 0..n-1: anything else would write outside the
// framebuffer. Every path that can set a table checks this first.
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
  if (i < 0 || i >= c.nPanels) return 0;
  return c.ord[i];
}

// Exchange where two panel NUMBERS sit in the grid (1-based on the page).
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

/* =====================================================================
   2. CHANNEL DRAWING  (a channel's own pixels, grid mapping included)
   ===================================================================== */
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
  if (!c.fbDraw) return;
  memset(c.fbDraw, on ? 0xFF : 0x00, (size_t)PANEL_H * c.bytesRow);
}

// One pointer store, so the scan always sees a complete frame. There is no
// copy-forward: every draw path clears first.
static void chanPresent(Chan &c) {
  if (!c.fbDraw) return;
  uint8_t *t = c.fbShow;
  c.fbShow = c.fbDraw;
  c.fbDraw = t;
}

/* =====================================================================
   3. THE SCAN  (runs on core 1, DRAM and IRAM only)
   ===================================================================== */
static inline int IRAM_ATTR rowForSection(int p, int k) {
#if ROWMAP_INTERLEAVED
  return p + k * PHASES;
#else
  return p * ROWS_PER_PHASE + k;
#endif
}

// Packs one phase of one channel into its stream: for each column byte,
// the four rows of the section, highest first.
static void IRAM_ATTR packPhase(const Chan &k, int p) {
  const uint8_t *src = k.fbShow;
  const int br = k.bytesRow, bp = k.bytesPhase;
  uint8_t *out = k.txbuf;
  for (int slot = 0; slot < bp; slot++) {
#if COLBLOCK_OUTER
    const int b = slot / ROWS_PER_PHASE;
    const int n = slot % ROWS_PER_PHASE;
#else
    const int n = slot / br;
    const int b = slot % br;
#endif
#if SECTION_HIGH_FIRST
    const int kk = ROWS_PER_PHASE - 1 - n;
#else
    const int kk = n;
#endif
    const uint8_t v = src[rowForSection(p, kk) * br + b];
    out[slot] = DATA_ON_LOW ? (uint8_t)~v : v;
  }
}

static void IRAM_ATTR scanWork() {
  const uint32_t t0 = (uint32_t)esp_timer_get_time();
  // Claim busy BEFORE reading "enabled": setGrid() clears enabled and then
  // waits for busy, so it can never free a buffer this scan is using.
  g_busy = true;
  __sync_synchronize();
  const int p = g_phase;

  const uint8_t *tx[NCH];
  int      nb[NCH];
  uint32_t dm[NCH];
  uint32_t clkAll = 0, latAll = 0, oeAll = 0, dataAll = 0;
  int N = 0;
  for (int c = 0; c < NCH; c++) {
    const Chan &k = ch[c];
    nb[c] = 0; dm[c] = 0; tx[c] = nullptr;
    if (!k.enabled || !k.fbShow || !k.txbuf) continue;
    packPhase(k, p);
    nb[c] = k.bytesPhase; tx[c] = k.txbuf; dm[c] = k.mData;
    clkAll |= k.mClk; latAll |= k.mLat; oeAll |= k.mOe; dataAll |= k.mData;
    if (k.bytesPhase > N) N = k.bytesPhase;
  }

  if (N > 0) {
    const int off0 = N - nb[0], off1 = N - nb[1], off2 = N - nb[2];
    const uint8_t *t0p = tx[0], *t1p = tx[1], *t2p = tx[2];
    const uint32_t m0 = dm[0], m1 = dm[1], m2 = dm[2];
    const int nops = g_nops;

    for (int j = 0; j < N; j++) {
      uint8_t v0 = (t0p && j >= off0) ? t0p[j - off0] : 0xFF;
      uint8_t v1 = (t1p && j >= off1) ? t1p[j - off1] : 0xFF;
      uint8_t v2 = (t2p && j >= off2) ? t2p[j - off2] : 0xFF;
      for (int bit = 0; bit < 8; bit++) {
        uint32_t d = 0;
        if (v0 & 0x80) d |= m0;
        if (v1 & 0x80) d |= m1;
        if (v2 & 0x80) d |= m2;
        v0 = (uint8_t)(v0 << 1); v1 = (uint8_t)(v1 << 1); v2 = (uint8_t)(v2 << 1);
        REG_WRITE(GPIO_OUT_W1TS_REG, d);                 // data lines high where the bit is 1
        REG_WRITE(GPIO_OUT_W1TC_REG, dataAll & ~d);      // and low where it is 0
        REG_WRITE(GPIO_OUT_W1TS_REG, clkAll);            // rising edge: the panels take the bit
        for (int n = 0; n < nops; n++) __asm__ __volatile__("nop");
        REG_WRITE(GPIO_OUT_W1TC_REG, clkAll);
        for (int n = 0; n < nops; n++) __asm__ __volatile__("nop");
      }
    }

    // Blank, latch, address, light: all channels at the same moment.
    REG_WRITE(OE_OFF_REG, oeAll);
    REG_WRITE(GPIO_OUT_W1TS_REG, latAll);
    for (int n = 0; n < 6; n++) __asm__ __volatile__("nop");
    REG_WRITE(GPIO_OUT_W1TC_REG, latAll);
    uint32_t aSet = 0, aClr = 0;
    for (int c = 0; c < NCH; c++) {
      if (!nb[c]) continue;
      if (p & 1) aSet |= ch[c].mA; else aClr |= ch[c].mA;
      if (p & 2) aSet |= ch[c].mB; else aClr |= ch[c].mB;
    }
    REG_WRITE(GPIO_OUT_W1TS_REG, aSet);
    REG_WRITE(GPIO_OUT_W1TC_REG, aClr);
    REG_WRITE(OE_ON_REG, oeAll);

    // A row below full brightness is switched off early by blankIsr().
    const uint32_t now = (uint32_t)esp_timer_get_time();
    const uint32_t on95 = (g_phaseUs * 95u) / 100u;
    for (int c = 0; c < NCH; c++) {
      if (!nb[c]) continue;
      Chan &k = ch[c];
      if (k.brightness < 100) { k.blankAt = now + (on95 * (uint32_t)k.brightness) / 100u; k.lit = true; }
      else                    { k.lit = false; }
    }
  }

  g_phase = (p + 1) % PHASES;
  // The SHORTEST scan is the true cost of the work. The longest one may include a
  // flash write that paused this core, and would slow the refresh for a second.
  const uint32_t work = (uint32_t)esp_timer_get_time() - t0;
  if (N > 0 && (g_workUs == 0 || work < g_workUs)) g_workUs = work;
  g_busy = false;
}

static void IRAM_ATTR scanTask(void *) {
  for (;;) {
    uint32_t bits = 0;
    xTaskNotifyWait(0, 0xFFFFFFFFu, &bits, portMAX_DELAY);
    scanWork();
  }
}

static void IRAM_ATTR tickIsr() {
  BaseType_t woken = pdFALSE;
  xTaskNotifyFromISR(scanTaskH, 1, eSetBits, &woken);
  if (woken == pdTRUE) portYIELD_FROM_ISR();
}

static void IRAM_ATTR blankIsr() {
  const uint32_t now = (uint32_t)esp_timer_get_time();
  for (int c = 0; c < NCH; c++) {
    Chan &k = ch[c];
    if (k.lit && (int32_t)(now - k.blankAt) >= 0) {
      REG_WRITE(OE_OFF_REG, k.mOe);
      k.lit = false;
    }
  }
}

/* =====================================================================
   4. TIMING
   ===================================================================== */
// The Arduino timer functions changed in ESP32 core 3.0. These four hide the
// difference. Both timers count at 1 MHz, so every period is in microseconds.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
static hw_timer_t *timerMake(int, void (*isr)()) {
  hw_timer_t *t = timerBegin(1000000);
  timerStop(t);
  timerAttachInterrupt(t, isr);
  return t;
}
static void timerPeriod(hw_timer_t *t, uint32_t us) { timerAlarm(t, us, true, 0); }
static void timerRun(hw_timer_t *t)                 { timerWrite(t, 0); timerStart(t); }
static void timerHalt(hw_timer_t *t)                { timerStop(t); }
#else
static hw_timer_t *timerMake(int num, void (*isr)()) {
  hw_timer_t *t = timerBegin(num, 80, true);       // 80 MHz / 80 = 1 MHz
  timerAttachInterrupt(t, isr, false);
  return t;
}
static void timerPeriod(hw_timer_t *t, uint32_t us) { timerAlarmWrite(t, us, true); }
static void timerRun(hw_timer_t *t)                 { timerWrite(t, 0); timerAlarmEnable(t); }
static void timerHalt(hw_timer_t *t)                { timerAlarmDisable(t); }
#endif

static void tickStart() {
  timerPeriod(tickTimer, g_phaseUs);
  timerRun(tickTimer);
}

// Level 1 (slowest, safest on a long ribbon) .. 5 (fastest).
static void setClkLevel(int level) {
  static const int NOPS[5] = { 16, 8, 4, 2, 0 };
  clkLevel = constrain(level, 1, 5);
  g_nops = NOPS[clkLevel - 1];
}

// Runs about once a second on core 0. The row period follows the measured work,
// so a longer chain or a slower clock can never starve itself.
static void phaseAdapt() {
  const uint32_t w = g_workUs;
  g_workUs = 0;
  if (!w) return;
  uint32_t want = (w * 135u) / 100u + 250u;
  if (want < 1500) want = 1500;
  const uint32_t cur = g_phaseUs;
  if (want > cur || want < (cur * 7u) / 10u) {
    g_phaseUs = want;
    timerPeriod(tickTimer, want);
  }
}

// The 20 kHz blank interrupt only runs while some channel is below full brightness.
static void blankTimerUpdate() {
  bool any = false;
  for (int c = 0; c < NCH; c++) if (ch[c].brightness < 100) any = true;
  if (any && !g_blankOn) {
    timerRun(blankTimer);
    g_blankOn = true;
  } else if (!any && g_blankOn) {
    timerHalt(blankTimer);
    g_blankOn = false;
    for (int c = 0; c < NCH; c++) ch[c].lit = false;
  }
}

static inline unsigned frameHz() {
  const uint32_t pu = g_phaseUs ? g_phaseUs : 1;
  return (unsigned)(1000000UL / (pu * PHASES));
}

/* =====================================================================
   5. PINS AND OUTPUT MAPPING
   ===================================================================== */
static void pinsSafe(int out) {
  const Pins6 &p = OUT_PINS[out];
  const uint8_t all[6] = { p.oe, p.a, p.b, p.clk, p.lat, p.data };
  for (int i = 0; i < 6; i++) {
    pinMode(all[i], OUTPUT);
    gpio_set_drive_capability((gpio_num_t)all[i], GPIO_DRIVE_CAP_3);
    digitalWrite(all[i], LOW);
  }
  digitalWrite(p.oe, OE_ON_HIGH ? LOW : HIGH);         // panel dark
}

// Which physical output each channel drives. Scanning stops while the masks
// change, and every output goes dark first.
static void applyOutMap() {
  bool was[NCH];
  for (int c = 0; c < NCH; c++) { was[c] = ch[c].enabled; ch[c].enabled = false; }
  __sync_synchronize();
  for (int w = 0; w < 500 && g_busy; w++) delay(1);
  for (int o = 0; o < NCH; o++) pinsSafe(o);
  for (int c = 0; c < NCH; c++) {
    const Pins6 &p = OUT_PINS[outMap[c]];
    ch[c].mOe = 1UL << p.oe;   ch[c].mA = 1UL << p.a;   ch[c].mB = 1UL << p.b;
    ch[c].mClk = 1UL << p.clk; ch[c].mLat = 1UL << p.lat; ch[c].mData = 1UL << p.data;
    ch[c].lit = false;
  }
  for (int c = 0; c < NCH; c++) ch[c].enabled = was[c];
}

// Accepts only a permutation of 0..2.
static bool outMapValid(const int *m) {
  bool seen[NCH] = { false, false, false };
  for (int i = 0; i < NCH; i++) {
    if (m[i] < 0 || m[i] >= NCH || seen[m[i]]) return false;
    seen[m[i]] = true;
  }
  return true;
}

/* =====================================================================
   6. GEOMETRY AND BUFFERS
   ===================================================================== */
// Sets a channel's grid. Scanning of all channels pauses for the moment it
// takes to swap buffers. Returns false (and leaves the channel dark) if there
// is no memory.
static bool setGrid(Chan &c, int px, int py) {
  if (px < 1 || py < 1 || px > MAX_PANELS || py > MAX_PANELS || px * py > MAX_PANELS) return false;
  c.enabled = false;
  __sync_synchronize();
  for (int w = 0; w < 500 && g_busy; w++) delay(1);
  REG_WRITE(OE_OFF_REG, c.mOe);
  c.lit = false;

  c.panelsX = px; c.panelsY = py;
  c.nPanels = px * py;
  c.bytesRow   = (PANEL_W * c.nPanels) / 8;
  c.bytesPhase = c.bytesRow * ROWS_PER_PHASE;
  c.logW = PANEL_W * px;
  c.logH = PANEL_H * py;
  buildOrder(c);

  free(c.bufA); free(c.bufB); free(c.txbuf);
  const size_t fbBytes = (size_t)PANEL_H * c.bytesRow;
  c.bufA  = (uint8_t *)calloc(1, fbBytes);
  c.bufB  = (uint8_t *)calloc(1, fbBytes);
  c.txbuf = (uint8_t *)calloc(1, c.bytesPhase);
  if (!c.bufA || !c.bufB || !c.txbuf) {
    free(c.bufA); free(c.bufB); free(c.txbuf);
    c.bufA = c.bufB = c.txbuf = nullptr;
    c.fbShow = c.fbDraw = nullptr;
    c.enabled = false;
    Serial.println(F("!! out of memory for a channel: it stays dark"));
    return false;
  }
  c.fbShow = c.bufA; c.fbDraw = c.bufB;
  c.enabled = true;
  return true;
}

// One-time start: pins, scan task and the two timers.
static void driverBegin() {
  for (int c = 0; c < NCH; c++) {
    memset(&ch[c], 0, sizeof(Chan));
    ch[c].brightness = 100;
    ch[c].serp = true;
    ch[c].panelsX = ch[c].panelsY = ch[c].nPanels = 1;
  }
  applyOutMap();
  xTaskCreatePinnedToCore(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1);
  tickTimer  = timerMake(0, tickIsr);
  blankTimer = timerMake(1, blankIsr);
  timerPeriod(blankTimer, 50);                        // 20 kHz
}
