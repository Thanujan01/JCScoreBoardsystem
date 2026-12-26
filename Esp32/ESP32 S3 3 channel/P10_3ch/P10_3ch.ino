/* =====================================================================
   P10_3ch.ino  --  P10 3-CHANNEL DISPLAY CONTROLLER  (ESP32-S3)
   ---------------------------------------------------------------------
   Drives up to three chains of P10 HUB12 panels (channel A, B, C) from one
   ESP32-S3. Use each chain as its own display, or join two or all three into
   one bigger display. The board makes its own Wi-Fi network and a control page.

   USE
     1. Flash this sketch.
     2. Join the Wi-Fi network  P10-3CH   (password in config.h)
     3. Open  http://192.168.4.1   (a phone may offer to open it by itself)
     4. Pick a layout, type a message, set the number of panels on each output.

   BOARD     ESP32S3 Dev Module, USB CDC On Boot: Enabled, core 2.0.17 or 3.x
             Flash: whatever your module has. PSRAM can stay disabled.
   LIBRARIES none to install (WiFi, WebServer, DNSServer, Preferences come
             with the ESP32 core)
   FILES     config.h  driver.h  paint.h  scene.h  settings.h  web.h
             web_page.h  fonts.h   - all in THIS folder, next to this file

   WIRING    see the pin table in config.h and README.md
   ===================================================================== */
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "config.h"
#include "driver.h"
#include "paint.h"
#include "scene.h"
#include "settings.h"
#include "web.h"

/* =====================================================================
   The app task runs on core 0 with Wi-Fi: the web page, drawing text and
   saving. Core 1 is left to the scan (driver.h), so only a flash write here
   can make a row late. loop() has nothing to do.
   ===================================================================== */
static void appTask(void *) {
  wifiBegin();
  webBegin();
  Serial.printf("\n=== P10 3-CHANNEL DISPLAY ===\n");
  Serial.printf("network \"%s\"  password \"%s\"\n", AP_SSID, strlen(AP_PASS) >= 8 ? AP_PASS : "(open)");
  Serial.printf("open http://%s/\n", WiFi.softAPIP().toString().c_str());

  uint32_t lastAdapt = 0;
  for (;;) {
    server.handleClient();
    dnsServer.processNextRequest();
    animate();

    const uint32_t now = millis();
    if (saveDue && (int32_t)(now - saveDue) >= 0) settingsSave();
    if (now - lastAdapt > 1000) {
      lastAdapt = now;
      phaseAdapt();
    }
    delay(1);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  driverBegin();                               // pins dark, scan task and timers made, nothing running yet
  settingsLoad();                              // layout, wiring, panels, messages
  setClkLevel(clkLevel);
  applyOutMap();                               // masks for the saved wiring
  for (int i = 0; i < NCH; i++) {
    setGrid(ch[i], ch[i].panelsX, ch[i].panelsY);
    applySavedOrder(i);
  }
  relayout();
  applyAll();
  blankTimerUpdate();
  tickStart();                                 // the panels start scanning here

  for (int i = 0; i < NCH; i++)
    Serial.printf("[channel %c] %d x %d panels = %d x %d LEDs, output %d\n", 'A' + i,
                  ch[i].panelsX, ch[i].panelsY, ch[i].logW, ch[i].logH, outMap[i] + 1);

  // Wi-Fi, the page and drawing live on core 0; core 1 keeps only the scan.
  xTaskCreatePinnedToCore(appTask, "app", 12288, nullptr, 2, nullptr, 0);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
