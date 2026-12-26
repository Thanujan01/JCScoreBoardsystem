/* =====================================================================
   driver_esp32.h - ESP32 Dev Module: TWO outputs, one SPI bus each
   ---------------------------------------------------------------------
                 CHANNEL A                 CHANNEL B
     OE   pin 1       GPIO22                  GPIO26
     A    pin 2       GPIO32                  GPIO27
     B    pin 4       GPIO33                  GPIO21
     CLK  pin 8       GPIO18  (VSPI)          GPIO14  (HSPI)
     LAT  pin 10      GPIO4                   GPIO25
     DR   pin 12      GPIO23  (VSPI)          GPIO13  (HSPI)
     GND  pin 3       GND                     GND
   GPIO14 pulses briefly at power-up, so channel B may flash for a moment
   while booting. That is harmless.

   Needs ESP32 core 2.0.x (the hardware timer functions changed in 3.0).

   WHY THE TICK IS A HARDWARE TIMER AND THE SCAN A CORE 1 TASK
   Every row is lit until the next row is latched, so the time a row stays lit
   is the gap between two scan callbacks. If one callback starts late, one row
   is lit longer and the next one shorter: a visible shimmer.

   The scan used to be an esp_timer callback. On this core esp_timer runs one
   task, pinned to core 0, which is also where the Wi-Fi driver and the ESP-NOW
   callbacks run, and the Wi-Fi task outranks it. Every radio event could push
   the scan back by hundreds of microseconds, on a row period of about 1200.

   Now a hardware timer ticks at exactly the row period and its interrupt only
   wakes a task. That task runs on core 1, away from Wi-Fi, at a priority above
   the Arduino loop(), so it starts within a few microseconds of the tick.
   Drawing in loop() is unaffected: the frame is double buffered.

   Dimming had the same fault: OE was switched off early by an esp_timer on
   core 0. It is now a 20 kHz hardware interrupt, as on the 3-output board, and
   it runs only while a channel is below 100%.
   ===================================================================== */
#pragma once
#include <SPI.h>
#include "panel.h"
#include "soc/gpio_struct.h"   // direct OE register writes from an ISR

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  #error "The 2-output board needs ESP32 core 2.0.x (Boards Manager: 2.0.17)"
#endif

static const Pins PINS[NCH] = {
  { 22, 32, 33, 18,  4, 23 },  // channel A  (VSPI: clk 18, data 23)
  { 26, 27, 21, 14, 25, 13 },  // channel B  (HSPI: clk 14, data 13)
};
#define SPI_EDGE_MODE SPI_MODE0

static SPIClass spiBus0(VSPI), spiBus1(HSPI);
static volatile uint32_t spiHz = 4000000UL;
static hw_timer_t  *blankTimer = nullptr;
static bool         blankOn = false;
static TaskHandle_t scanTaskH = nullptr;

static inline void oeWrite(Chan &c, bool on) {
  digitalWrite(c.pin->oe, (on == (bool)OE_ON_HIGH) ? HIGH : LOW);
}

// Drive OE to its off level with the GPIO registers, so it is safe in an ISR.
static inline void IRAM_ATTR oeOffFast(int pin) {
#if OE_ON_HIGH
  if (pin < 32) GPIO.out_w1tc = (1u << pin);
  else          GPIO.out1_w1tc.val = (1u << (pin - 32));
#else
  if (pin < 32) GPIO.out_w1ts = (1u << pin);
  else          GPIO.out1_w1ts.val = (1u << (pin - 32));
#endif
}

static void IRAM_ATTR blankIsr() {
  const uint32_t now = (uint32_t)esp_timer_get_time();
  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i];
    if (c.lit && (int32_t)(now - c.blankAt) >= 0) { oeOffFast(c.oePin); c.lit = false; }
  }
}

static void IRAM_ATTR tickIsr(int i) {
  ch[i].tickUs = (uint32_t)esp_timer_get_time();
  BaseType_t woken = pdFALSE;
  xTaskNotifyFromISR(scanTaskH, 1u << i, eSetBits, &woken);
  if (woken == pdTRUE) portYIELD_FROM_ISR();
}
static void IRAM_ATTR tickIsrA() { tickIsr(0); }
static void IRAM_ATTR tickIsrB() { tickIsr(1); }

