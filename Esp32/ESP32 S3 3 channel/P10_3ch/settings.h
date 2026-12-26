/* =====================================================================
   settings.h - what is kept in flash
   ---------------------------------------------------------------------
   Layout, wiring, every channel's panels and brightness, every message and
   its style. Saved 5 seconds after the last change, never on every tap, so
   the flash is written rarely: the ESP32 pauses both cores during a write, so
   the panels can hold one row for a moment.
   ===================================================================== */
#pragma once
#include <Preferences.h>
#include "config.h"
#include "driver.h"
#include "scene.h"

#define SAVE_DELAY_MS 5000

static Preferences prefs;
static uint32_t    saveDue = 0;

// Order tables read from flash, applied once the grids exist (setGrid rebuilds
// the table from the cable path, so a hand-edited one is staged here).
static uint8_t savedOrd[NCH][MAX_PANELS];
static bool    savedCustom[NCH];

static void markDirty() { saveDue = millis() + SAVE_DELAY_MS; if (!saveDue) saveDue = 1; }

static String key(const char *base, int i) {
  char n[16];
  snprintf(n, sizeof(n), "%s%d", base, i);
  return String(n);
}

static void defaultSurface(int i) {
  Surf &s = sf[i];
  memset(&s, 0, sizeof(s));
  s.msg[0] = (char)('A' + i); s.msg[1] = 0;
  s.sizePx = 0; s.modeSel = 0; s.font = 0; s.yOff = 0; s.scrollMs = 40;
}

static void defaultsAll() {
  layoutSel = 0; joinDir = 0; testMode = 0;
  for (int i = 0; i < NCH; i++) outMap[i] = i;
  setClkLevel(3);
  for (int i = 0; i < NCH; i++) defaultSurface(i);
}

static void settingsLoad() {
  defaultsAll();
  prefs.begin("p10x3", true);
  layoutSel = constrain((int)prefs.getInt("layout", 0), 0, 4);
  joinDir   = constrain((int)prefs.getInt("dir", 0), 0, 2);
  setClkLevel(prefs.getInt("clk", 3));
  int m[NCH];
  for (int i = 0; i < NCH; i++) m[i] = prefs.getInt(key("map", i).c_str(), i);
  if (outMapValid(m)) for (int i = 0; i < NCH; i++) outMap[i] = m[i];

  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i];
    int px = prefs.getInt(key("px", i).c_str(), 1), py = prefs.getInt(key("py", i).c_str(), 1);
    px = constrain(px, 1, MAX_PANELS); py = constrain(py, 1, MAX_PANELS);
    if (px * py > MAX_PANELS) px = py = 1;
    c.panelsX = px; c.panelsY = py;
    c.serp  = prefs.getInt(key("serp", i).c_str(), 1);
    c.right = prefs.getInt(key("right", i).c_str(), 0);
    c.below = prefs.getInt(key("below", i).c_str(), 0);
    c.rev   = prefs.getInt(key("rev", i).c_str(), 0);
    c.brightness = constrain((int)prefs.getInt(key("br", i).c_str(), 100), 1, 100);

    savedCustom[i] = false;
    const String ok = key("ord", i);
    if (prefs.isKey(ok.c_str())) savedCustom[i] = prefs.getBytes(ok.c_str(), savedOrd[i], MAX_PANELS) > 0;

    Surf &s = sf[i];
    String t = prefs.getString(key("txt", i).c_str(), String(s.msg));
    setMessage(s, t.c_str());
    s.sizePx   = constrain((int)prefs.getInt(key("szp", i).c_str(), 0), 0, 255);
    s.modeSel  = constrain((int)prefs.getInt(key("md", i).c_str(), 0), 0, 2);
    s.font     = constrain((int)prefs.getInt(key("fn", i).c_str(), 0), 0, GFONT_COUNT - 1);
    s.yOff     = clampY(prefs.getInt(key("yo", i).c_str(), 0));
    s.scrollMs = constrain((int)prefs.getInt(key("sp", i).c_str(), 40), 10, 500);
  }
  prefs.end();
}

// A saved hand-edited order is only restored if it is still a valid
// permutation for the grid that actually came up.
static void applySavedOrder(int i) {
  Chan &c = ch[i];
  if (!savedCustom[i]) return;
  if (!orderValid(savedOrd[i], c.nPanels)) {
    Serial.printf("[order %c] saved order does not fit %d panels, using the cable path\n", 'A' + i, c.nPanels);
    return;
  }
  memcpy(c.ord, savedOrd[i], c.nPanels);
  c.custom = true;
}

static void settingsSave() {
  prefs.begin("p10x3", false);
  prefs.putInt("layout", layoutSel);
  prefs.putInt("dir", joinDir);
  prefs.putInt("clk", clkLevel);
  for (int i = 0; i < NCH; i++) {
    Chan &c = ch[i]; Surf &s = sf[i];
    prefs.putInt(key("map", i).c_str(), outMap[i]);
    prefs.putInt(key("px", i).c_str(), c.panelsX);   prefs.putInt(key("py", i).c_str(), c.panelsY);
    prefs.putInt(key("serp", i).c_str(), c.serp);    prefs.putInt(key("right", i).c_str(), c.right);
    prefs.putInt(key("below", i).c_str(), c.below);  prefs.putInt(key("rev", i).c_str(), c.rev);
    prefs.putInt(key("br", i).c_str(), c.brightness);
    const String ok = key("ord", i);
    if (c.custom) prefs.putBytes(ok.c_str(), c.ord, c.nPanels);
    else if (prefs.isKey(ok.c_str())) prefs.remove(ok.c_str());
    prefs.putString(key("txt", i).c_str(), s.msg);
    prefs.putInt(key("szp", i).c_str(), s.sizePx);   prefs.putInt(key("md", i).c_str(), s.modeSel);
    prefs.putInt(key("fn", i).c_str(), s.font);      prefs.putInt(key("yo", i).c_str(), s.yOff);
    prefs.putInt(key("sp", i).c_str(), s.scrollMs);
  }
  prefs.end();
  saveDue = 0;
  Serial.println(F("[saved to flash]"));
}

// Forget everything saved. The caller restarts the board.
static void settingsErase() {
  prefs.begin("p10x3", false);
  prefs.clear();
  prefs.end();
}
