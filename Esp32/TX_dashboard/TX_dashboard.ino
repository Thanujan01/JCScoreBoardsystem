/* =====================================================================
   TX_dashboard.ino   --  TRANSMITTER, DUAL CHANNEL AWARE
   An ESP32 with NO PANELS attached. It hosts the WiFi access point and
   the web dashboard, finds every receiver by itself, and controls each
   one individually over ESP-NOW.

   Pair with RX_panel.ino, one per cabinet. Each receiver drives TWO
   chains of panels (channel A and channel B), so one receiver can run
   two cabinets, or one cabinet split across two shorter chains.

   TWO MODES
   ---------
   ONLINE (normal): joins your Wi-Fi and shows the live score from the web
   app on the panels. No web page.
   SETUP (offline): its own network "P10-CONTROL" with this dashboard, for
   panels, fonts, what each channel shows and the Wi-Fi networks.
   Hold the BOOT button 2 seconds to switch. With no Wi-Fi saved it starts
   in setup mode. See mode.h and cloud.h.

   HOW TO USE
   ----------
   1. Flash this to a bare ESP32. Nothing to wire: no panel, no level
      shifter. USB power is enough.
   2. Flash RX_panel.ino UNCHANGED to one ESP32 per cabinet.
   3. Open the Serial Monitor (115200) to read the P10-CONTROL password,
      join that WiFi and open http://192.168.4.1
   4. Receivers appear on their own, usually within 3 seconds. You never
      type a MAC address.
   5. Pick a receiver, pick channel A or B, set its panel grid, name it.
      ALL DEVICES applies a change to every receiver at once.

   WHY THE TRANSMITTER DRIVES NOTHING ITSELF
   -----------------------------------------
   Serving a web page means handling TCP at unpredictable moments, and a
   panel refresh delayed by that shows up as visible flicker. Keeping the
   radio work and the refresh work on separate chips means a phone
   connecting cannot disturb the display, and one spare ESP32 becomes a
   universal replacement for any cabinet.

   RELIABILITY CHOICES, AND WHY
   ----------------------------
   * One packet per channel, each carrying that channel's WHOLE state. A
     dropped packet costs one late update instead of leaving a cabinet
     permanently out of step.
   * Failed unicasts retry. ESP-NOW reports radio-level acknowledgement
     for unicast, so a failure is detectable rather than silent.
   * Every receiver is re-pushed every 15 s, and immediately whenever its
     reported uptime goes backwards, which proves it rebooted. A cabinet
     that resets mid-match repairs itself in about 100 ms.
   * The receiver ignores a push identical to what it is already showing,
     so re-pushes never disturb a scrolling message.
   * Device list and settings are stored in flash, so the whole scoreboard
     comes back after a power cut with nobody touching anything.

   RANGE: use ESP32-32U boards with an external antenna at BOTH ends.
   Across a ground that matters far more than anything in software.
   ===================================================================== */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_idf_version.h"
#include "mode.h"       // online/setup mode - MUST be in the same sketch folder

#define AP_SSID        "P10-CONTROL"
#define ESPNOW_CHANNEL 1          // start channel; the router may move it
#define MAX_DEV        19         // one per cabinet; ESP-NOW allows 20 peers
#define NCH            2
#define REPUSH_MS      15000
#define OFFLINE_MS     10000
#define ALL_CH         ((1 << NCH) - 1)

/* =====================================================================
   PROTOCOL  --  must stay byte-identical to RX_panel.ino.
   Declared above every function: the Arduino builder inserts generated
   prototypes before the first function definition, so a type used in a
   signature must exist by then.
   ===================================================================== */
// The transmitter needs the font NAMES and HEIGHTS for the dropdown but
// none of the glyph bitmaps, so it takes a metadata-only view of the same
// header the receivers use. One list, one order - a font index chosen
// here always means the same font there.
#define FONT_METADATA_ONLY 1
#include "fonts.h"

#include "web_tx.h"     // dashboard page - MUST be in the same sketch folder
#define PROTO_MAGIC 0xA7
#define MAX_PANELS  32           // per channel, must match the receiver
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

