/* =====================================================================
   net.h - Wi-Fi: the dashboard network, saved router networks, the mode
   ---------------------------------------------------------------------
   The gateway's own network (AP_SSID, dashboard at http://192.168.4.1) is up
   whenever it is needed: in OFFLINE mode, while no router is saved, and while
   the router has not been joined (or was lost). Once ONLINE mode has joined
   the router the network is switched off, and the dashboard is at the
   gateway's address on the router (printed on the serial monitor).

   Mode 1, ONLINE:  also joins the saved router (up to 5, tried in turn)
                    and listens for the score on HiveMQ.
   Mode 2, OFFLINE: own network only. No router, no MQTT, no internet.
   Switching is instant and keeps every setting. Hold BOOT for 3 s, or use
   the page.

   Credentials come from secrets.h (not committed). Without it, the
   dashboard password is made from this board's own address and printed on
   the serial monitor, so no password is ever shared by every board.
   ===================================================================== */
#pragma once
#include <WiFi.h>
#include <Preferences.h>
#include "proto.h"

#if __has_include("secrets.h")
  #include "secrets.h"
#endif
#ifndef AP_SSID_DEFAULT
  #define AP_SSID_DEFAULT "P10-CONTROL"
#endif
#ifndef MQTT_HOST_DEFAULT
  #define MQTT_HOST_DEFAULT "broker.hivemq.com"
#endif
#ifndef MQTT_PORT_DEFAULT
  #define MQTT_PORT_DEFAULT 1883
#endif
#ifndef MQTT_TLS
  #define MQTT_TLS 0
#endif
#ifndef MQTT_USER_DEFAULT
  #define MQTT_USER_DEFAULT ""
#endif
#ifndef MQTT_PASS_DEFAULT
  #define MQTT_PASS_DEFAULT ""
#endif

#define MAX_NETS       5
#define WIFI_TRY_MS    15000
#define WIFI_REST_MS   20000             // after every saved network has failed
#define MODE_ONLINE    1
#define MODE_OFFLINE   2

struct WifiNet { char ssid[33]; char pass[65]; };

static Preferences gwPrefs;
static WifiNet nets[MAX_NETS];           // newest or last used first
static int     netCount      = 0;
static int     operationMode = MODE_ONLINE;
static char    lastErr[80]   = "";       // why joining failed last time
static char    apPass[24]    = "";

/* ---------- small helpers ---------- */
static void jsonStr(String &j, const char *s) {
  for (const char *p = s; *p; p++) {
    char c = *p;
    if (c == '"' || c == '\\')        { j.concat('\\'); j.concat(c); }
    else if ((unsigned char)c < 0x20) { j.concat(' '); }
    else                              { j.concat(c); }
  }
}

/* ---------- stored settings ---------- */
static void netSave() {
  gwPrefs.begin("p10gw", false);
  gwPrefs.putInt("count", netCount);
  for (int i = 0; i < netCount; i++) {
    char k[4];
    snprintf(k, sizeof(k), "s%d", i); gwPrefs.putString(k, nets[i].ssid);
    snprintf(k, sizeof(k), "p%d", i); gwPrefs.putString(k, nets[i].pass);
  }
  gwPrefs.putString("err", lastErr);
  gwPrefs.putInt("mode", operationMode);
  gwPrefs.end();
}

static void netLoad() {
  gwPrefs.begin("p10gw", true);
  netCount = constrain((int)gwPrefs.getInt("count", 0), 0, MAX_NETS);
  for (int i = 0; i < netCount; i++) {
    char k[4];
    snprintf(k, sizeof(k), "s%d", i); gwPrefs.getString(k, nets[i].ssid, sizeof(nets[i].ssid));
    snprintf(k, sizeof(k), "p%d", i); gwPrefs.getString(k, nets[i].pass, sizeof(nets[i].pass));
  }
  if (gwPrefs.isKey("err")) gwPrefs.getString("err", lastErr, sizeof(lastErr));
  operationMode = gwPrefs.getInt("mode", MODE_ONLINE) == MODE_OFFLINE ? MODE_OFFLINE : MODE_ONLINE;
  gwPrefs.end();
}

static void netForget(const char *ssid) {
  int n = 0;
  for (int i = 0; i < netCount; i++)
    if (strcmp(nets[i].ssid, ssid) != 0) nets[n++] = nets[i];
  netCount = n;
}

// Puts a network first. An empty password keeps the one already saved.
static void netAdd(const char *ssid, const char *pass) {
  WifiNet w = {};
  strlcpy(w.ssid, ssid, sizeof(w.ssid));
  strlcpy(w.pass, pass, sizeof(w.pass));
  for (int i = 0; i < netCount; i++)
    if (!w.pass[0] && strcmp(nets[i].ssid, w.ssid) == 0) strlcpy(w.pass, nets[i].pass, sizeof(w.pass));
  netForget(w.ssid);
  if (netCount == MAX_NETS) netCount--;              // the oldest one goes
  for (int i = netCount; i > 0; i--) nets[i] = nets[i - 1];
  nets[0] = w;
  netCount++;
}

