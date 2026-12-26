/* =====================================================================
   uartlink.h - the text link to the gateway board
   ---------------------------------------------------------------------
   One JSON object per line, LINK_BAUD, 8N1.
   Wiring (cross it): radio GPIO17 (TX) -> gateway GPIO16 (RX)
                      radio GPIO16 (RX) <- gateway GPIO17 (TX)   plus GND

   gateway to radio:
     {"cmd":"score","seq":N,"new":0|1,"f":[19 strings]}
     {"cmd":"set","id":"BOWLN"|"*","ch":0,"a":{"font":2,"bold":1,"szpx":30,"text":"HI",...}}
     {"cmd":"push","id":"BOWLN"|"*"}   {"cmd":"forget","id":"BOWLN"}
     {"cmd":"discover"}  {"cmd":"save"}  {"cmd":"hello"}
   radio to gateway:
     {"t":"ready"}                        sent at start
     {"t":"cab","d":{...}}                one cabinet, on any change and on hello
     {"t":"offline","id":"BOWLN"}         add "gone":1 when forgotten
     {"t":"hb","up":s,"heap":n,"cabs":n,"online":n,"seq":n,"full":0|1}   every 3 s
   ===================================================================== */
#pragma once
#include <ArduinoJson.h>
#include "proto.h"
#include "cabinets.h"

#define LINK_RX_PIN 16
#define LINK_TX_PIN 17

// Defined in Radio.ino.
static void pushCab(int i);
static void sendDiscover();

static char linkBuf[LINK_LINE_MAX];
static int  linkLen = 0;
static bool skipping = false;          // inside a line that was too long: drop up to its newline

static void linkBegin() {
  Serial2.setRxBufferSize(4096);           // holds a score while flash is written
  Serial2.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);
}

static void linkSend(JsonDocument &d) {
  serializeJson(d, Serial2);
  Serial2.print('\n');
}

static void linkCab(int i) {
  JsonDocument d;
  cabJson(i, d);
  linkSend(d);
}

static void linkReady() {
  JsonDocument d;
  d["t"] = "ready";
  linkSend(d);
}

static void linkOffline(const char *id, bool gone) {
  JsonDocument d;
  d["t"] = "offline";
  d["id"] = id;
  if (gone) d["gone"] = 1;
  linkSend(d);
}

static void linkHeartbeat() {
  int online = 0, used = 0;
  for (int i = 0; i < MAX_CAB; i++) { if (cab[i].used) used++; if (cabOnline(i)) online++; }
  JsonDocument d;
  d["t"] = "hb";
  d["up"] = (uint32_t)(millis() / 1000);
  d["heap"] = (uint32_t)ESP.getFreeHeap();
  d["cabs"] = used;
  d["online"] = online;
  d["seq"] = lastSeq;
  d["full"] = tableFull ? 1 : 0;
  linkSend(d);
}

/* ---------- gateway to radio ---------- */
static void cmdScore(JsonDocument &doc) {
  JsonArray arr = doc["f"].as<JsonArray>();
  if (arr.isNull() || arr.size() != FIELD_COUNT) return;     // wrong number of values: keep the last good score
  uint64_t seq = doc["seq"] | (uint64_t)0;
  if (!doc["new"].as<bool>() && haveScore && seq < lastSeq) return;   // older than what we have
  int f = 0;
  bool differs = !haveScore;
  for (JsonVariant v : arr) {
    const char *s = v.as<const char *>();
    char one[FIELD_LEN];
    strlcpy(one, s ? s : "", FIELD_LEN);
    if (strncmp(one, lastValues[f], FIELD_LEN) != 0) differs = true;
    strlcpy(lastValues[f++], one, FIELD_LEN);
  }
  // The scorer repeats the same score every 10 s: only a real change ends a test.
  if (differs) for (int i = 0; i < MAX_CAB; i++) for (int c = 0; c < MAX_CH; c++) testOn[i][c] = false;
  lastSeq = seq;
  haveScore = true;
  if (differs) markDirty();
  int k = 0;
  for (int i = 0; i < MAX_CAB; i++)
    if (cab[i].used && applyFields(i)) nextPush[i] = millis() + 10UL * k++;   // spaced so the radio queue is not flooded
}

