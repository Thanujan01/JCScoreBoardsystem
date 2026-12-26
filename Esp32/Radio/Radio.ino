/* =====================================================================
   Radio.ino  --  RADIO BOARD  (ESP32-S3 #2)
   ---------------------------------------------------------------------
   Talks ESP-NOW to the 19 cabinet receivers and nothing else. It never
   joins Wi-Fi, so it sits on ONE fixed channel (ESPNOW_CHANNEL in proto.h)
   for ever and the receivers never have to hunt for it.

   The gateway board (Gateway.ino) does Wi-Fi, the internet and the
   dashboard, and talks to this board over a wire: see uartlink.h.

   WHAT THIS BOARD KEEPS
   Every cabinet by its ID (set in the receiver's cabinet.h), its settings,
   and the last score, all in flash. If the gateway or the internet goes
   away the panels keep their score and this board keeps re-sending it.

   HOW A CABINET IS HANDLED
   1. It announces {ID, name, score value, settings} every 3 s.
   2. A new ID takes a free slot and adopts what the cabinet reports.
      A known ID keeps its saved settings and is sent them.
   3. No packet for 8 s: offline. Back with a lower uptime: it restarted,
      and is sent its state at once.
   4. A new score is copied only into cabinets whose text changed.
   5. A cabinet answers every state with what it now shows. No answer, or an
      older one: that channel is sent again, a few times and further apart.

   WIRING   GPIO17 (TX) -> gateway GPIO16 (RX)
            GPIO16 (RX) <- gateway GPIO17 (TX)       common GND
   BOARD    ESP32S3 Dev Module, USB CDC On Boot: Enabled
   LIBS     ArduinoJson v7
   FILES    proto.h, fonts.h (copies of Esp32/shared/), cabinets.h, uartlink.h
   ===================================================================== */
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_idf_version.h"
#include "uartlink.h"            // also pulls in proto.h and cabinets.h

static_assert(sizeof(Msg) == 244, "Msg must match the receivers");

// A received packet waiting for loop(). See onRecv().
typedef struct { uint8_t mac[6]; Msg m; } RxItem;

static const uint8_t BCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
static QueueHandle_t rxQueue = nullptr;

/* =====================================================================
   ESP-NOW
   ===================================================================== */
static void ensurePeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;                           // 0 = whatever the radio is on now
  p.encrypt = false;
  p.ifidx = WIFI_IF_STA;                   // this board runs station mode, never connected
  esp_err_t e = esp_now_add_peer(&p);
  if (e != ESP_OK) Serial.printf("[now] add_peer failed 0x%X\n", e);
}

static void sendChecked(const uint8_t *mac, const Msg &m, const char *what) {
  esp_err_t e = esp_now_send(mac, (const uint8_t *)&m, sizeof(m));
  if (e != ESP_OK) Serial.printf("[now] %s to %s FAILED 0x%X\n", what, macStr(mac).c_str(), e);
}

#define ACK_MS     200     // no answer for this long: send again (doubles each time, 1 s at most)
#define FAIL_MS    30      // the radio itself reported a failure: no need to wait that long
#define MAX_TRIES  6       // then leave it to the regular push every REPUSH_MS

static inline uint32_t backoff(uint32_t first, uint8_t n) { return min(first << n, (uint32_t)1000); }