typedef struct {
  bool     used;
  uint8_t  mac[6];
  char     name[16];
  uint8_t  linkMode, spiMHz, ident;
  struct { uint8_t px, py, serp, right, below, rev, bright;
           uint8_t ord[MAX_PANELS], custom; } c[NCH];
  struct { char text[160]; uint8_t sizePx, modeSel, font; uint16_t speed; int8_t yOff; } s[NCH];
  uint32_t rxUptime;
} Dev;

static const uint8_t BCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

// Panel order. Identical rules to the receiver: the four cable-path
// switches only BUILD the table, after that it is the truth and can be
// hand-edited. It must stay a permutation of 0..n-1 or the receiver would
// index outside its framebuffer, so it is validated at both ends.
static int pathToModule(int px, int py, bool serp, bool right, bool below,
                        bool rev, int gx, int gy) {
  int row = below ? (py - 1 - gy) : gy;
  int col = right ? (px - 1 - gx) : gx;
  if (serp && (row & 1)) col = px - 1 - col;
  int pos = row * px + col;
  return rev ? pos : (px * py - 1 - pos);
}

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

static Dev dev[MAX_DEV];
// Which score value each channel shows, 0 = typed by hand. Kept outside Dev
// so devices saved by the earlier firmware still load.
static uint8_t fieldMap[MAX_DEV][NCH];
static QueueHandle_t rxQueue = nullptr;
// Which channels have reported their settings since we started. Nothing is
// pushed to a receiver until both have, or unread settings get wiped.
static uint8_t adopted[MAX_DEV];

// The router decides the channel once the transmitter has joined it.
static uint8_t radioChannel() {
  uint8_t primary = ESPNOW_CHANNEL;
  wifi_second_chan_t second;
  esp_wifi_get_channel(&primary, &second);
  return primary;
}

static void buildOrder(int i, int c) {
  int px = dev[i].c[c].px, py = dev[i].c[c].py;
  if (px * py > MAX_PANELS) return;          // ord[] holds MAX_PANELS only
  for (int gy = 0; gy < py; gy++)
    for (int gx = 0; gx < px; gx++)
      dev[i].c[c].ord[gy * px + gx] = (uint8_t)pathToModule(
          px, py, dev[i].c[c].serp, dev[i].c[c].right,
          dev[i].c[c].below, dev[i].c[c].rev, gx, gy);
  dev[i].c[c].custom = 0;
}

static bool swapModules(int i, int c, int a, int b) {
  int n = dev[i].c[c].px * dev[i].c[c].py;
  if (a == b || a < 0 || b < 0 || a >= n || b >= n) return false;
  uint8_t *o = dev[i].c[c].ord;
  int ia = -1, ib = -1;
  for (int k = 0; k < n; k++) { if (o[k] == a) ia = k; if (o[k] == b) ib = k; }
  if (ia < 0 || ib < 0) return false;
  uint8_t t = o[ia]; o[ia] = o[ib]; o[ib] = t;
  dev[i].c[c].custom = 1;
  return true;
}
static uint32_t lastSeen[MAX_DEV], nextPush[MAX_DEV], nextRetry[MAX_DEV];
static uint8_t  retries[MAX_DEV];
static uint16_t nSent[MAX_DEV], nAck[MAX_DEV], nFail[MAX_DEV];

static Preferences prefs;
static WebServer server(80);

/* =====================================================================
   HELPERS
   ===================================================================== */