/* ---------- the dashboard network ---------- */
static void apBegin() {
#ifdef AP_PASS_DEFAULT
  strlcpy(apPass, AP_PASS_DEFAULT, sizeof(apPass));
#else
  uint64_t mac = ESP.getEfuseMac();
  snprintf(apPass, sizeof(apPass), "p10-%08X", (uint32_t)(mac ^ (mac >> 24)));
#endif
  // A password shorter than 8 characters is refused by WPA2, so use an open network instead.
  const bool open = strlen(apPass) < 8;
  WiFi.softAP(AP_SSID_DEFAULT, open ? nullptr : apPass);
}

static void netBegin() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);                // the STA side is for the router and for listing networks
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);
  apBegin();
}

static bool staConnected() { return WiFi.status() == WL_CONNECTED; }

// The dashboard network follows the mode: on in Offline mode and until the
// router is joined, off while Online mode is connected. Changes are held for
// a few seconds so a brief Wi-Fi drop does not make it flap.
#define AP_HOLD_MS 5000
static bool apOn = true;
static void apUpdate() {
  static uint32_t since = 0;
  static bool pending = false, want = true;
  const bool need = !(operationMode == MODE_ONLINE && staConnected());
  if (need == apOn) { pending = false; return; }
  if (!pending || want != need) { pending = true; want = need; since = millis(); return; }
  if (millis() - since < AP_HOLD_MS) return;
  pending = false;
  apOn = need;
  if (apOn) {
    WiFi.enableAP(true);
    apBegin();
    Serial.println(F("[wifi] dashboard network on"));
  } else {
    WiFi.softAPdisconnect(false);
    WiFi.enableAP(false);
    Serial.printf("[wifi] dashboard network off; dashboard at http://%s/\n", WiFi.localIP().toString().c_str());
  }
}
static bool netOnline() { return operationMode == MODE_ONLINE && staConnected(); }

// Online or offline, without a restart. Nothing else is touched.
static void netSetMode(int mode) {
  operationMode = (mode == MODE_OFFLINE) ? MODE_OFFLINE : MODE_ONLINE;
  if (operationMode == MODE_OFFLINE) WiFi.disconnect(false, false);
  netSave();
}

/* ---------- joining a router ---------- */
// Tries the saved networks in turn until one joins, then stays with it.
static void netLoop() {
  static int      at = 0;
  static bool     trying = false, up = false;
  static uint32_t since = 0, wifiNext = 0;
  const uint32_t now = millis();
  apUpdate();

  if (operationMode != MODE_ONLINE || !netCount) {
    if (trying || up) { WiFi.disconnect(false, false); trying = up = false; }
    return;
  }

  if (!staConnected()) {
    if (up) {                          // the link dropped: start again
      up = false;
      WiFi.disconnect(false, false);
      wifiNext = now + 1000;
    } else if (trying && now - since > WIFI_TRY_MS) {
      snprintf(lastErr, sizeof(lastErr), "%s %s", nets[at].ssid,
               WiFi.status() == WL_NO_SSID_AVAIL ? "was not found" : "did not join: check the password and signal");
      Serial.printf("[wifi] %s\n", lastErr);
      netSave();
      WiFi.disconnect(false, false);
      trying = false;
      at = (at + 1) % netCount;
      wifiNext = now + (at == 0 ? WIFI_REST_MS : 2000);
    } else if (!trying && (int32_t)(now - wifiNext) >= 0) {
      Serial.printf("[wifi] joining %s\n", nets[at].ssid);
      WiFi.begin(nets[at].ssid, nets[at].pass);
      trying = true;
      since = now;
    }
    return;
  }

  if (!up) {
    up = true;
    trying = false;
    if (at > 0) { const WifiNet w = nets[at]; netAdd(w.ssid, w.pass); at = 0; }
    lastErr[0] = 0;
    netSave();
    Serial.printf("[wifi] joined %s, ip %s\n", nets[0].ssid, WiFi.localIP().toString().c_str());
  }
}

/* ---------- JSON for the page ---------- */
static String netJson() {
  String j = "{\"mode\":" + String(operationMode) + ",\"online\":" + String(staConnected() ? 1 : 0) + ",\"ip\":\"";
  j += staConnected() ? WiFi.localIP().toString() : String("");
  j += "\",\"ap\":\""; jsonStr(j, AP_SSID_DEFAULT);
  j += "\",\"saved\":[";
  for (int i = 0; i < netCount; i++) {
    if (i) j += ",";
    j += "\""; jsonStr(j, nets[i].ssid); j += "\"";
  }
  j += "],\"err\":\"";
  jsonStr(j, lastErr);
  return j + "\"}";
}

// Networks in range. The scan runs in the background; ask again while busy.
static String scanJson(bool start) {
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return "{\"busy\":1}";
  if (start) {
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    return "{\"busy\":1}";
  }
  String j = "{\"busy\":0,\"nets\":[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    const String name = WiFi.SSID(i);
    bool seen = !name.length();
    for (int k = 0; k < i && !seen; k++) seen = WiFi.SSID(k) == name;
    if (seen) continue;
    if (!first) j += ",";
    first = false;
    j += "{\"ssid\":\""; jsonStr(j, name.c_str());
    j += "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
  }
  return j + "]}";
}