// Joined channels all carry the text and style of their first one, so
// whichever packet arrives first paints the same picture.
static void sendState(int i, uint8_t channels) {
  for (int c = 0; c < cab[i].nch; c++) {
    if (!(channels & (1 << c))) continue;
    int si = surfOf(i, c);
    Msg m; memset(&m, 0, sizeof(m));
    m.magic = PROTO_MAGIC; m.type = MSG_STATE; m.ver = PROTO_VER;
    m.ch = c;
    m.flags = ESPNOW_CHANNEL;              // receivers follow this: always the same
    m.linkMode = cab[i].linkMode; m.spiMHz = cab[i].spiMHz; m.ident = cab[i].ident; m.flip = cab[i].flip;
    strlcpy(m.id, cab[i].id, sizeof(m.id));
    strlcpy(m.name, cab[i].name, sizeof(m.name));
    m.field = cab[i].field[c];
    m.px = cab[i].c[c].px;   m.py = cab[i].c[c].py;
    m.custom = cab[i].c[c].custom;
    memcpy(m.ord, cab[i].c[c].ord, MAX_PANELS);
    m.serp = cab[i].c[c].serp;   m.right = cab[i].c[c].right;
    m.below = cab[i].c[c].below; m.rev = cab[i].c[c].rev;
    m.bright = cab[i].c[c].bright;
    m.sizePx = cab[i].s[si].sizePx;
    m.yOff   = cab[i].s[si].yOff;
    m.modeSel  = cab[i].s[si].modeSel;
    m.font     = cab[i].s[si].font;
    m.speed    = cab[i].s[si].speed;
    strlcpy(m.text, cab[i].s[si].text, sizeof(m.text));
    ensurePeer(cab[i].mac);
    sendChecked(cab[i].mac, m, "state");
  }
  nSent[i]++;
  ackDue[i] = millis() + backoff(ACK_MS, tries[i]);
}

// Sends EVERY channel, and starts waiting for the answers.
static void pushCab(int i) {
  if (i < 0 || i >= MAX_CAB || !cab[i].used || adopted[i] != allCh(cab[i].nch)) return;
  tries[i] = 0;
  waitAck[i] = allCh(cab[i].nch);
  sendState(i, waitAck[i]);
  nextPush[i] = millis() + REPUSH_MS;
}

// True when a cabinet's answer shows it has what this board wants it to have.
// A receiver too old to know the font keeps answering another one: after the
// first such answer (oldFont) that no longer counts against it.
static bool sameState(int i, const Msg &m) {
  const auto &c = cab[i].c[m.ch];
  const auto &s = cab[i].s[surfOf(i, m.ch)];
  const uint8_t bit = 1 << m.ch;
  return m.linkMode == cab[i].linkMode && m.ident == cab[i].ident && m.flip == cab[i].flip
      && m.px == c.px && m.py == c.py && m.bright == c.bright
      && m.serp == c.serp && m.right == c.right && m.below == c.below && m.rev == c.rev
      && m.custom == c.custom && (!c.custom || memcmp(m.ord, c.ord, min(c.px * c.py, MAX_PANELS)) == 0)
      && (m.font == s.font || (oldFont[i] & bit))
      && m.sizePx == s.sizePx && m.yOff == s.yOff && m.modeSel == s.modeSel && m.speed == s.speed
      && strncmp(m.text, s.text, sizeof(m.text) - 1) == 0;
}

