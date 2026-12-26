/* =====================================================================
   web.h - the board's own Wi-Fi network and the control page
   ---------------------------------------------------------------------
   The board makes its own network (AP_SSID in config.h) and serves the page
   at http://192.168.4.1/ . It never joins a router, so the radio stays on one
   channel and the page is always reachable.

   A tiny DNS server answers every name with the board's own address and every
   unknown address redirects to the page. That is what makes a phone offer
   "sign in to network" and lets Windows decide the network is usable, so the
   page opens on a laptop as well as on a phone.

   The page talks to the board only through these URLs:
     /          the page                 /state    everything, as JSON
     /fonts     font names and heights   /set?...  change something, returns /state
     /save      write to flash now       /defaults forget all settings and restart
   /set takes any of
     layout=0..4  dir=0..2  test=0..3  clk=1..5  map=a,b,c
     c=<channel 0..2> with px py serp right below rev bright swap=a,b ordreset=1
     s=<display 0..2> with text szpx ydy yoff font mode speed
     ball=<1..100>   brightness of every channel
   ===================================================================== */
#pragma once
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include "config.h"
#include "driver.h"
#include "scene.h"
#include "settings.h"
#include "web_page.h"

static WebServer server(80);
static DNSServer dnsServer;

/* ---------- JSON ---------- */
static void jStr(String &j, const char *s) {
  j += '"';
  for (const char *p = s; *p; p++) {
    const char c = *p;
    if (c == '"' || c == '\\') { j += '\\'; j += c; }
    else if ((unsigned char)c < 0x20) { j += ' '; }
    else j += c;
  }
  j += '"';
}

static String stateJson() {
  String j;
  j.reserve(1800);
  j += "{\"up\":" + String((unsigned)(millis() / 1000));
  j += ",\"heap\":" + String((unsigned)ESP.getFreeHeap());
  j += ",\"ap\":"; jStr(j, AP_SSID);
  j += ",\"cl\":" + String(WiFi.softAPgetStationNum());
  j += ",\"layout\":" + String(layoutSel) + ",\"dir\":" + String(joinDir);
  j += ",\"test\":" + String(testMode) + ",\"clk\":" + String(clkLevel);
  j += ",\"fps\":" + String(frameHz()) + ",\"phase\":" + String((unsigned)g_phaseUs);
  j += ",\"map\":[" + String(outMap[0]) + "," + String(outMap[1]) + "," + String(outMap[2]) + "]";
  j += ",\"ch\":[";
  for (int i = 0; i < NCH; i++) {
    const Chan &c = ch[i];
    if (i) j += ",";
    j += "{\"px\":" + String(c.panelsX) + ",\"py\":" + String(c.panelsY);
    j += ",\"w\":" + String(c.logW) + ",\"h\":" + String(c.logH);
    j += ",\"serp\":" + String(c.serp ? 1 : 0) + ",\"right\":" + String(c.right ? 1 : 0);
    j += ",\"below\":" + String(c.below ? 1 : 0) + ",\"rev\":" + String(c.rev ? 1 : 0);
    j += ",\"bright\":" + String(c.brightness) + ",\"custom\":" + String(c.custom ? 1 : 0);
    j += ",\"ok\":" + String(c.enabled ? 1 : 0) + ",\"ord\":[";
    for (int k = 0; k < c.nPanels && k < MAX_PANELS; k++) { if (k) j += ","; j += String((int)c.ord[k]); }
    j += "]}";
  }
  j += "],\"sf\":[";
  for (int i = 0; i < nSurf; i++) {
    const Surf &s = surfAt(i);
    if (i) j += ",";
    j += "{\"name\":"; jStr(j, surfName(s).c_str());
    j += ",\"mask\":" + String(s.mask) + ",\"w\":" + String(s.W) + ",\"h\":" + String(s.H);
    j += ",\"text\":"; jStr(j, s.msg);
    j += ",\"font\":" + String(s.font) + ",\"szpx\":" + String(s.sizePx) + ",\"px\":" + String(s.msgPx);
    j += ",\"yoff\":" + String(s.yOff) + ",\"mode\":" + String(s.modeSel);
    j += ",\"speed\":" + String(s.scrollMs) + ",\"scroll\":" + String(s.scrolling ? 1 : 0) + "}";
  }
  return j + "]}";
}

static void sendState() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", stateJson());
}

/* ---------- changing something ---------- */
static bool intArg(const char *name, int &v) {
  if (!server.hasArg(name)) return false;
  v = (int)server.arg(name).toInt();
  return true;
}