static int findDev(const uint8_t *mac) {
  for (int i = 0; i < MAX_DEV; i++)
    if (dev[i].used && memcmp(dev[i].mac, mac, 6) == 0) return i;
  return -1;
}
static int freeSlot() {
  for (int i = 0; i < MAX_DEV; i++) if (!dev[i].used) return i;
  return -1;
}
static String macStr(const uint8_t *m) {
  char b[18];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X",
           m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
static bool isOnline(int i) {
  return dev[i].used && lastSeen[i] && (millis() - lastSeen[i] < OFFLINE_MS);
}
// In a joined link mode both channels share surface 0.
static inline int clampY(long v) { return v < -127 ? -127 : (v > 127 ? 127 : (int)v); }
static int surfOf(int i, int c) { return dev[i].linkMode ? 0 : c; }

/* =====================================================================
   ESP-NOW
   ===================================================================== */
static void ensurePeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;                           // 0 = whatever the radio is on now
  p.encrypt = false;
  // ifidx MUST name the interface that is in use: the access point in
  // setup mode, the station in online mode. With the wrong one,
  // esp_now_send() fails
  // instantly with ESP_ERR_ESPNOW_IF and NOTHING is transmitted - while
  // RECEIVING keeps working perfectly, so discovery succeeds and every
  // push silently disappears. That asymmetry makes it look like a
  // receiver fault, and it is the single most confusing failure on this
  // link. Do not remove this line.
  p.ifidx = setupMode ? WIFI_IF_AP : WIFI_IF_STA;
  esp_err_t e = esp_now_add_peer(&p);
  if (e != ESP_OK) Serial.printf("[now] add_peer failed 0x%X\n", e);
}

static void sendChecked(const uint8_t *mac, const Msg &m, const char *what) {
  esp_err_t e = esp_now_send(mac, (const uint8_t *)&m, sizeof(m));
  if (e != ESP_OK)
    Serial.printf("[now] %s to %s FAILED 0x%X%s\n", what, macStr(mac).c_str(), e,
                  e == ESP_ERR_ESPNOW_IF ? "  (peer ifidx vs wifi mode)" : "");
}

// The channel receivers should move to. While online mode is still looking
// for Wi-Fi the radio hops about, so no channel is announced.
static uint8_t channelToFollow() {
  return (setupMode || WiFi.status() == WL_CONNECTED) ? radioChannel() : 0;
}

// Sends BOTH channels. In a joined mode both packets carry surface 0's
// text and style, so whichever arrives first paints the same picture and
// the two can never disagree.
static void pushDev(int i) {
  if (i < 0 || i >= MAX_DEV || !dev[i].used || adopted[i] != ALL_CH) return;
  for (int c = 0; c < NCH; c++) {
    int si = surfOf(i, c);
    Msg m; memset(&m, 0, sizeof(m));
    m.magic = PROTO_MAGIC; m.type = MSG_STATE; m.ver = PROTO_VER;
    m.ch = c;
    m.flags = channelToFollow();
    m.linkMode = dev[i].linkMode; m.spiMHz = dev[i].spiMHz; m.ident = dev[i].ident;
    strncpy(m.name, dev[i].name, sizeof(m.name) - 1);
    m.px = dev[i].c[c].px;   m.py = dev[i].c[c].py;
    m.custom = dev[i].c[c].custom;
    memcpy(m.ord, dev[i].c[c].ord, MAX_PANELS);
    m.serp = dev[i].c[c].serp;   m.right = dev[i].c[c].right;
    m.below = dev[i].c[c].below; m.rev = dev[i].c[c].rev;
    m.bright = dev[i].c[c].bright;
    m.sizePx = dev[i].s[si].sizePx;
    m.yOff   = dev[i].s[si].yOff;
    m.modeSel  = dev[i].s[si].modeSel;
    m.font     = dev[i].s[si].font;
    m.speed    = dev[i].s[si].speed;
    strncpy(m.text, dev[i].s[si].text, sizeof(m.text) - 1);
    ensurePeer(dev[i].mac);
    sendChecked(dev[i].mac, m, "state");
  }
  nSent[i]++;
  nextPush[i] = millis() + REPUSH_MS;
}

static void pushAll() { for (int i = 0; i < MAX_DEV; i++) if (dev[i].used) pushDev(i); }

