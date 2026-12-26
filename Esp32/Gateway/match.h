/* =====================================================================
   match.h - which match is on, and the signed score from HiveMQ
   ---------------------------------------------------------------------
   The scorer's page records the match code in Firestore (liveScores/current,
   public to read). The score arrives on the public broker, signed with the
   scorer's key (Ed25519). The code IS the public key, so a message is only
   accepted if its signature matches the match code.

   message  = signature \n sequence \n value1 \n ... value19
   The signature covers everything after the first line.

   A valid score is passed to the radio board once, over the wire.
   ===================================================================== */
#pragma once
#include <PubSubClient.h>
#include <Ed25519.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "rootca.h"
#include "net.h"
#include "link.h"

#ifndef FIREBASE_PROJECT_ID
  #define FIREBASE_PROJECT_ID "jc-scoreboard-65814"
#endif
#define MATCH_URL        "https://firestore.googleapis.com/v1/projects/" FIREBASE_PROJECT_ID "/databases/(default)/documents/liveScores/current"
#define MATCH_RETRY_MS   15000       // until it is found
#define MATCH_RECHECK_MS 300000      // then, so a new match is noticed without a restart
#define MQTT_PREFIX      "jcsb/v1/"  // same as VITE_MQTT_TOPIC_PREFIX in the web app
#define MQTT_RETRY_MS    2000        // doubles after every failure ...
#define MQTT_RETRY_MAX   15000       // ... up to this

static WiFiClient       plainClient;
static WiFiClientSecure tlsClient;
static PubSubClient     mqtt;

static char     matchId[44]  = "";   // public key, base64url
static bool     matchNew     = false; // the next score must reset the radio board's sequence
static uint64_t lastSeq      = 0;
static uint32_t scoreAtMs    = 0;     // last accepted score, 0 = none yet

static char     lastValues[FIELD_COUNT][FIELD_LEN];
static bool     haveValues   = false;

/* ---------- decoding ---------- */
static bool b64url(const char *in, int inLen, uint8_t *out, int outLen) {
  uint32_t acc = 0;
  int bits = 0, n = 0;
  for (int i = 0; i < inLen; i++) {
    char c = in[i];
    int v = (c >= 'A' && c <= 'Z') ? c - 'A'
          : (c >= 'a' && c <= 'z') ? c - 'a' + 26
          : (c >= '0' && c <= '9') ? c - '0' + 52
          : c == '-' ? 62 : c == '_' ? 63 : -1;
    if (v < 0) return false;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (n >= outLen) return false;
      out[n++] = (uint8_t)(acc >> bits);
    }
  }
  return n == outLen;
}

// True when the message is signed with the match code's key, has exactly the
// sequence and 19 values, and is not older than the last one accepted.
static bool scoreAccept(const char *msg, size_t len, uint64_t &seq, char values[FIELD_COUNT][FIELD_LEN]) {
  const char *nl = (const char *)memchr(msg, '\n', len);
  if (!nl) return false;
  uint8_t sig[64], key[32];
  if (!b64url(msg, nl - msg, sig, sizeof(sig))) return false;
  if (!b64url(matchId, strlen(matchId), key, sizeof(key))) return false;
  const char *body = nl + 1;
  const size_t bodyLen = len - (body - msg);
  if (!Ed25519::verify(sig, key, body, bodyLen)) {
    Serial.println(F("[score] bad signature, ignored"));
    return false;
  }

  uint64_t s = 0;
  const char *p = body, *end = body + bodyLen;
  while (p < end && *p >= '0' && *p <= '9') s = s * 10 + (*p++ - '0');
  if (s < lastSeq) return false;                     // older than what we have
  for (int f = 0; f < FIELD_COUNT; f++) {
    if (p >= end || *p != '\n') return false;        // wrong number of values
    p++;
    int n = 0;
    while (p < end && *p != '\n') { if (n < FIELD_LEN - 1) values[f][n++] = *p; p++; }
    values[f][n] = 0;
  }
  if (p < end) return false;                         // more than 19 values
  seq = s;
  return true;
}

/* ---------- to the radio board ---------- */
static void scoreSend(bool reset) {
  JsonDocument d;
  d["cmd"] = "score";
  d["seq"] = lastSeq;
  d["new"] = reset ? 1 : 0;
  JsonArray f = d["f"].to<JsonArray>();
  for (int i = 0; i < FIELD_COUNT; i++) f.add(lastValues[i]);
  linkSend(d);
}

static void scoreResend() {
  if (haveValues) scoreSend(true);
}

// The radio board's heartbeat says which score it has. A line lost on the wire
// is put right here within 3 s instead of waiting for the scorer's page.
static void scoreCheck(uint64_t radioSeq) {
  if (haveValues && radioSeq != lastSeq) scoreResend();
}

static void onScore(char *topic, uint8_t *payload, unsigned int len) {
  (void)topic;
  static char next[FIELD_COUNT][FIELD_LEN];
  uint64_t seq = 0;
  if (!scoreAccept((const char *)payload, len, seq, next)) return;
  lastSeq = seq;
  memcpy(lastValues, next, sizeof(lastValues));
  haveValues = true;
  scoreAtMs = millis() | 1;
  scoreSend(matchNew);
  matchNew = false;
}

