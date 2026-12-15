/* =====================================================================
   mode.h - online / setup mode, the button and the LED
   ---------------------------------------------------------------------
   PUT THIS FILE IN THE SAME FOLDER AS TX_dashboard.ino.

   ONLINE (normal)  joins your Wi-Fi, receives the score from the internet.
   SETUP (offline)  its own network "P10-CONTROL" with the web page.

   Hold the button for 2 seconds, then let go, to switch. The board restarts
   into the other mode (about 2 s). The receivers keep showing the score.

   LED   on                     setup mode
         fast blink             online, looking for Wi-Fi
         slow blink             Wi-Fi joined, reaching the score server
         short flash every 3 s  online and listening
         flicker                button held long enough, let go
   ===================================================================== */
#pragma once
#include <Preferences.h>

#define BUTTON_PIN      0      // the BOOT button on the board
#define BUTTON_PIN_EXT  27     // optional button of your own, wired to GND
#define LED_PIN         2      // on-board LED
#define HOLD_MS         2000

static bool setupMode  = false;
static bool buttonHeld = false;

static void modeBegin() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(BUTTON_PIN_EXT, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
}

// Set by restartInto() and used once, so a power cut always comes back online.
static bool takeSetupRequest() {
  Preferences p;
  p.begin("p10mode", false);
  const bool wanted = p.getBool("setup", false);
  if (wanted) p.putBool("setup", false);
  p.end();
  return wanted;
}

static void restartInto(bool setup) {
  Preferences p;
  p.begin("p10mode", false);
  p.putBool("setup", setup);
  p.end();
  Serial.printf("[mode] restarting in %s mode\n", setup ? "SETUP" : "ONLINE");
  delay(200);
  ESP.restart();
}

// True once, when the button was held for HOLD_MS and then released. It has
// to be seen released first, so a button stuck at power-up does nothing.
static bool modeButtonUsed() {
  static bool armed = false;
  static uint32_t since = 0;
  const bool down = digitalRead(BUTTON_PIN) == LOW || digitalRead(BUTTON_PIN_EXT) == LOW;
  if (!down) {
    const bool used = buttonHeld;
    buttonHeld = false;
    armed = true;
    since = 0;
    return used;
  }
  if (!armed) return false;
  if (!since) since = millis() | 1;
  else if (millis() - since >= HOLD_MS) buttonHeld = true;
  return false;
}

static void ledBlink(uint32_t onMs, uint32_t periodMs) {
  digitalWrite(LED_PIN, millis() % periodMs < onMs ? HIGH : LOW);
}