static void scanCb(Chan &c) {
  const uint32_t late = (uint32_t)esp_timer_get_time() - c.tickUs;
  if (late > c.lateMax && late < 1000000UL) c.lateMax = late;
  // Claim busy BEFORE testing enabled. drvPause() clears enabled and then
  // waits for busy, so this ordering guarantees it can never free buffers
  // out from under a callback that has already passed the test.
  c.scanBusy = true;
  if (!c.scanEnabled) { c.scanBusy = false; return; }
  const int p = c.phase;
  packPhase(c, p);

  c.spi->beginTransaction(SPISettings(spiHz, MSBFIRST, SPI_EDGE_MODE));
  c.spi->writeBytes(c.txbuf, c.bytesPhase);
  c.spi->endTransaction();

  c.lit = false;                 // the previous row's deadline no longer counts
  oeWrite(c, false);
  digitalWrite(c.pin->lat, HIGH);
  digitalWrite(c.pin->lat, LOW);
  digitalWrite(c.pin->a, (p >> 0) & 1);
  digitalWrite(c.pin->b, (p >> 1) & 1);
  oeWrite(c, true);

  // Full brightness: the row simply stays lit until the next row is latched,
  // one steady tick later. Below full brightness blankIsr() ends it early, a
  // fixed on-time from now.
  if (c.brightness < 100) {
    c.blankAt = (uint32_t)esp_timer_get_time() + (c.phaseUs * 95u / 100u) * (uint32_t)c.brightness / 100u;
    c.lit = true;
  }

  c.phase = (p + 1) % PHASES;
  c.scanBusy = false;
}

// One task serves both channels, woken by the tick interrupts.
static void scanTask(void *) {
  for (;;) {
    uint32_t bits = 0;
    xTaskNotifyWait(0, 0xFFFFFFFFu, &bits, portMAX_DELAY);
    for (int i = 0; i < NCH; i++)
      if (bits & (1u << i)) scanCb(ch[i]);
  }
}

// Starts or retimes one channel's tick. The counter is zeroed so the first
// tick is a full period away.
static void tickStart(Chan &c) {
  timerAlarmDisable(c.hwt);
  timerWrite(c.hwt, 0);
  timerAlarmWrite(c.hwt, c.phaseUs, true);  // 1 MHz counter: phaseUs is in counts
  timerAlarmEnable(c.hwt);
}

// Phase length must exceed the time to shift a phase out. Recomputed when
// the panel count or SPI clock changes.
static void recomputeTiming(Chan &c) {
  uint32_t shiftUs = (uint32_t)(((uint64_t)c.bytesPhase * 8 * 1000000ULL) / spiHz);
  uint32_t want = shiftUs * 2 + 250;
  c.phaseUs = (want < 1200) ? 1200 : want;
  if (c.timerRun) tickStart(c);
}

/* ---------- what the sketch calls ---------- */
static void setSpeed(int mhz) {
  spiMHz = constrain(mhz, 1, 20);
  spiHz = (uint32_t)spiMHz * 1000000UL;
  for (int i = 0; i < NCH; i++) recomputeTiming(ch[i]);
}

static void setBrightness(Chan &c, int percent) {
  c.brightness = constrain(percent, 1, 100);
  bool any = false;
  for (int i = 0; i < NCH; i++) if (ch[i].brightness < 100) any = true;
  if (any && !blankOn)      { blankOn = true;  timerWrite(blankTimer, 0); timerAlarmEnable(blankTimer); }
  else if (!any && blankOn) { blankOn = false; timerAlarmDisable(blankTimer); }
}

static uint32_t rowPeriodUs(int i) { return ch[i].phaseUs; }

static void drvDark(Chan &c) { c.lit = false; oeWrite(c, false); }

// Stops the scan and WAITS for any in-flight callback to actually leave.
// A fixed delay would only be a timing assumption: the callback's duration
// scales with the panel count and inversely with the SPI clock, both
// user-settable, so "long enough" today becomes a use-after-free inside
// writeBytes() the moment someone picks 1 MHz on a long chain.
static void drvPause(Chan &c) {
  c.scanEnabled = false;
  timerAlarmDisable(c.hwt);
  c.timerRun = false;
  for (int w = 0; w < 500 && c.scanBusy; w++) delay(1);
}

