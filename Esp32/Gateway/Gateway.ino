/* =====================================================================
   Gateway.ino  --  GATEWAY BOARD  (ESP32-S3 #1)
   ---------------------------------------------------------------------
   The internet side of the scoreboard. It never touches the panels or the
   radio: it hands everything to the radio board (Radio.ino) over a wire.

     web app -> HiveMQ -> THIS BOARD -> UART -> radio board -> ESP-NOW -> cabinets

   DOES   * its own network (P10-CONTROL) with the dashboard in Offline mode (and
            until the router is joined); switched off once Online mode is connected,
            then the dashboard is at the gateway's router address (serial monitor)
          * Online mode: joins the saved router, finds the match, receives
            the signed score and checks it
          * the dashboard: every cabinet by ID and name, its panel layout,
            font, size, position and brightness
   DOES NOT   keep cabinet settings (the radio board does), or drive panels

   MODES    Online / Offline, switched on the page or by holding BOOT 3 s.
   FIRST USE
     1. Copy secrets.example.h to secrets.h and edit it (optional).
     2. Flash. Read the dashboard password on the serial monitor (115200).
     3. Join "P10-CONTROL", open http://192.168.4.1
     4. Add your router under Wi-Fi, then press Online.

   BOARD    ESP32S3 Dev Module, USB CDC On Boot: Enabled
   LIBS     ArduinoJson v7, PubSubClient (Nick O'Leary), Crypto (Rhys Weatherley)
   FILES    proto.h, fonts.h (copies of Esp32/shared/), net.h, link.h,
            match.h, web_gw.h, rootca.h, secrets.h (yours, not committed)
   ===================================================================== */
#include <WiFi.h>
#include <WebServer.h>
#include "net.h"

#define FONT_METADATA_ONLY 1             // the page needs font names and heights, not bitmaps
#include "fonts.h"
#include "web_gw.h"                      // dashboard page
#include "link.h"
#include "match.h"

#define MODE_BTN_PIN  0                  // BOOT button
#define MODE_BTN_HOLD 3000UL

static WebServer server(80);

/* =====================================================================
   WEB HANDLERS
   ===================================================================== */
static String allJson() { return devsJson(netJson(), matchJson()); }

static void sendAll() { server.send(200, "application/json", allJson()); }

static bool idArgOk(const String &id, bool allowStar) {
  if (allowStar && id == "*") return true;
  if (id.length() < 1 || id.length() >= CAB_ID_LEN) return false;
  for (unsigned i = 0; i < id.length(); i++) {
    char c = id[i];
    if (c < 0x21 || c > 0x7E || c == '"' || c == '\\') return false;
  }
  return true;
}

// Every argument except id and ch becomes one setting for that cabinet.
// "text" and "swap" are strings, everything else is a whole number.
static void handleSet() {
  const String id = server.arg("id");
  if (!idArgOk(id, true)) { server.send(400, "text/plain", "bad id"); return; }
  JsonDocument d;
  d["cmd"] = "set";
  d["id"] = id;
  d["ch"] = constrain(server.arg("ch").toInt(), 0, MAX_CH - 1);
  JsonObject a = d["a"].to<JsonObject>();
  for (int i = 0; i < server.args(); i++) {
    const String k = server.argName(i);
    if (k == "id" || k == "ch") continue;
    if (k == "text" || k == "swap") a[k] = server.arg(i);
    else                            a[k] = server.arg(i).toInt();
  }
  linkSend(d);
  sendAll();
}

static void handleWifi() {
  const String ssid = server.arg("ssid");
  if (ssid.length()) {
    netAdd(ssid.c_str(), server.arg("pass").c_str());
    lastErr[0] = 0;
    netSave();
  }
  sendAll();
}

static void webBegin() {
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/devs", []() { sendAll(); });
  server.on("/fonts", []() {
    String j = "["; j.reserve(1200);
    for (int i = 0; i < GFONT_COUNT; i++) {
      if (!fontExists(i)) continue;          // removed
      const GFontMeta &m = GFONT_META[i];
      if (j.length() > 1) j += ",";
      j += "{\"i\":" + String(i) + ",\"n\":\"" + String(m.name) + "\",\"h\":" + String(m.height)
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
      netSave();
      sendAll(); });
  server.on("/mode", HTTP_POST, []() {
      netSetMode(server.arg("mode").toInt());
      sendAll(); });
  server.on("/discover", []() { linkCommand("discover", nullptr); sendAll(); });
  server.on("/push", []() {
      const String id = server.hasArg("id") ? server.arg("id") : String("*");
      if (idArgOk(id, true)) linkCommand("push", id.c_str());
      sendAll(); });
  server.on("/forget", []() {
      const String id = server.arg("id");
      if (idArgOk(id, false)) linkCommand("forget", id.c_str());
      sendAll(); });
  server.on("/save", []() { linkCommand("save", nullptr); sendAll(); });
  server.onNotFound([]() { server.sendHeader("Location", "/");
                           server.send(302, "text/plain", ""); });
  server.enableDelay(false);               // loop() has its own pause
  server.begin();
}

/* =====================================================================
   SETUP / LOOP
   ===================================================================== */
// Hold BOOT for 3 s to switch between Online and Offline.
static void modeButton() {
  static bool down = false;
  static uint32_t since = 0;
  if (digitalRead(MODE_BTN_PIN) != LOW) { down = false; return; }
  if (!down) { down = true; since = millis(); return; }
  if (millis() - since >= MODE_BTN_HOLD) {
    down = false;
    since = millis();
    netSetMode(operationMode == MODE_ONLINE ? MODE_OFFLINE : MODE_ONLINE);
    Serial.printf("[mode] %s\n", operationMode == MODE_ONLINE ? "ONLINE" : "OFFLINE");
  }
}

void setup() {
  setCpuFrequencyMhz(160);                 // cooler than 240, and fast enough for all of this
  Serial.begin(115200);
  delay(300);
  pinMode(MODE_BTN_PIN, INPUT_PULLUP);
  netLoad();
  netBegin();
  linkBegin();
  matchBegin();
  webBegin();
  linkCommand("hello", nullptr);           // ask the radio board for everything it knows

  Serial.printf("\n=== P10 GATEWAY, %s MODE ===\n", operationMode == MODE_ONLINE ? "ONLINE" : "OFFLINE");
  Serial.printf("dashboard network \"%s\"  password \"%s\"\n", AP_SSID_DEFAULT, apPass);
  Serial.printf("open http://%s/\n", WiFi.softAPIP().toString().c_str());
  Serial.println(F("hold BOOT 3 seconds to switch between online and offline"));
}

void loop() {
  server.handleClient();
  linkPoll();
  netLoop();
  matchLoop();
  modeButton();

  // The radio board may have been powered up after us: keep asking until it answers.
  static uint32_t lastHello = 0;
  if (!radioAlive() && millis() - lastHello > 5000) {
    lastHello = millis();
    linkCommand("hello", nullptr);
  }
  delay(1);                                // lets the processor rest
}
