/* =====================================================================
   cloud.h - saved Wi-Fi networks and the internet score
   ---------------------------------------------------------------------
   PUT THIS FILE IN THE SAME FOLDER AS TX_dashboard.ino.
   Needs two libraries (Arduino IDE > Library Manager):
       PubSubClient  by Nick O'Leary
       Crypto        by Rhys Weatherley

   In online mode the transmitter joins one of the saved networks, listens
   for the score on HiveMQ and writes each value to the receiver channel
   that was set to show it. The receivers never touch the internet.

   The broker is public, so anyone can publish to the topic. Every message
   is signed by the scorer's device (Ed25519) and dropped here unless the
   signature matches the match code.

   Included by the sketch after pushDev(), because it uses dev[].
   ===================================================================== */
#pragma once
#include <PubSubClient.h>
#include <Ed25519.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "rootca.h"

#define AP_PASS        "JCboard@2026"    // password of the P10-CONTROL network
// Where the website records which match is on. Public to read, and only a
// signed-in scorer can write it (firestore.rules).
#define MATCH_URL      "https://firestore.googleapis.com/v1/projects/jc-scoreboard-65814/databases/(default)/documents/liveScores/current"
#define MATCH_RETRY_MS 15000

#define MQTT_HOST      "broker.hivemq.com"
#define MQTT_PORT      1883              // data is public; the signature protects it
#define MQTT_PREFIX    "jcsb/v1/"
#define MAX_NETS       5
#define WIFI_TRY_MS    15000
#define WIFI_REST_MS   20000             // after every saved network has failed
#define MQTT_RETRY_MS  15000

// Same order as hardwareFields() in the web app (src/live/hardware.js)
// and as FIELDS in web_tx.h.
#define FIELD_COUNT    19
#define FIELD_LEN      41

struct WifiNet { char ssid[33]; char pass[65]; };

static WiFiClient   netClient;
static PubSubClient mqtt(netClient);

static WifiNet  nets[MAX_NETS];          // newest or last used first
static int      netCount     = 0;
static char     matchId[44]  = "";       // public key, base64url; looked up
static char     lastErr[80]  = "";       // why going online failed last time
static uint8_t  lastChan     = ESPNOW_CHANNEL;

static char     fields[FIELD_COUNT][FIELD_LEN];
static bool     haveFields   = false;
static uint64_t lastSeq      = 0;

/* ---------- stored settings ---------- */
static void cloudSave() {
  prefs.begin("p10net", false);
  prefs.putInt("count", netCount);
  for (int i = 0; i < netCount; i++) {
    char k[4];
    snprintf(k, sizeof(k), "s%d", i); prefs.putString(k, nets[i].ssid);
    snprintf(k, sizeof(k), "p%d", i); prefs.putString(k, nets[i].pass);
  }
  prefs.putString("match", matchId);
  prefs.putString("err", lastErr);
  prefs.putUChar("chan", lastChan);
  prefs.end();
}

static void cloudLoad() {
  prefs.begin("p10net", true);
  netCount = constrain((int)prefs.getInt("count", 0), 0, MAX_NETS);
  for (int i = 0; i < netCount; i++) {
    char k[4];
    snprintf(k, sizeof(k), "s%d", i); prefs.getString(k, nets[i].ssid, sizeof(nets[i].ssid));
    snprintf(k, sizeof(k), "p%d", i); prefs.getString(k, nets[i].pass, sizeof(nets[i].pass));
  }
  if (prefs.isKey("match"))  prefs.getString("match", matchId, sizeof(matchId));
  if (prefs.isKey("err"))    prefs.getString("err", lastErr, sizeof(lastErr));
  lastChan = constrain((int)prefs.getUChar("chan", ESPNOW_CHANNEL), 1, 13);
  prefs.end();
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

/* ---------- score -> receivers ---------- */
// Copies the values into the channels that show them. True when text changed.
static bool applyFields(int i) {
  if (!haveFields || !dev[i].used) return false;
  bool changed = false;
  const int channels = dev[i].linkMode ? 1 : NCH;    // joined: one surface
  for (int c = 0; c < channels; c++) {
    const int f = fieldMap[i][c];
    if (f < 1 || f > FIELD_COUNT) continue;          // 0 = typed by hand
    char *text = dev[i].s[c].text;
    if (strncmp(text, fields[f - 1], sizeof(dev[i].s[c].text)) == 0) continue;
    strlcpy(text, fields[f - 1], sizeof(dev[i].s[c].text));
    changed = true;
  }
  return changed;
}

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

// Message:  signature \n sequence \n value1 \n ... value19
// The signature covers everything after the first line.
static void onScore(char *topic, uint8_t *payload, unsigned int len) {
  (void)topic;
  const char *msg = (const char *)payload;
  const char *nl = (const char *)memchr(msg, '\n', len);
  if (!nl) return;
  uint8_t sig[64], key[32];
  if (!b64url(msg, nl - msg, sig, sizeof(sig))) return;
  if (!b64url(matchId, strlen(matchId), key, sizeof(key))) return;
  const char *body = nl + 1;
  const size_t bodyLen = len - (body - msg);
  if (!Ed25519::verify(sig, key, body, bodyLen)) {
    Serial.println(F("[score] bad signature, ignored"));
    return;
  }

  static char next[FIELD_COUNT][FIELD_LEN];
  uint64_t seq = 0;
  const char *p = body, *end = body + bodyLen;
  while (p < end && *p >= '0' && *p <= '9') seq = seq * 10 + (*p++ - '0');
  if (seq < lastSeq) return;                         // older than what we have
  for (int f = 0; f < FIELD_COUNT; f++) {
    if (p >= end || *p != '\n') return;              // wrong number of values
    p++;
    int n = 0;
    while (p < end && *p != '\n') { if (n < FIELD_LEN - 1) next[f][n++] = *p; p++; }
    next[f][n] = 0;
  }
  lastSeq = seq;
  memcpy(fields, next, sizeof(fields));
  haveFields = true;

  // loop() sends them, spaced out so the radio queue is not flooded.
  int k = 0;
  for (int i = 0; i < MAX_DEV; i++)
    if (applyFields(i)) nextPush[i] = millis() + 10 * k++;
}

/* ---------- online mode ---------- */
static void cloudBegin() {
  WiFi.setAutoReconnect(false);        // constant retries would disturb ESP-NOW
  WiFi.setSleep(false);                // power saving loses ESP-NOW packets
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onScore);
  mqtt.setBufferSize(1536);
  mqtt.setSocketTimeout(3);
  mqtt.setKeepAlive(30);
}