static void sendDiscover() {
  Msg m; memset(&m, 0, sizeof(m));
  m.magic = PROTO_MAGIC; m.type = MSG_DISCOVER; m.ver = PROTO_VER;
  m.flags = channelToFollow();             // receivers follow this
  ensurePeer(BCAST);
  sendChecked(BCAST, m, "discover");
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5,4,0)
static void onSent(const wifi_tx_info_t *info, esp_now_send_status_t st) {
  const uint8_t *mac = info->des_addr;
#else
static void onSent(const uint8_t *mac, esp_now_send_status_t st) {
#endif
  int i = findDev(mac);
  if (i < 0) return;
  if (st == ESP_NOW_SEND_SUCCESS) { nAck[i]++; retries[i] = 0; }
  else { nFail[i]++;
         if (retries[i] < 3) { retries[i]++; nextRetry[i] = millis() + 200; } }
}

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
  if (it.m.type != MSG_ANNOUNCE && it.m.type != MSG_ACK) return;
  if (it.m.ch >= NCH) return;
  xQueueSend(rxQueue, &it, 0);
}

static bool applyFields(int i);              // cloud.h

static void handleRx(const uint8_t *mac, const Msg &m) {
  int i = findDev(mac);
  if (i < 0) {
    i = freeSlot();
    if (i < 0) return;                     // table full
    memset(&dev[i], 0, sizeof(dev[i]));
    memset(fieldMap[i], 0, sizeof(fieldMap[i]));
    adopted[i] = 0;
    dev[i].used = true;
    memcpy(dev[i].mac, mac, 6);
    for (int c = 0; c < NCH; c++) {
      dev[i].c[c].px = 1; dev[i].c[c].py = 1; dev[i].c[c].serp = 1;
      dev[i].c[c].bright = 100;
      buildOrder(i, c);
      dev[i].s[c].speed = 40;
    }
    ensurePeer(mac);
    Serial.printf("[found] %s  \"%s\"\n", macStr(mac).c_str(), m.name);
  }

  if (m.type == MSG_ANNOUNCE) {
    const uint8_t bit = 1 << m.ch;
    if (!(adopted[i] & bit)) {
      // First word from this channel since we started: take over what the
      // receiver is showing, so finding a cabinet never blanks it.
      strlcpy(dev[i].name, m.name[0] ? m.name : "PANEL", sizeof(dev[i].name));
      dev[i].linkMode = m.linkMode;
      dev[i].spiMHz   = m.spiMHz ? m.spiMHz : 4;
      dev[i].ident    = m.ident;
      dev[i].c[m.ch].px = m.px ? m.px : 1;
      dev[i].c[m.ch].py = m.py ? m.py : 1;
      dev[i].c[m.ch].serp  = m.serp;  dev[i].c[m.ch].right = m.right;
      dev[i].c[m.ch].below = m.below; dev[i].c[m.ch].rev   = m.rev;
      dev[i].c[m.ch].bright = m.bright ? m.bright : 100;
      // adopt the receiver's own order, but only if it is sane
      if (m.custom && orderValid(m.ord, dev[i].c[m.ch].px * dev[i].c[m.ch].py)) {
        memcpy(dev[i].c[m.ch].ord, m.ord, MAX_PANELS);
        dev[i].c[m.ch].custom = 1;
      } else {
        buildOrder(i, m.ch);
      }
      int si = surfOf(i, m.ch);
      strncpy(dev[i].s[si].text, m.text, sizeof(dev[i].s[si].text) - 1);
      dev[i].s[si].sizePx = m.sizePx;
      dev[i].s[si].yOff   = (int8_t)clampY(m.yOff);
      dev[i].s[si].modeSel  = m.modeSel;
      dev[i].s[si].font     = m.font;
      dev[i].s[si].speed    = m.speed ? m.speed : 40;
      adopted[i] |= bit;
      if (adopted[i] == ALL_CH) { applyFields(i); nextPush[i] = millis(); }
    } else if (lastSeen[i] == 0 || m.uptime + 2 < dev[i].rxUptime) {
      // First contact with a saved cabinet, or it restarted (uptime only
      // ever climbs, so a lower figure proves it): send it our copy.
      Serial.printf("[repair] %s restarted, pushing now\n", dev[i].name);
      pushDev(i);
    }
  }
  lastSeen[i] = millis();
  dev[i].rxUptime = m.uptime;
}

static void nowBegin() {
  rxQueue = xQueueCreate(48, sizeof(RxItem));
  esp_now_init();
  esp_now_register_recv_cb(onRecv);
  esp_now_register_send_cb(onSent);
  ensurePeer(BCAST);
  sendDiscover();
}