static void sendDiscover() {
  Msg m; memset(&m, 0, sizeof(m));
  m.magic = PROTO_MAGIC; m.type = MSG_DISCOVER; m.ver = PROTO_VER;
  m.flags = ESPNOW_CHANNEL;
  ensurePeer(BCAST);
  sendChecked(BCAST, m, "discover");
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5,4,0)
static void onSent(const wifi_tx_info_t *info, esp_now_send_status_t st) {
  const uint8_t *mac = info->des_addr;
#else
static void onSent(const uint8_t *mac, esp_now_send_status_t st) {
#endif
  int i = cabFindMac(mac);
  if (i < 0) return;
  if (st == ESP_NOW_SEND_SUCCESS) nAck[i]++;
  else { nFail[i]++; ackDue[i] = millis() + backoff(FAIL_MS, tries[i]); }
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
  if (it.m.ch >= MAX_CH) return;
  xQueueSend(rxQueue, &it, 0);
}

// What a cabinet reports the first time we hear from it: take it over, so
// finding a cabinet never blanks it.
static void adoptFrom(int i, const Msg &m) {
  cab[i].linkMode = linkValid(m.linkMode, cab[i].nch) ? m.linkMode : 0;
  cab[i].spiMHz   = m.spiMHz ? m.spiMHz : 4;
  cab[i].ident    = m.ident <= TEST_MAX ? m.ident : 0;
  cab[i].flip     = m.flip < outMapCount(cab[i].nch) ? m.flip : 0;
  cab[i].c[m.ch].px = m.px ? m.px : 1;
  cab[i].c[m.ch].py = m.py ? m.py : 1;
  cab[i].c[m.ch].serp  = m.serp;  cab[i].c[m.ch].right = m.right;
  cab[i].c[m.ch].below = m.below; cab[i].c[m.ch].rev   = m.rev;
  cab[i].c[m.ch].bright = m.bright ? m.bright : 100;
  if (m.custom && orderValid(m.ord, cab[i].c[m.ch].px * cab[i].c[m.ch].py)) {
    memcpy(cab[i].c[m.ch].ord, m.ord, MAX_PANELS);
    cab[i].c[m.ch].custom = 1;
  } else {
    buildOrder(i, m.ch);
  }
  int si = surfOf(i, m.ch);
  strlcpy(cab[i].s[si].text, m.text, sizeof(cab[i].s[si].text));
  cab[i].s[si].sizePx = m.sizePx;
  cab[i].s[si].yOff   = (int8_t)clampY(m.yOff);
  cab[i].s[si].modeSel = m.modeSel;
  cab[i].s[si].font    = fontFix(m.font);
  cab[i].s[si].speed   = m.speed ? m.speed : 40;
}

static void handleRx(const uint8_t *mac, const Msg &m) {
  if (!idValid(m.id)) return;              // not a cabinet, or a damaged packet
  const int nch = (m.flags == 3) ? 3 : 2;  // outputs on its board; older firmware sends 0
  if (m.ch >= nch) return;
  int i = cabFind(m.id);
  if (i < 0) {
    i = cabAdd(m.id, nch);
    if (i < 0) {                           // all 19 slots used by other IDs
      if (!tableFull) { tableFull = true; Serial.printf("[found] table full, ignoring %s\n", m.id); }
      return;
    }
    memcpy(cab[i].mac, mac, 6);
    ensurePeer(mac);
    Serial.printf("[found] %s  \"%s\"  %s\n", cab[i].id, m.name, macStr(mac).c_str());
  }

  if (memcmp(cab[i].mac, mac, 6) != 0) {
    if (cabOnline(i)) {                    // two boards claim one ID: keep the first, say so
      if (!dupUntil[i] || (int32_t)(dupUntil[i] - millis()) <= 0) {
        Serial.printf("[dup] %s is announced by two boards (%s and %s)\n", cab[i].id,
                      macStr(cab[i].mac).c_str(), macStr(mac).c_str());
        linkCab(i);
      }
      dupUntil[i] = millis() + 30000;
      return;
    }
    // The old board is silent: a replacement flashed with the same ID takes over.
    if (esp_now_is_peer_exist(cab[i].mac)) esp_now_del_peer(cab[i].mac);
    memcpy(cab[i].mac, mac, 6);
    ensurePeer(mac);
    lastSeen[i] = 0;                       // first contact with this board: send it the saved state
    Serial.printf("[swap] %s now at %s\n", cab[i].id, macStr(mac).c_str());
  }

  if (m.type == MSG_ANNOUNCE) {
    if (nch != cab[i].nch) {
      // Same ID, other kind of board (2 outputs became 3, or back). The saved
      // layout describes wiring that is gone, so take what the new one reports.
      Serial.printf("[swap] %s now has %d outputs, using its own layout\n", cab[i].id, nch);
      cabReset(i, nch);
      oldFont[i] = 0;
    }
    cleanName(cab[i].name, m.name, sizeof(cab[i].name));
    cab[i].field[m.ch] = (m.field <= FIELD_COUNT) ? m.field : 0;   // always from the cabinet's own code
    const uint8_t bit = 1 << m.ch;
    if (!(adopted[i] & bit)) {
      adoptFrom(i, m);
      adopted[i] |= bit;
      if (adopted[i] == allCh(cab[i].nch)) { applyFields(i); nextPush[i] = millis(); markDirty(); }
    } else if (lastSeen[i] == 0 || m.uptime + 2 < cab[i].rxUptime) {
      // First contact with a saved cabinet, or it restarted (uptime only ever
      // climbs, so a lower figure proves it): send it our copy.
      Serial.printf("[repair] %s restarted, pushing now\n", cab[i].id);
      applyFields(i);
      pushCab(i);
    } else if (applyFields(i)) {
      nextPush[i] = millis();              // its code now shows a different value
    }
  }
  if (m.type == MSG_ACK && adopted[i] == allCh(cab[i].nch)) {      // see oldFont in cabinets.h
    const uint8_t bit = 1 << m.ch;
    if (sameState(i, m)) waitAck[i] &= ~bit;
    if (m.font != cab[i].s[surfOf(i, m.ch)].font) oldFont[i] |= bit; else oldFont[i] &= ~bit;
  }
  lastSeen[i] = millis();
  cab[i].rxUptime = m.uptime;
}

static void nowBegin() {
  rxQueue = xQueueCreate(48, sizeof(RxItem));
  if (esp_now_init() != ESP_OK) { Serial.println(F("!! esp_now_init failed")); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_register_send_cb(onSent);
  ensurePeer(BCAST);
  for (int i = 0; i < MAX_CAB; i++) {
    static const uint8_t none[6] = {0,0,0,0,0,0};
    if (cab[i].used && memcmp(cab[i].mac, none, 6) != 0) ensurePeer(cab[i].mac);
  }
}

/* =====================================================================
   SETUP / LOOP
   ===================================================================== */
void setup() {
  setCpuFrequencyMhz(160);                 // plenty for this board, and cooler than 240
  Serial.begin(115200);
  delay(300);
  memset(cab, 0, sizeof(cab));
  cabLoad();
  linkBegin();

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);                     // never connected: only the radio is used
  WiFi.setSleep(false);                    // it must hear the cabinets at any moment
  esp_wifi_set_promiscuous(true);          // needed to pin the channel
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);

  nowBegin();
  sendDiscover();
  linkReady();

  Serial.printf("\n=== P10 RADIO BOARD ===\n");
  Serial.printf("mac %s   channel %d   protocol v%d, %u bytes/packet\n",
                WiFi.macAddress().c_str(), ESPNOW_CHANNEL, PROTO_VER, (unsigned)sizeof(Msg));
}