static void drvResume(Chan &c) {
  recomputeTiming(c);                     // c.timerRun is still false: only sets phaseUs
  c.timerRun = true;
  c.scanEnabled = true;
  tickStart(c);
}

// Normally A drives the first set of pins and SPI bus and B the second. When
// the two ribbons were plugged into the wrong sockets, map 1 swaps them, so
// nothing has to be re-wired. Both buses are already started on their own pins,
// so only the pointers move. The scan is held off while they do, and both
// outputs are blanked first so no row is left lit.
static void applyOutMap(int sel) {
  if (sel < 0 || sel >= outMapCount(NCH)) return;
  bool wasOn[NCH];
  for (int i = 0; i < NCH; i++) {
    wasOn[i] = ch[i].scanEnabled;
    ch[i].scanEnabled = false;
  }
  for (int i = 0; i < NCH; i++) for (int w = 0; w < 500 && ch[i].scanBusy; w++) delay(1);
  for (int i = 0; i < NCH; i++) drvDark(ch[i]);
  for (int i = 0; i < NCH; i++) {
    const int p = OUT_MAPS[sel][i];
    ch[i].pin = &PINS[p];
    ch[i].spi = (p == 0) ? &spiBus0 : &spiBus1;
    ch[i].oePin = ch[i].pin->oe;
  }
  outSel = sel;
  for (int i = 0; i < NCH; i++) ch[i].scanEnabled = wasOn[i];
}

static void chanBegin(int i) {
  Chan &c = ch[i];
  c.pin = &PINS[i];
  c.spi = (i == 0) ? &spiBus0 : &spiBus1;
  c.oePin = c.pin->oe;

  pinMode(c.pin->oe, OUTPUT);  pinMode(c.pin->a, OUTPUT);
  pinMode(c.pin->b, OUTPUT);   pinMode(c.pin->lat, OUTPUT);
  oeWrite(c, false);
  digitalWrite(c.pin->lat, LOW);

  c.spi->begin(c.pin->clk, -1, c.pin->data, -1);   // MISO -1: never claim an address pin

  const int driven[] = { c.pin->oe, c.pin->a, c.pin->b, c.pin->clk, c.pin->lat, c.pin->data };
  for (unsigned k = 0; k < sizeof(driven) / sizeof(driven[0]); k++)
    gpio_set_drive_capability((gpio_num_t)driven[k], GPIO_DRIVE_CAP_3);

  // The scan tick: a hardware timer, one per channel (numbers 2 and 3). The
  // alarm is armed later by tickStart(), once the grid is known. "false" =
  // level interrupt, the only kind this core supports.
  c.hwt = timerBegin(2 + i, 80, true);       // 80 MHz / 80 = 1 MHz: one count per microsecond
  timerAttachInterrupt(c.hwt, (i == 0) ? tickIsrA : tickIsrB, false);
}

static void driverBegin() {
  // The scan task must exist before any tick interrupt can fire.
  xTaskCreatePinnedToCore(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1);
  for (int i = 0; i < NCH; i++) chanBegin(i);
  blankTimer = timerBegin(0, 80, true);
  timerAttachInterrupt(blankTimer, blankIsr, false);
  timerAlarmWrite(blankTimer, 50, true);     // 20 kHz, enabled only while dimmed
}

static void driverStart() {}                 // each channel started when its grid was set

static void driverDiag() {
  for (int k = 0; k < NCH; k++) {
    Serial.printf("[scan %c] period %u us, worst start delay %u us since last look\n",
                  'A' + k, (unsigned)ch[k].phaseUs, (unsigned)ch[k].lateMax);
    ch[k].lateMax = 0;
  }
}

// Flicker watch: if a row ever started more than a third of a period late,
// say so once every 10 s. Quiet when the scan is healthy.
static void driverLoop() {
  static uint32_t lastDiag = 0;
  if (millis() - lastDiag <= 10000) return;
  lastDiag = millis();
  for (int k = 0; k < NCH; k++) {
    if (ch[k].scanEnabled && ch[k].lateMax > ch[k].phaseUs / 3)
      Serial.printf("[scan %c] a row started %u us late (period %u us): that is visible as flicker\n",
                    'A' + k, (unsigned)ch[k].lateMax, (unsigned)ch[k].phaseUs);
    ch[k].lateMax = 0;
  }
}