/* =====================================================================
   STORAGE
   ===================================================================== */
static void devsLoad() {
  prefs.begin("p10tx", true);
  // Settings saved by the earlier firmware: one block for all devices.
  size_t n = prefs.isKey("devs") ? prefs.getBytesLength("devs") : 0;
  if (n && n <= sizeof(dev) && n % sizeof(Dev) == 0) prefs.getBytes("devs", dev, n);
  for (int i = 0; i < MAX_DEV; i++) {
    char k[8];
    snprintf(k, sizeof(k), "d%d", i);
    if (prefs.isKey(k) && prefs.getBytesLength(k) == sizeof(Dev)) prefs.getBytes(k, &dev[i], sizeof(Dev));
    snprintf(k, sizeof(k), "m%d", i);
    if (prefs.isKey(k)) prefs.getBytes(k, fieldMap[i], NCH);
  }
  prefs.end();
  int c = 0;
  for (int i = 0; i < MAX_DEV; i++) if (dev[i].used) { ensurePeer(dev[i].mac); c++; }
  Serial.printf("[flash] %d device(s) restored\n", c);
  for (int i = 0; i < MAX_DEV; i++)
    if (dev[i].used) adopted[i] = ALL_CH;      // saved settings win
}
static void devsSave() {
  prefs.begin("p10tx", false);
  if (prefs.isKey("devs")) prefs.remove("devs");     // frees room for the new keys
  bool ok = true;
  for (int i = 0; i < MAX_DEV; i++) {
    char d[8], m[8];
    snprintf(d, sizeof(d), "d%d", i);
    snprintf(m, sizeof(m), "m%d", i);
    if (dev[i].used) {
      ok &= prefs.putBytes(d, &dev[i], sizeof(Dev)) == sizeof(Dev);
      ok &= prefs.putBytes(m, fieldMap[i], NCH) == NCH;
    } else {
      if (prefs.isKey(d)) prefs.remove(d);
      if (prefs.isKey(m)) prefs.remove(m);
    }
  }
  prefs.end();
  Serial.println(ok ? F("[flash] saved") : F("[flash] SAVE FAILED, storage full"));
}

/* =====================================================================
   DASHBOARD PAGE   (everything inline: the access point has no internet)
   ===================================================================== */
// The page itself lives in web_tx.h (HTML, CSS and JavaScript in one string).
/* =====================================================================
   WEB HANDLERS
   ===================================================================== */
static void jsonStr(String &j, const char *s) {
  for (const char *p = s; *p; p++) {
    char c = *p;
    if (c == '"' || c == '\\')        { j.concat('\\'); j.concat(c); }
    else if ((unsigned char)c < 0x20) { j.concat(' '); }
    else                              { j.concat(c); }
  }
}

#include "cloud.h"   // internet link - MUST be in the same sketch folder

