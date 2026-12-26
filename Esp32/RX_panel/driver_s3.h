/* =====================================================================
   driver_s3.h - ESP32-S3: THREE outputs, shifted at the same time
   ---------------------------------------------------------------------
   From the P10 3-channel project (Esp32/ESP32 S3 3 channel).

   All three chains are shifted together: each bit step sets the three data
   lines, then pulses the three clocks with one register write, so three
   chains cost the time of one. They share one phase and one latch moment, so
   a display made of joined channels never shows a seam.

   Chains of different length share one stream. The longest sets its length;
   a shorter chain gets padding FIRST, which falls off its far end.

   A hardware timer ticks every row period and wakes the scan task on core 1
   at priority 20, above loop(). Wi-Fi is on core 0.

   WIRING (HUB12 pins)
                 OE 1   A 2    B 4    CLK 8  LAT 10  DATA 12  GND 3
     socket 1    GPIO4  GPIO5  GPIO6  GPIO7  GPIO15  GPIO16   GND
     socket 2    GPIO17 GPIO18 GPIO8  GPIO9  GPIO10  GPIO11   GND
     socket 3    GPIO1  GPIO2  GPIO12 GPIO13 GPIO14  GPIO21   GND
   Channel A drives socket 1, B socket 2, C socket 3, unless changed on the
   dashboard. Every pin must be below GPIO32 (fast set/clear registers) and
   none is a boot, USB, flash or PSRAM pin.
   ===================================================================== */
#pragma once
#include "panel.h"
#include "soc/soc.h"
#include "soc/gpio_reg.h"

static const Pins PINS[NCH] = {
  {  4,  5,  6,  7, 15, 16 },
  { 17, 18,  8,  9, 10, 11 },
  {  1,  2, 12, 13, 14, 21 },
};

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
static volatile int      g_nops    = 4;       // extra delay per clock edge, see setSpeed()
static volatile uint32_t g_tickUs  = 0, g_lateMax = 0;
static bool              g_ticking = false, g_blankOn = false;
static hw_timer_t       *tickTimer  = nullptr;
static hw_timer_t       *blankTimer = nullptr;
static TaskHandle_t      scanTaskH  = nullptr;

/* ---------- the scan (core 1, DRAM and IRAM only) ---------- */
static void IRAM_ATTR scanWork() {
  const uint32_t t0 = (uint32_t)esp_timer_get_time();
  // Claim busy BEFORE reading scanEnabled: drvPause() clears it and then waits
  // for busy, so a buffer in use here can never be freed.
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
    if (!k.scanEnabled || !k.fbShow || !k.txbuf) continue;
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

    // Blank, latch, address, light: all channels at the same moment. "lit" is
    // cleared first so blankIsr() cannot act on the previous row's deadline.
    for (int c = 0; c < NCH; c++) if (nb[c]) ch[c].lit = false;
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
      if (!nb[c] || ch[c].brightness >= 100) continue;
      ch[c].blankAt = now + (on95 * (uint32_t)ch[c].brightness) / 100u;
      ch[c].lit = true;
    }
  }

  g_phase = (p + 1) % PHASES;
  // The SHORTEST scan is the true cost of the work. The longest may include a
  // flash write that paused this core, and would slow the refresh for a second.
  const uint32_t work = (uint32_t)esp_timer_get_time() - t0;
  if (N > 0 && (g_workUs == 0 || work < g_workUs)) g_workUs = work;
  g_busy = false;
}

static void IRAM_ATTR scanTask(void *) {
  for (;;) {
    uint32_t bits = 0;
    xTaskNotifyWait(0, 0xFFFFFFFFu, &bits, portMAX_DELAY);
    const uint32_t late = (uint32_t)esp_timer_get_time() - g_tickUs;
    if (late > g_lateMax && late < 1000000UL) g_lateMax = late;
    scanWork();
  }
}