/* ---------- which match ---------- */
// Asks the website's database which match is on. True when it answered. The
// secure connection takes a second or more, so it runs in a task of its own and
// matchLoop() picks up the answer: a score arriving meanwhile is not held up.
enum { LOOK_IDLE, LOOK_BUSY, LOOK_FOUND, LOOK_FAILED };
static volatile uint8_t lookState = LOOK_IDLE;
static char lookId[44];                             // written by the task, read after LOOK_FOUND

static bool findMatch() {
  WiFiClientSecure tls;
  tls.setCACert(ROOT_CA);
  tls.setHandshakeTimeout(8);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (!http.begin(tls, MATCH_URL)) return false;
  const int status = http.GET();
  const String body = status == 200 ? http.getString() : String();
  http.end();

  int at = body.indexOf("\"stringValue\"");          // { "id": { "stringValue": "..." } }
  if (at >= 0) at = body.indexOf('"', body.indexOf(':', at));
  const String id = at >= 0 ? body.substring(at + 1, body.indexOf('"', at + 1)) : String();
  uint8_t key[32];
  if (id.length() != 43 || !b64url(id.c_str(), 43, key, sizeof(key))) {
    Serial.printf("[match] no code yet (http %d). Open the score editor once\n", status);
    return false;
  }
  strcpy(lookId, id.c_str());
  return true;
}

static void lookTask(void *) {
  lookState = findMatch() ? LOOK_FOUND : LOOK_FAILED;
  vTaskDelete(nullptr);
}

static void useMatch() {
  if (strcmp(lookId, matchId) != 0) {               // a different match: start over
    strcpy(matchId, lookId);
    mqtt.disconnect();                              // resubscribes to the new topic
    lastSeq = 0;
    haveValues = false;
    matchNew = true;
    gwPrefs.begin("p10gw", false);
    gwPrefs.putString("match", matchId);
    gwPrefs.end();
    Serial.println(F("[match] new match code"));
  }
}

static void matchBegin() {
  gwPrefs.begin("p10gw", true);
  if (gwPrefs.isKey("match")) gwPrefs.getString("match", matchId, sizeof(matchId));
  gwPrefs.end();
#if MQTT_TLS
  tlsClient.setInsecure();                          // the signature protects the data, not the broker
  mqtt.setClient(tlsClient);
#else
  mqtt.setClient(plainClient);
#endif
  mqtt.setServer(MQTT_HOST_DEFAULT, MQTT_PORT_DEFAULT);
  mqtt.setCallback(onScore);
  mqtt.setBufferSize(1536);
  mqtt.setSocketTimeout(3);
  mqtt.setKeepAlive(30);
}

// Runs in loop(). Does nothing offline.
static void matchLoop() {
  static uint32_t lookNext = 0, mqttNext = 0, mqttWait = MQTT_RETRY_MS;
  const uint32_t now = millis();

  if (!netOnline()) {
    if (mqtt.connected()) mqtt.disconnect();
    return;
  }

  if (lookState == LOOK_FOUND || lookState == LOOK_FAILED) {
    if (lookState == LOOK_FOUND) useMatch();
    lookNext = now + (lookState == LOOK_FOUND ? MATCH_RECHECK_MS : MATCH_RETRY_MS);
    lookState = LOOK_IDLE;
  } else if (lookState == LOOK_IDLE && (int32_t)(now - lookNext) >= 0) {
    lookState = LOOK_BUSY;
    if (xTaskCreatePinnedToCore(lookTask, "match", 10240, nullptr, 1, nullptr, 1) != pdPASS) lookState = LOOK_FAILED;
  }
  if (!matchId[0]) return;

  if (!mqtt.connected()) {
    if ((int32_t)(now - mqttNext) < 0) return;
    String id = "jcsb-gw-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    const bool ok = (MQTT_USER_DEFAULT[0])
        ? mqtt.connect(id.c_str(), MQTT_USER_DEFAULT, MQTT_PASS_DEFAULT)
        : mqtt.connect(id.c_str());
    if (!ok) {
      mqttNext = millis() + mqttWait;
      mqttWait = min(mqttWait * 2, (uint32_t)MQTT_RETRY_MAX);
      Serial.printf("[mqtt] connect failed, state %d\n", mqtt.state());
      return;
    }
    String topic = String(MQTT_PREFIX) + matchId + "/hw";
    mqtt.subscribe(topic.c_str(), 1);
    mqttWait = MQTT_RETRY_MS;
    Serial.println(F("[mqtt] connected, waiting for the score"));
  }
  mqtt.loop();
}

static String matchJson() {
  String j = "{\"code\":\""; j += matchId[0] ? String(matchId).substring(0, 8) + "..." : String("");
  j += "\",\"mqtt\":" + String(mqtt.connected() ? 1 : 0);
  j += ",\"age\":" + (scoreAtMs ? String((millis() - scoreAtMs) / 1000) : String("-1"));
  j += ",\"seq\":" + String((unsigned)(lastSeq % 1000000000ULL)) + "}";
  return j;
}