static String devJson(int i) {
  String j;
  j.reserve(900);        // one allocation instead of dozens of reallocs
  j = "{\"i\":" + String(i) + ",";
  j += "\"mac\":\"" + macStr(dev[i].mac) + "\",";
  j += "\"f\":[" + String(fieldMap[i][0]) + "," + String(fieldMap[i][1]) + "],";
  j += "\"name\":\""; jsonStr(j, dev[i].name); j += "\",";
  j += "\"on\":"    + String(isOnline(i) ? 1 : 0) + ",";
  j += "\"link\":"  + String(dev[i].linkMode) + ",";
  j += "\"spi\":"   + String(dev[i].spiMHz)   + ",";
  j += "\"ident\":" + String(dev[i].ident)    + ",";
  j += "\"sent\":"  + String(nSent[i]) + ",";
  j += "\"ack\":"   + String(nAck[i])  + ",";
  j += "\"fail\":"  + String(nFail[i]) + ",";
  j += "\"rxup\":"  + String(dev[i].rxUptime) + ",";
  j += "\"c\":[";
  for (int c = 0; c < NCH; c++) {
    if (c) j += ",";
    j += "{\"px\":"    + String(dev[i].c[c].px)
       + ",\"py\":"    + String(dev[i].c[c].py)
       + ",\"custom\":" + String(dev[i].c[c].custom)
       + ",\"ord\":["; 
    for (int k = 0; k < dev[i].c[c].px * dev[i].c[c].py; k++) {
      if (k) j += ",";
      j += String(dev[i].c[c].ord[k]);
    }
    j += "]"
       + String(",\"serp\":")  + String(dev[i].c[c].serp)
       + ",\"right\":" + String(dev[i].c[c].right)
       + ",\"below\":" + String(dev[i].c[c].below)
       + ",\"rev\":"   + String(dev[i].c[c].rev)
       + ",\"bright\":"+ String(dev[i].c[c].bright) + "}";
  }
  j += "],\"s\":[";
  for (int c = 0; c < NCH; c++) {
    if (c) j += ",";
    j += "{\"text\":\""; jsonStr(j, dev[i].s[c].text);
    j += "\",\"font\":" + String(dev[i].s[c].font)
       + ",\"szpx\":" + String(dev[i].s[c].sizePx)
       + ",\"yoff\":" + String(dev[i].s[c].yOff)
       + ",\"mode\":"   + String(dev[i].s[c].modeSel)
       + ",\"speed\":"  + String(dev[i].s[c].speed) + "}";
  }
  j += "]}";
  return j;
}

static String allJson() {
  String j = "{\"up\":" + String((unsigned)(millis() / 1000)) +
             ",\"heap\":" + String((unsigned)ESP.getFreeHeap()) +
             ",\"net\":" + netJson() + ",\"devs\":[";
  bool first = true;
  for (int i = 0; i < MAX_DEV; i++)
    if (dev[i].used) { if (!first) j += ","; j += devJson(i); first = false; }
  j += "]}";
  return j;
}

// Apply one argument to one device/channel. Node-level keys ignore ch.
static void applyArg(int i, int c, const String &k, const String &v) {
  int si = surfOf(i, c);
  if      (k == "name")   { if (v.length()) {
                              strncpy(dev[i].name, v.c_str(), sizeof(dev[i].name) - 1);
                              dev[i].name[sizeof(dev[i].name) - 1] = 0; } }
  else if (k == "link")   { int x = v.toInt(); if (x >= 0 && x <= 3) dev[i].linkMode = x; }
  else if (k == "spi")    { dev[i].spiMHz = constrain(v.toInt(), 1, 20); }
  else if (k == "ident")  { dev[i].ident  = v.toInt() ? 1 : 0; }
  else if (k == "px")     { dev[i].c[c].px = constrain(v.toInt(), 1, 32); }
  else if (k == "py")     { dev[i].c[c].py = constrain(v.toInt(), 1, 32); }
  else if (k == "serp")   { dev[i].c[c].serp  = v.toInt() ? 1 : 0; buildOrder(i, c); }
  else if (k == "right")  { dev[i].c[c].right = v.toInt() ? 1 : 0; buildOrder(i, c); }
  else if (k == "below")  { dev[i].c[c].below = v.toInt() ? 1 : 0; buildOrder(i, c); }
  else if (k == "rev")    { dev[i].c[c].rev   = v.toInt() ? 1 : 0; buildOrder(i, c); }
  else if (k == "ordreset") { buildOrder(i, c); }
  else if (k == "swap")   { int comma = v.indexOf(',');
                            if (comma > 0)
                              swapModules(i, c, v.substring(0, comma).toInt() - 1,
                                                v.substring(comma + 1).toInt() - 1); }
  else if (k == "bright") { dev[i].c[c].bright = constrain(v.toInt(), 1, 100);
                            if (dev[i].linkMode)       // joined: both channels
                              for (int x = 0; x < NCH; x++)
                                dev[i].c[x].bright = dev[i].c[c].bright; }
  else if (k == "text")   { strncpy(dev[i].s[si].text, v.c_str(),
                                    sizeof(dev[i].s[si].text) - 1);
                            dev[i].s[si].text[sizeof(dev[i].s[si].text) - 1] = 0; }
  else if (k == "szpx")   { dev[i].s[si].sizePx = constrain(v.toInt(), 0, 255); }
  else if (k == "yoff")   { dev[i].s[si].yOff = (int8_t)clampY(v.toInt()); }
  else if (k == "ydy")    { dev[i].s[si].yOff = (int8_t)clampY((long)dev[i].s[si].yOff + clampY(v.toInt())); }
  else if (k == "font")   { dev[i].s[si].font = constrain(v.toInt(), 0, GFONT_COUNT - 1); }
  else if (k == "mode")   { dev[i].s[si].modeSel  = constrain(v.toInt(), 0, 2); }
  else if (k == "speed")  { dev[i].s[si].speed    = constrain(v.toInt(), 10, 500); }
  else if (k == "field")  { fieldMap[i][surfOf(i, c)] = constrain(v.toInt(), 0, FIELD_COUNT); }
}