static void IRAM_ATTR tickIsr() {
  g_tickUs = (uint32_t)esp_timer_get_time();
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

/* ---------- timers: the Arduino functions changed in ESP32 core 3.0 ---------- */
#if ESP_ARDUINO_VERSION_MAJOR >= 3
static hw_timer_t *timerMake(int, void (*isr)()) {
  hw_timer_t *t = timerBegin(1000000);
  timerStop(t);
  timerAttachInterrupt(t, isr);
  return t;
}
static void timerPeriod(hw_timer_t *t, uint32_t us) { timerAlarm(t, us, true, 0); }
static void timerGo(hw_timer_t *t)                  { timerWrite(t, 0); timerStart(t); }
static void timerHalt(hw_timer_t *t)                { timerStop(t); }
#else
static hw_timer_t *timerMake(int num, void (*isr)()) {
  hw_timer_t *t = timerBegin(num, 80, true);       // 80 MHz / 80 = 1 MHz
  timerAttachInterrupt(t, isr, false);
  return t;
}
static void timerPeriod(hw_timer_t *t, uint32_t us) { timerAlarmWrite(t, us, true); }
static void timerGo(hw_timer_t *t)                  { timerWrite(t, 0); timerAlarmEnable(t); }
static void timerHalt(hw_timer_t *t)                { timerAlarmDisable(t); }
#endif

// About once a second. The row period follows the measured work, so a longer
// chain or a slower clock can never starve itself.
static void phaseAdapt() {
  const uint32_t w = g_workUs;
  g_workUs = 0;
  if (!w || !g_ticking) return;
  uint32_t want = (w * 135u) / 100u + 250u;
  if (want < 1500) want = 1500;
  const uint32_t cur = g_phaseUs;
  if (want > cur || want < (cur * 7u) / 10u) {
    g_phaseUs = want;
    timerPeriod(tickTimer, want);
    timerWrite(tickTimer, 0);          // never leave the counter past a shorter alarm
  }
}

/* ---------- what the sketch calls ---------- */
// The dashboard's clock setting is 1..20 MHz. Here the clock is made in
// software with five steps; 4, the default, is the middle one.
static void setSpeed(int mhz) {
  spiMHz = constrain(mhz, 1, 20);
  g_nops = spiMHz <= 2 ? 16 : spiMHz == 3 ? 8 : spiMHz <= 6 ? 4 : spiMHz <= 10 ? 2 : 0;
}

// The 20 kHz blank interrupt only runs while some channel is dimmed.
static void setBrightness(Chan &c, int percent) {
  c.brightness = constrain(percent, 1, 100);
  bool any = false;
  for (int i = 0; i < NCH; i++) if (ch[i].brightness < 100) any = true;
  if (any && !g_blankOn)      { g_blankOn = true;  timerGo(blankTimer); }
  else if (!any && g_blankOn) { g_blankOn = false; timerHalt(blankTimer); }
}

static uint32_t rowPeriodUs(int) { return g_phaseUs; }

static void drvDark(Chan &c) { c.lit = false; REG_WRITE(OE_OFF_REG, c.mOe); }

// Stops scanning this channel and waits until no scan is using its buffers.
static void drvPause(Chan &c) {
  c.scanEnabled = false;
  __sync_synchronize();
  for (int w = 0; w < 500 && g_busy; w++) delay(1);
  drvDark(c);
}
static void drvResume(Chan &c) { __sync_synchronize(); c.scanEnabled = true; }

static void pinsSafe(const Pins &p) {
  const uint8_t all[6] = { p.oe, p.a, p.b, p.clk, p.lat, p.data };
  for (int i = 0; i < 6; i++) {
    pinMode(all[i], OUTPUT);
    gpio_set_drive_capability((gpio_num_t)all[i], GPIO_DRIVE_CAP_3);
    digitalWrite(all[i], LOW);
  }
  digitalWrite(p.oe, OE_ON_HIGH ? LOW : HIGH);         // panel dark
}

// Which socket each channel drives. Scanning stops while the pins move, and
// every output goes dark first.
static void applyOutMap(int sel) {
  if (sel < 0 || sel >= outMapCount(NCH)) return;
  bool was[NCH];
  for (int c = 0; c < NCH; c++) { was[c] = ch[c].scanEnabled; ch[c].scanEnabled = false; }
  __sync_synchronize();
  for (int w = 0; w < 500 && g_busy; w++) delay(1);
  for (int o = 0; o < NCH; o++) pinsSafe(PINS[o]);
  for (int c = 0; c < NCH; c++) {
    const Pins &p = PINS[OUT_MAPS[sel][c]];
    ch[c].mOe = 1UL << p.oe;   ch[c].mA = 1UL << p.a;     ch[c].mB = 1UL << p.b;
    ch[c].mClk = 1UL << p.clk; ch[c].mLat = 1UL << p.lat; ch[c].mData = 1UL << p.data;
    ch[c].lit = false;
  }
  outSel = sel;
  __sync_synchronize();
  for (int c = 0; c < NCH; c++) ch[c].scanEnabled = was[c];
}

static void driverBegin() {
  applyOutMap(0);                                      // pins dark
  xTaskCreatePinnedToCore(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1);
  tickTimer  = timerMake(0, tickIsr);
  blankTimer = timerMake(1, blankIsr);
  timerPeriod(blankTimer, 50);                         // 20 kHz
}

static void driverStart() {                            // every grid is set: start scanning
  timerPeriod(tickTimer, g_phaseUs);
  timerGo(tickTimer);
  g_ticking = true;
}

static void driverDiag() {
  Serial.printf("[scan] period %u us, worst start delay %u us since last look\n",
                (unsigned)g_phaseUs, (unsigned)g_lateMax);
  g_lateMax = 0;
}

static void driverLoop() {
  static uint32_t lastAdapt = 0, lastWatch = 0;
  const uint32_t now = millis();
  if (now - lastAdapt > 1000) { lastAdapt = now; phaseAdapt(); }
  if (now - lastWatch > 10000) {
    lastWatch = now;
    if (g_lateMax > g_phaseUs / 3)
      Serial.printf("[scan] a row started %u us late (period %u us): that is visible as flicker\n",
                    (unsigned)g_lateMax, (unsigned)g_phaseUs);
    g_lateMax = 0;
  }
}