void loop() {
  linkPoll();

  // Sleeps until a packet comes, which ends the wait at once. 2 ms at most: the
  // UART and the timers below are looked at in between.
  static RxItem it;
  if (xQueueReceive(rxQueue, &it, pdMS_TO_TICKS(2)) == pdTRUE)
    do handleRx(it.mac, it.m); while (xQueueReceive(rxQueue, &it, 0) == pdTRUE);

  const uint32_t now = millis();
  for (int i = 0; i < MAX_CAB; i++) {
    if (!cab[i].used) continue;
    const bool on = cabOnline(i);
    if (on && (int32_t)(now - nextPush[i]) >= 0) pushCab(i);
    else if (waitAck[i] && (int32_t)(now - ackDue[i]) >= 0) {
      if (!on || tries[i] >= MAX_TRIES) waitAck[i] = 0;
      else { tries[i]++; sendState(i, waitAck[i]); }
    }
    if (on != wasOnline[i]) {              // went offline, or came (back) online
      wasOnline[i] = on;
      if (!on) { linkOffline(cab[i].id, false); Serial.printf("[offline] %s\n", cab[i].id); }
      linkCab(i);
    }
  }

  static uint32_t lastDisc = 0, lastHb = 0, lastCab = 0;
  static int nextCab = 0;
  if (now - lastDisc > 1000) { lastDisc = now; sendDiscover(); }      // receivers look for this
  if (now - lastHb > HEARTBEAT_MS) { lastHb = now; linkHeartbeat(); }
  if (now - lastCab > 400) {               // refresh one cabinet's numbers at a time
    lastCab = now;
    for (int k = 0; k < MAX_CAB; k++) {
      nextCab = (nextCab + 1) % MAX_CAB;
      if (cab[nextCab].used) { linkCab(nextCab); break; }
    }
  }
  if (saveDirty && (int32_t)(now - saveAt) >= 0) cabSave();
}