// All arguments of one request, for one device. The grid is validated as a
// pair at the end: going from 2x16 to 8x2 passes through 8x16 in between.
// A grid that would exceed the receiver's buffer budget is refused.
static void applyRequest(int i, int c) {
  const uint8_t px = dev[i].c[c].px, py = dev[i].c[c].py;
  for (int a = 0; a < server.args(); a++) {
    String k = server.argName(a);
    if (k != "dev" && k != "ch") applyArg(i, c, k, server.arg(a));
  }
  if (dev[i].c[c].px * dev[i].c[c].py > MAX_PANELS) {
    dev[i].c[c].px = px; dev[i].c[c].py = py;
  } else if (dev[i].c[c].px != px || dev[i].c[c].py != py) {
    buildOrder(i, c);
  }
  applyFields(i);
}

static void handleSet() {
  int target = server.hasArg("dev") ? server.arg("dev").toInt() : -2;
  int c      = server.hasArg("ch")  ? constrain(server.arg("ch").toInt(), 0, NCH - 1) : 0;

  if (target == -1) { for (int i = 0; i < MAX_DEV; i++) if (dev[i].used) applyRequest(i, c); }
  else if (target >= 0 && target < MAX_DEV && dev[target].used) applyRequest(target, c);
  if (target == -1) pushAll();
  else if (target >= 0 && target < MAX_DEV && dev[target].used) pushDev(target);
  server.send(200, "application/json", allJson());
}

static void handleWifi() {
  const String ssid = server.arg("ssid"), match = server.arg("match"), ap = server.arg("appass");
  if (match.length() && !setMatch(match)) {
    server.send(400, "text/plain", "That is not a live page link or match code");
    return;
  }
  if (ap.length() && (ap.length() < 8 || ap.length() >= sizeof(apPass))) {
    server.send(400, "text/plain", "The P10-CONTROL password needs 8 to 63 characters");
    return;
  }
  if (ssid.length()) { netAdd(ssid.c_str(), server.arg("pass").c_str()); lastErr[0] = 0; }
  if (ap.length()) strlcpy(apPass, ap.c_str(), sizeof(apPass));
  cloudSave();
  server.send(200, "application/json", allJson());
  if (ap.length()) {                       // the phone has to join again
    delay(500);
    WiFi.softAP(AP_SSID, apPass, lastChan);
  }
}

// Setup mode -> online mode. Everything on the page is saved first.
static void goOnline() {
  if (!netCount) { Serial.println(F("[mode] save a Wi-Fi network first")); return; }
  devsSave();
  restartInto(false);
}