static void cmdSet(JsonDocument &doc) {
  const char *id = doc["id"] | "";
  const int c = constrain((int)(doc["ch"] | 0), 0, MAX_CH - 1);
  JsonObject args = doc["a"].as<JsonObject>();
  if (args.isNull()) return;
  const bool all = strcmp(id, "*") == 0;
  int n = 0;
  for (int i = 0; i < MAX_CAB; i++) {
    if (!cab[i].used) continue;
    if (!all && strncmp(cab[i].id, id, CAB_ID_LEN - 1) != 0) continue;
    if (c >= cab[i].nch) continue;              // this cabinet has no such channel
    const uint8_t px = cab[i].c[c].px, py = cab[i].c[c].py;
    for (JsonPair kv : args) {
      const char *k = kv.key().c_str();
      if (!strcmp(k, "text"))      cabText(i, c, kv.value().as<const char *>() ? kv.value().as<const char *>() : "");
      else if (!strcmp(k, "swap")) cabSwap(i, c, kv.value().as<const char *>() ? kv.value().as<const char *>() : "");
      else                         cabApply(i, c, k, kv.value().as<long>());
    }
    // The grid is checked as a pair at the end: 2x16 to 8x2 passes through 8x16.
    if (cab[i].c[c].px * cab[i].c[c].py > MAX_PANELS) { cab[i].c[c].px = px; cab[i].c[c].py = py; }
    else if (cab[i].c[c].px != px || cab[i].c[c].py != py) buildOrder(i, c);
    applyFields(i);
    if (all) nextPush[i] = millis() + 10UL * n++;   // spaced: 19 cabinets at once overflow the radio queue
    else     pushCab(i);
    linkCab(i);
  }
  markDirty();
}

static void cmdPush(JsonDocument &doc) {
  const char *id = doc["id"] | "*";
  const bool all = strcmp(id, "*") == 0;
  int n = 0;
  for (int i = 0; i < MAX_CAB; i++) {
    if (!cab[i].used) continue;
    if (all) nextPush[i] = millis() + 10UL * n++;
    else if (strncmp(cab[i].id, id, CAB_ID_LEN - 1) == 0) pushCab(i);
  }
}

static void cmdForget(JsonDocument &doc) {
  const char *id = doc["id"] | "";
  int i = cabFind(id);
  if (i < 0) return;
  uint8_t mac[6]; memcpy(mac, cab[i].mac, 6);
  char gone[CAB_ID_LEN]; strlcpy(gone, cab[i].id, sizeof(gone));
  if (esp_now_is_peer_exist(mac)) esp_now_del_peer(mac);
  cabForget(i);
  tableFull = false;
  linkOffline(gone, true);
  cabSave();
}

static void cmdHello() {
  linkReady();
  for (int i = 0; i < MAX_CAB; i++) if (cab[i].used) linkCab(i);
  linkHeartbeat();
}

static void linkLine(char *line) {
  JsonDocument doc;
  if (deserializeJson(doc, line) != DeserializationError::Ok) {
    Serial.printf("[link] bad json (%d bytes)\n", (int)strlen(line));
    return;
  }
  const char *cmd = doc["cmd"] | "";
  if      (strcmp(cmd, "score") == 0)    cmdScore(doc);
  else if (strcmp(cmd, "set") == 0)      cmdSet(doc);
  else if (strcmp(cmd, "push") == 0)     cmdPush(doc);
  else if (strcmp(cmd, "forget") == 0)   cmdForget(doc);
  else if (strcmp(cmd, "discover") == 0) sendDiscover();
  else if (strcmp(cmd, "save") == 0)     cabSave();
  else if (strcmp(cmd, "hello") == 0)    cmdHello();
}

static void linkPoll() {
  while (Serial2.available()) {
    char c = (char)Serial2.read();
    if (c == '\n' || c == '\r') {
      if (skipping) { skipping = false; linkLen = 0; continue; }   // the long line ends here
      if (linkLen > 0) { linkBuf[linkLen] = 0; linkLine(linkBuf); linkLen = 0; }
    } else if (skipping) {
      // dropping the rest of an over-long line
    } else if (linkLen < LINK_LINE_MAX - 1) {
      linkBuf[linkLen++] = c;
    } else {
      skipping = true;                  // too long: drop it, and its tail, up to the next newline
      linkLen = 0;
      Serial.println(F("[link] line too long, dropped"));
    }
  }
}