static void handleSet() {
  bool relay = false, redraw = false, dirty = false;
  int v;

  // ---- whole board ----
  if (intArg("layout", v)) {
    v = constrain(v, 0, 4);
    if (v != layoutSel) { layoutSel = v; relay = true; dirty = true; }
  }
  if (intArg("dir", v)) {
    v = constrain(v, 0, 2);
    if (v != joinDir) { joinDir = v; relay = true; dirty = true; }
  }
  if (intArg("test", v)) {
    v = constrain(v, 0, 3);
    if (v != testMode) { testMode = v; redraw = true; }
  }
  if (intArg("clk", v)) { setClkLevel(v); dirty = true; }
  if (server.hasArg("map")) {
    int m[NCH];
    const String s = server.arg("map");
    const int c1 = s.indexOf(','), c2 = s.indexOf(',', c1 + 1);
    if (c1 > 0 && c2 > c1) {
      m[0] = s.substring(0, c1).toInt(); m[1] = s.substring(c1 + 1, c2).toInt(); m[2] = s.substring(c2 + 1).toInt();
      if (outMapValid(m)) {
        for (int i = 0; i < NCH; i++) outMap[i] = m[i];
        applyOutMap();
        dirty = true;
      }
    }
  }
  if (intArg("ball", v)) {
    v = constrain(v, 1, 100);
    for (int i = 0; i < NCH; i++) ch[i].brightness = v;
    blankTimerUpdate();
    dirty = true;
  }

  // ---- one channel ----
  if (intArg("c", v)) {
    Chan &c = ch[constrain(v, 0, NCH - 1)];
    int px = c.panelsX, py = c.panelsY;
    const bool gx = intArg("px", px), gy = intArg("py", py);
    if ((gx || gy) && px >= 1 && py >= 1 && px * py <= MAX_PANELS && (px != c.panelsX || py != c.panelsY)) {
      if (setGrid(c, px, py)) { relay = true; dirty = true; }
    }
    bool path = false;
    if (intArg("serp", v))  { c.serp  = v != 0; path = true; }
    if (intArg("right", v)) { c.right = v != 0; path = true; }
    if (intArg("below", v)) { c.below = v != 0; path = true; }
    if (intArg("rev", v))   { c.rev   = v != 0; path = true; }
    if (intArg("ordreset", v)) path = true;
    if (path) { buildOrder(c); redraw = true; dirty = true; }
    if (intArg("bright", v)) { c.brightness = constrain(v, 1, 100); blankTimerUpdate(); dirty = true; }
    if (server.hasArg("swap")) {
      const String s = server.arg("swap");
      const int k = s.indexOf(',');
      if (k > 0 && swapModules(c, (int)s.substring(0, k).toInt() - 1, (int)s.substring(k + 1).toInt() - 1)) {
        redraw = true; dirty = true;
      }
    }
  }

  // ---- one display ----
  if (intArg("s", v)) {
    Surf &s = surfAt(constrain(v, 0, nSurf - 1));
    bool style = false, move = false;
    if (server.hasArg("text")) { setMessage(s, server.arg("text").c_str()); style = true; }
    if (intArg("szpx", v))  { s.sizePx = constrain(v, 0, 255); style = true; }
    if (intArg("font", v))  { s.font = constrain(v, 0, GFONT_COUNT - 1); style = true; }
    if (intArg("mode", v))  { s.modeSel = constrain(v, 0, 2); style = true; }
    if (intArg("speed", v)) { s.scrollMs = constrain(v, 10, 500); }
    if (intArg("yoff", v))  { s.yOff = clampY(v); move = true; }
    if (intArg("ydy", v))   { s.yOff = clampY((long)s.yOff + clampY(v)); move = true; }
    if (style || move || server.hasArg("speed")) {
      dirty = true;
      if (testMode == 0) {
        if (!style && s.scrolling) drawScrollFrame(s);   // a nudge does not restart the scroll
        else applySurf(s);
      } else {
        resolveSurf(s);
      }
    }
  }

  if (relay) { relayout(); applyAll(); }
  else if (redraw) applyAll();
  if (dirty) markDirty();
  sendState();
}

/* ---------- start ---------- */
static void wifiBegin() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  const IPAddress ip(192, 168, 4, 1), mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, ip, mask);
  const bool open = strlen(AP_PASS) < 8;           // WPA2 refuses a shorter password
  WiFi.softAP(AP_SSID, open ? nullptr : AP_PASS, AP_WIFI_CH, 0, AP_MAX_CLIENTS);
  dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
  dnsServer.start(53, "*", ip);
}

static void webBegin() {
  server.on("/", []() { server.sendHeader("Cache-Control", "no-store"); server.send_P(200, "text/html", PAGE); });
  server.on("/state", []() { sendState(); });
  server.on("/fonts", []() {
    String j = "["; j.reserve(500);
    for (int i = 0; i < GFONT_COUNT; i++) {
      if (i) j += ",";
      j += "{\"n\":"; jStr(j, GFONT_META[i].name);
      j += ",\"h\":" + String(GFONT_META[i].height) + ",\"f\":" + String(GFONT_META[i].first) + "}";
    }
    server.send(200, "application/json", j + "]");
  });
  server.on("/set", handleSet);
  server.on("/save", []() { settingsSave(); sendState(); });
  server.on("/defaults", []() {
    settingsErase();
    server.send(200, "text/plain", "Settings erased. Restarting.");
    delay(300);
    ESP.restart();
  });
  // Every other address (including the checks phones and laptops make to see
  // whether a network "has internet") goes to the page.
  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/");
    server.send(302, "text/plain", "");
  });
  server.begin();
}