static void webBegin() {
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/devs", []() { server.send(200, "application/json", allJson()); });
  server.on("/fonts", []() {
    String j = "["; j.reserve(600);
    for (int i = 0; i < GFONT_COUNT; i++) {
      const GFontMeta &m = GFONT_META[i];
      if (i) j += ",";
      j += "{\"n\":\"" + String(m.name) + "\",\"h\":" + String(m.height)
         + ",\"f\":" + String(m.first) + ",\"c\":" + String(m.count) + "}";
    }
    j += "]";
    server.send(200, "application/json", j);
  });
  server.on("/set", handleSet);
  server.on("/scan", []() { server.send(200, "application/json", scanJson(server.hasArg("start"))); });
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/forgetnet", HTTP_POST, []() {
      netForget(server.arg("ssid").c_str());
      cloudSave();
      server.send(200, "application/json", allJson()); });
  server.on("/online", HTTP_POST, []() {
      if (!netCount) { server.send(400, "text/plain", "Save a Wi-Fi network first"); return; }
      server.send(200, "text/plain", "ok");
      delay(500);
      goOnline(); });
  server.on("/discover", []() { sendDiscover();
                                server.send(200, "application/json", allJson()); });
  server.on("/push", []() {
      int d = server.hasArg("dev") ? server.arg("dev").toInt() : -1;
      if (d == -1) pushAll(); else if (d >= 0 && d < MAX_DEV) pushDev(d);
      server.send(200, "application/json", allJson()); });
  server.on("/forget", []() {
      int d = server.hasArg("dev") ? server.arg("dev").toInt() : -2;
      if (d >= 0 && d < MAX_DEV && dev[d].used) {
        esp_now_del_peer(dev[d].mac);
        memset(&dev[d], 0, sizeof(dev[d]));
        memset(fieldMap[d], 0, sizeof(fieldMap[d]));
        adopted[d] = 0;
        lastSeen[d] = 0; nSent[d] = nAck[d] = nFail[d] = 0;
        devsSave();
      }
      server.send(200, "application/json", allJson()); });
  server.on("/save", []() { devsSave();
                            server.send(200, "application/json", allJson()); });
  server.onNotFound([]() { server.sendHeader("Location", "/");
                           server.send(302, "text/plain", ""); });
  server.begin();
}

/* =====================================================================
   SETUP / LOOP
   ===================================================================== */
void setup() {
  Serial.begin(115200);
  delay(300);
  memset(dev, 0, sizeof(dev));
  modeBegin();
  cloudLoad();
  setupMode = takeSetupRequest() || netCount == 0;

  WiFi.persistent(false);
  if (setupMode) {
    WiFi.mode(WIFI_AP_STA);                // STA is only used to list networks
    ensureApPassword();
    WiFi.softAP(AP_SSID, apPass, lastChan);  // same channel as online: receivers stay put
    WiFi.setSleep(false);
  } else {
    WiFi.mode(WIFI_STA);
    ensureApPassword();
    cloudBegin();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(lastChan, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);
  }

  nowBegin();
  devsLoad();
  if (setupMode) webBegin();

  Serial.printf("\n=== P10 TRANSMITTER, %s MODE ===\n", setupMode ? "SETUP" : "ONLINE");
  Serial.printf("mac      %s\n", WiFi.macAddress().c_str());
  Serial.printf("protocol v%d, %u bytes/packet, 2 channels per receiver\n",
                PROTO_VER, (unsigned)sizeof(Msg));
  if (setupMode) {
    Serial.printf("\n  1. join WiFi  \"%s\"   password  %s\n", AP_SSID, apPass);
    Serial.printf("  2. open       http://%s/\n", WiFi.softAPIP().toString().c_str());
  } else {
    Serial.println(F("hold the button 2 seconds for setup mode"));
  }
}

void loop() {
  if (setupMode) server.handleClient();

  static RxItem it;
  while (xQueueReceive(rxQueue, &it, 0) == pdTRUE) handleRx(it.mac, it.m);

  if (setupMode) digitalWrite(LED_PIN, HIGH);
  else           cloudLoop();              // also drives the LED

  if (modeButtonUsed()) {
    if (setupMode) goOnline();
    else           restartInto(true);
  }
  if (buttonHeld) ledBlink(40, 80);        // held long enough: let go

  uint32_t now = millis();
  for (int i = 0; i < MAX_DEV; i++) {
    if (!dev[i].used) continue;
    if (retries[i] && now >= nextRetry[i]) {
      uint8_t r = retries[i];
      pushDev(i);
      retries[i] = r;
      if (retries[i] >= 3) retries[i] = 0;
    }
    if (isOnline(i) && now >= nextPush[i]) pushDev(i);
  }

  static uint32_t lastDisc = 0;
  if (now - lastDisc > 1000) { lastDisc = now; sendDiscover(); }   // receivers look for this
}
