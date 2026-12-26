/* =====================================================================
   link.h - the text link to the radio board (see Esp32/Radio/uartlink.h
   for the message list)
   ---------------------------------------------------------------------
   Wiring (cross it): gateway GPIO17 (TX) -> radio GPIO16 (RX)
                      gateway GPIO16 (RX) <- radio GPIO17 (TX)   plus GND

   The radio board owns the cabinets. This file only keeps a COPY of each
   cabinet's last report, to show on the dashboard, and passes commands on.
   ===================================================================== */
#pragma once
#include <ArduinoJson.h>
#include "proto.h"

#define LINK_RX_PIN   16
#define LINK_TX_PIN   17
#define RADIO_LOST_MS 10000       // no message for this long: radio board not responding

static char    linkBuf[LINK_LINE_MAX];
static int     linkLen = 0;
static bool    skipping = false;

static String  cabCopy[MAX_CAB];  // each cabinet's "d" object, as the radio board sent it
static bool    cabHave[MAX_CAB];
static char    cabId[MAX_CAB][CAB_ID_LEN];

static uint32_t radioLastMs = 0;  // 0 = never heard
static uint32_t radioUp = 0;
static int      radioCabs = 0, radioOnline = 0;
static bool     radioFull = false;

// Defined in match.h: sends the last accepted score again, always or only when
// the radio board has another one.
static void scoreResend();
static void scoreCheck(uint64_t radioSeq);

static bool radioAlive() { return radioLastMs && millis() - radioLastMs < RADIO_LOST_MS; }

static void linkBegin() {
  Serial2.setRxBufferSize(8192);           // several cabinets while the page is being served
  Serial2.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);
}

static void linkSend(JsonDocument &d) {
  serializeJson(d, Serial2);
  Serial2.print('\n');
}

// {"cmd":"hello"} {"cmd":"discover"} {"cmd":"save"} and {"cmd":"push"|"forget","id":...}
static void linkCommand(const char *name, const char *id) {   // id may be nullptr
  JsonDocument d;
  if      (!strcmp(name, "hello"))    d["cmd"] = "hello";
  else if (!strcmp(name, "discover")) d["cmd"] = "discover";
  else if (!strcmp(name, "save"))     d["cmd"] = "save";
  else if (!strcmp(name, "push"))     d["cmd"] = "push";
  else if (!strcmp(name, "forget"))   d["cmd"] = "forget";
  else return;
  if (id) d["id"] = id;
  linkSend(d);
}

/* ---------- radio board to gateway ---------- */
static void linkLine(char *line) {
  JsonDocument doc;
  if (deserializeJson(doc, line) != DeserializationError::Ok) {
    Serial.printf("[link] bad json (%d bytes)\n", (int)strlen(line));
    return;
  }
  const char *t = doc["t"] | "";
  radioLastMs = millis() | 1;

  if (strcmp(t, "cab") == 0) {
    JsonObject o = doc["d"].as<JsonObject>();
    int i = o["i"] | -1;
    if (o.isNull() || i < 0 || i >= MAX_CAB) return;
    cabCopy[i] = "";
    serializeJson(o, cabCopy[i]);
    cabHave[i] = true;
    strlcpy(cabId[i], o["id"] | "", sizeof(cabId[i]));
  } else if (strcmp(t, "offline") == 0) {
    if (doc["gone"] | 0) {                    // forgotten on the radio board
      const char *id = doc["id"] | "";
      for (int i = 0; i < MAX_CAB; i++)
        if (cabHave[i] && strncmp(cabId[i], id, CAB_ID_LEN - 1) == 0) { cabHave[i] = false; cabCopy[i] = ""; }
    }
  } else if (strcmp(t, "hb") == 0) {
    radioUp = doc["up"] | 0;
    radioCabs = doc["cabs"] | 0;
    radioOnline = doc["online"] | 0;
    radioFull = (doc["full"] | 0) != 0;
    scoreCheck(doc["seq"] | (uint64_t)0);
  } else if (strcmp(t, "ready") == 0) {
    Serial.println(F("[link] radio board started"));
    scoreResend();                            // it may have lost power: give it the score again
  }
}

static void linkPoll() {
  while (Serial2.available()) {
    char c = (char)Serial2.read();
    if (c == '\n' || c == '\r') {
      if (skipping) { skipping = false; linkLen = 0; continue; }
      if (linkLen > 0) { linkBuf[linkLen] = 0; linkLine(linkBuf); linkLen = 0; }
    } else if (skipping) {
      // dropping the rest of an over-long line
    } else if (linkLen < LINK_LINE_MAX - 1) {
      linkBuf[linkLen++] = c;
    } else {
      skipping = true;
      linkLen = 0;
    }
  }
}

/* ---------- JSON for the page ---------- */
static String devsJson(const String &netPart, const String &matchPart) {
  size_t need = 400 + netPart.length() + matchPart.length();     // one piece of memory, not twenty
  for (int i = 0; i < MAX_CAB; i++) if (cabHave[i]) need += cabCopy[i].length() + 1;
  String j;
  j.reserve(need);
  j += "{\"up\":" + String((unsigned)(millis() / 1000)) +
             ",\"heap\":" + String((unsigned)ESP.getFreeHeap()) +
             ",\"net\":" + netPart + ",\"match\":" + matchPart +
             ",\"radio\":{\"ok\":" + String(radioAlive() ? 1 : 0) +
             ",\"up\":" + String(radioUp) + ",\"cabs\":" + String(radioCabs) +
             ",\"online\":" + String(radioOnline) + ",\"full\":" + String(radioFull ? 1 : 0) +
             "},\"devs\":[";
  bool first = true;
  for (int i = 0; i < MAX_CAB; i++) {
    if (!cabHave[i]) continue;
    if (!first) j += ",";
    j += cabCopy[i];
    first = false;
  }
  j += "]}";
  return j;
}