// Asks the website's database which match is on. The code is remembered, so
// the panels still work if this fails.
static bool fetchMatch() {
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

  int at = body.indexOf("\"stringValue\"");       // { "id": { "stringValue": "..." } }
  if (at >= 0) at = body.indexOf('"', body.indexOf(':', at));
  const String id = at >= 0 ? body.substring(at + 1, body.indexOf('"', at + 1)) : String();
  uint8_t key[32];
  if (id.length() != 43 || !b64url(id.c_str(), 43, key, sizeof(key))) {
    Serial.printf("[match] no code yet (http %d). Open the score editor once\n", status);
    return false;
  }
  if (id != matchId) {                              // a different match: start over
    strcpy(matchId, id.c_str());
    mqtt.disconnect();
    lastSeq = 0;
    cloudSave();
  }
  Serial.println(F("[match] code up to date"));
  return true;
}

// Tries the saved networks in turn until one joins, then stays with it.
static void cloudLoop() {
  static int      at = 0;
  static bool     trying = false, up = false;
  static bool     looked = false;
  static uint32_t since = 0, wifiNext = 0, mqttNext = 0, lookNext = 0;
  if (!netCount) return;
  const uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    ledBlink(100, 200);
    if (up) {                          // the link dropped: start again
      up = false;
      WiFi.disconnect();
      wifiNext = now + 1000;
    } else if (trying && now - since > WIFI_TRY_MS) {
      snprintf(lastErr, sizeof(lastErr), "%s %s", nets[at].ssid,
               WiFi.status() == WL_NO_SSID_AVAIL ? "was not found" : "did not join: check the password and signal");
      Serial.printf("[wifi] %s\n", lastErr);
      cloudSave();
      WiFi.disconnect();               // give the radio back to the receivers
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
    lastChan = WiFi.channel();
    lastErr[0] = 0;
    cloudSave();
    Serial.printf("[wifi] joined %s, ip %s, channel %d\n", nets[0].ssid,
                  WiFi.localIP().toString().c_str(), lastChan);
  }

  if (!looked && (int32_t)(now - lookNext) >= 0) {  // once after every start
    lookNext = now + MATCH_RETRY_MS;
    looked = fetchMatch();
  }
  if (!matchId[0]) { ledBlink(600, 1200); return; }
  if (!mqtt.connected()) {
    ledBlink(600, 1200);
    if ((int32_t)(now - mqttNext) < 0) return;
    mqttNext = now + MQTT_RETRY_MS;
    String id = "jcsb-tx-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    if (!mqtt.connect(id.c_str())) {
      Serial.printf("[mqtt] connect failed, state %d\n", mqtt.state());
      return;
    }
    String topic = String(MQTT_PREFIX) + matchId + "/hw";
    mqtt.subscribe(topic.c_str(), 1);
    Serial.println(F("[mqtt] connected, waiting for the score"));
  }
  ledBlink(60, 3000);
  mqtt.loop();
}

/* ---------- setup page ---------- */
static String netJson() {
  String j = "{\"saved\":[";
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
