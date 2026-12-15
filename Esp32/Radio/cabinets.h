/* =====================================================================
   cabinets.h - the radio board's table of cabinets
   ---------------------------------------------------------------------
   Cabinets are known by the ID in their own code (cabinet.h on the
   receiver), never by MAC. The MAC is only where to send, and it is
   learned from the packet, so a replacement board with the same ID simply
   takes over the saved settings.

   The table, every setting and the last score are kept in flash.
   ===================================================================== */
#pragma once
#include <Preferences.h>
#include <ArduinoJson.h>
#include "proto.h"

#define FONT_METADATA_ONLY 1     // only the font count is needed here
#include "fonts.h"

typedef struct {
  bool     used;
  uint8_t  mac[6];
  char     id[CAB_ID_LEN];
  char     name[CAB_NAME_LEN];
  uint8_t  linkMode, spiMHz, ident;
  struct { uint8_t px, py, serp, right, below, rev, bright;
           uint8_t ord[MAX_PANELS], custom; } c[NCH];
  struct { char text[160]; uint8_t sizePx, modeSel, font; uint16_t speed; int8_t yOff; } s[NCH];
  uint8_t  field[NCH];            // from the cabinet's code, refreshed on every announce
  uint32_t rxUptime;
} Cab;

#define ALL_CH ((1 << NCH) - 1)

static Cab      cab[MAX_CAB];
static uint8_t  adopted[MAX_CAB];            // channels that have reported since start
static uint32_t lastSeen[MAX_CAB], nextPush[MAX_CAB], nextRetry[MAX_CAB], dupUntil[MAX_CAB];
static uint8_t  retries[MAX_CAB];
static uint16_t nSent[MAX_CAB], nAck[MAX_CAB], nFail[MAX_CAB];
static bool     wasOnline[MAX_CAB];
static bool     tableFull = false;           // an ID was refused because all 19 slots are used

// The last score, kept so the panels come back after a power cut even with
// the gateway and the internet gone.
static char     lastValues[FIELD_COUNT][FIELD_LEN];
static uint64_t lastSeq = 0;
static bool     haveScore = false;

static Preferences prefs;

/* ---------- identity ---------- */
// Printable ASCII only, 1 to 7 characters, no quote or backslash.
static bool idValid(const char *id) {
  int n = 0;
  for (; n < CAB_ID_LEN && id[n]; n++)
    if (id[n] < 0x21 || id[n] > 0x7E || id[n] == '"' || id[n] == '\\') return false;
  return n >= 1 && n < CAB_ID_LEN;     // stopped at a terminator inside the 8 bytes
}

static void cleanName(char *dst, const char *src, size_t cap) {
  size_t n = 0;
  for (; src[n] && n < cap - 1; n++) {
    unsigned char ch = (unsigned char)src[n];
    dst[n] = (ch < 0x20 || ch > 0x7E || ch == '"' || ch == '\\') ? '?' : (char)ch;
  }
  dst[n] = 0;
}

static int cabFind(const char *id) {
  for (int i = 0; i < MAX_CAB; i++)
    if (cab[i].used && strncmp(cab[i].id, id, CAB_ID_LEN - 1) == 0) return i;
  return -1;
}
static int cabFindMac(const uint8_t *mac) {
  for (int i = 0; i < MAX_CAB; i++)
    if (cab[i].used && memcmp(cab[i].mac, mac, 6) == 0) return i;
  return -1;
}
static bool cabOnline(int i) {
  return cab[i].used && lastSeen[i] && (millis() - lastSeen[i] < OFFLINE_MS);
}
static String macStr(const uint8_t *m) {
  char b[18];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

/* ---------- panel order (identical rules to the receiver) ---------- */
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

static void buildOrder(int i, int c) {
  int px = cab[i].c[c].px, py = cab[i].c[c].py;
  if (px * py > MAX_PANELS) return;
  for (int gy = 0; gy < py; gy++)
    for (int gx = 0; gx < px; gx++)
      cab[i].c[c].ord[gy * px + gx] = (uint8_t)pathToModule(
          px, py, cab[i].c[c].serp, cab[i].c[c].right,
          cab[i].c[c].below, cab[i].c[c].rev, gx, gy);
  cab[i].c[c].custom = 0;
}

static bool swapModules(int i, int c, int a, int b) {
  int n = cab[i].c[c].px * cab[i].c[c].py;
  if (a == b || a < 0 || b < 0 || a >= n || b >= n) return false;
  uint8_t *o = cab[i].c[c].ord;
  int ia = -1, ib = -1;
  for (int k = 0; k < n; k++) { if (o[k] == a) ia = k; if (o[k] == b) ib = k; }
  if (ia < 0 || ib < 0) return false;
  uint8_t t = o[ia]; o[ia] = o[ib]; o[ib] = t;
  cab[i].c[c].custom = 1;
  return true;
}

static inline int clampY(long v) { return v < -127 ? -127 : (v > 127 ? 127 : (int)v); }
static int surfOf(int i, int c) { return cab[i].linkMode ? 0 : c; }

/* ---------- slots ---------- */
static int cabAdd(const char *id) {
  for (int i = 0; i < MAX_CAB; i++) {
    if (cab[i].used) continue;
    memset(&cab[i], 0, sizeof(cab[i]));
    cab[i].used = true;
    strlcpy(cab[i].id, id, sizeof(cab[i].id));
    for (int c = 0; c < NCH; c++) {
      cab[i].c[c].px = 1; cab[i].c[c].py = 1; cab[i].c[c].serp = 1;
      cab[i].c[c].bright = 100;
      buildOrder(i, c);
      cab[i].s[c].speed = 40;
    }
    adopted[i] = 0; lastSeen[i] = 0; nextPush[i] = 0; retries[i] = 0;
    nSent[i] = nAck[i] = nFail[i] = 0; wasOnline[i] = false; dupUntil[i] = 0;
    return i;
  }
  return -1;
}

static void cabForget(int i) {
  memset(&cab[i], 0, sizeof(cab[i]));
  adopted[i] = 0; lastSeen[i] = 0; retries[i] = 0; wasOnline[i] = false; dupUntil[i] = 0;
  nSent[i] = nAck[i] = nFail[i] = 0;
}

/* ---------- settings from the dashboard ---------- */
// One setting, one cabinet, one channel. Node-level keys ignore c. A cabinet's
// name and the score value it shows come from its own code, so they are not
// settable here.
static void cabApply(int i, int c, const char *k, long v) {
  int si = surfOf(i, c);
  if      (!strcmp(k, "link"))     { if (v >= 0 && v <= 3) cab[i].linkMode = v; }
  else if (!strcmp(k, "spi"))      { cab[i].spiMHz = constrain(v, 1, 20); }
  else if (!strcmp(k, "ident"))    { cab[i].ident = v ? 1 : 0; }
  else if (!strcmp(k, "px"))       { cab[i].c[c].px = constrain(v, 1, 32); }
  else if (!strcmp(k, "py"))       { cab[i].c[c].py = constrain(v, 1, 32); }
  else if (!strcmp(k, "serp"))     { cab[i].c[c].serp  = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "right"))    { cab[i].c[c].right = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "below"))    { cab[i].c[c].below = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "rev"))      { cab[i].c[c].rev   = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "ordreset")) { buildOrder(i, c); }
  else if (!strcmp(k, "bright"))   { cab[i].c[c].bright = constrain(v, 1, 100);
                                     if (cab[i].linkMode)
                                       for (int x = 0; x < NCH; x++) cab[i].c[x].bright = cab[i].c[c].bright; }
  else if (!strcmp(k, "szpx"))     { cab[i].s[si].sizePx = constrain(v, 0, 255); }
  else if (!strcmp(k, "yoff"))     { cab[i].s[si].yOff = (int8_t)clampY(v); }
  else if (!strcmp(k, "ydy"))      { cab[i].s[si].yOff = (int8_t)clampY((long)cab[i].s[si].yOff + clampY(v)); }
  else if (!strcmp(k, "font"))     { cab[i].s[si].font = constrain(v, 0, GFONT_COUNT - 1); }
  else if (!strcmp(k, "mode"))     { cab[i].s[si].modeSel = constrain(v, 0, 2); }
  else if (!strcmp(k, "speed"))    { cab[i].s[si].speed = constrain(v, 10, 500); }
}

// "swap" arrives as "a,b" (1-based panel numbers).
static void cabSwap(int i, int c, const char *v) {
  const char *comma = strchr(v, ',');
  if (comma) swapModules(i, c, atoi(v) - 1, atoi(comma + 1) - 1);
}

// Typed text only counts for a channel whose code says it shows no score value.
static void cabText(int i, int c, const char *v) {
  int si = surfOf(i, c);
  if (cab[i].field[c] != 0) return;
  strlcpy(cab[i].s[si].text, v, sizeof(cab[i].s[si].text));
}

/* ---------- score -> cabinets ---------- */
// Copies the values into the channels that show them. True when text changed.
static bool applyFields(int i) {
  if (!haveScore || !cab[i].used) return false;
  bool changed = false;
  const int channels = cab[i].linkMode ? 1 : NCH;    // joined: one surface
  for (int c = 0; c < channels; c++) {
    const int f = cab[i].field[c];
    if (f < 1 || f > FIELD_COUNT) continue;          // 0 = typed by hand
    char *text = cab[i].s[c].text;
    if (strncmp(text, lastValues[f - 1], sizeof(cab[i].s[c].text)) == 0) continue;
    strlcpy(text, lastValues[f - 1], sizeof(cab[i].s[c].text));
    changed = true;
  }
  return changed;
}

/* ---------- JSON for the gateway ---------- */
static void cabJson(int i, JsonDocument &d) {
  d["t"] = "cab";
  JsonObject o = d["d"].to<JsonObject>();
  o["i"] = i;
  o["id"] = cab[i].id;
  o["mac"] = macStr(cab[i].mac);
  o["name"] = cab[i].name;
  JsonArray f = o["f"].to<JsonArray>();
  for (int c = 0; c < NCH; c++) f.add(cab[i].field[c]);
  o["on"] = cabOnline(i) ? 1 : 0;
  o["dup"] = (dupUntil[i] && (int32_t)(dupUntil[i] - millis()) > 0) ? 1 : 0;
  o["link"] = cab[i].linkMode;
  o["spi"] = cab[i].spiMHz;
  o["ident"] = cab[i].ident;
  o["sent"] = nSent[i]; o["ack"] = nAck[i]; o["fail"] = nFail[i];
  o["rxup"] = cab[i].rxUptime;
  JsonArray ca = o["c"].to<JsonArray>();
  for (int c = 0; c < NCH; c++) {
    JsonObject x = ca.add<JsonObject>();
    x["px"] = cab[i].c[c].px; x["py"] = cab[i].c[c].py; x["custom"] = cab[i].c[c].custom;
    JsonArray ord = x["ord"].to<JsonArray>();
    for (int k = 0; k < cab[i].c[c].px * cab[i].c[c].py && k < MAX_PANELS; k++) ord.add(cab[i].c[c].ord[k]);
    x["serp"] = cab[i].c[c].serp; x["right"] = cab[i].c[c].right;
    x["below"] = cab[i].c[c].below; x["rev"] = cab[i].c[c].rev;
    x["bright"] = cab[i].c[c].bright;
  }
  JsonArray sa = o["s"].to<JsonArray>();
  for (int c = 0; c < NCH; c++) {
    JsonObject x = sa.add<JsonObject>();
    x["text"] = cab[i].s[c].text; x["font"] = cab[i].s[c].font;
    x["szpx"] = cab[i].s[c].sizePx; x["yoff"] = cab[i].s[c].yOff;
    x["mode"] = cab[i].s[c].modeSel; x["speed"] = cab[i].s[c].speed;
  }
}

/* ---------- flash ---------- */
static bool saveDirty = false;
static uint32_t saveAt = 0;

static void cabSave() {
  prefs.begin("p10rx", false);
  bool ok = true;
  for (int i = 0; i < MAX_CAB; i++) {
    char k[8]; snprintf(k, sizeof(k), "c%d", i);
    if (cab[i].used) ok &= prefs.putBytes(k, &cab[i], sizeof(Cab)) == sizeof(Cab);
    else if (prefs.isKey(k)) prefs.remove(k);
  }
  if (haveScore) {
    prefs.putBytes("vals", lastValues, sizeof(lastValues));
    prefs.putULong64("seq", lastSeq);
  }
  prefs.end();
  saveDirty = false;
  Serial.println(ok ? F("[flash] saved") : F("[flash] SAVE FAILED, storage full"));
}

static void cabLoad() {
  prefs.begin("p10rx", true);
  int n = 0;
  for (int i = 0; i < MAX_CAB; i++) {
    char k[8]; snprintf(k, sizeof(k), "c%d", i);
    if (prefs.isKey(k) && prefs.getBytesLength(k) == sizeof(Cab)) {
      prefs.getBytes(k, &cab[i], sizeof(Cab));
      // A damaged entry must never become a cabinet.
      if (cab[i].used && !idValid(cab[i].id)) memset(&cab[i], 0, sizeof(Cab));
      if (cab[i].used) {
        adopted[i] = ALL_CH;                   // saved settings win over what a cabinet reports
        for (int c = 0; c < NCH; c++)
          if (!orderValid(cab[i].c[c].ord, cab[i].c[c].px * cab[i].c[c].py)) buildOrder(i, c);
        n++;
      }
    }
  }
  if (prefs.isKey("vals") && prefs.getBytesLength("vals") == sizeof(lastValues)) {
    prefs.getBytes("vals", lastValues, sizeof(lastValues));
    for (int f = 0; f < FIELD_COUNT; f++) lastValues[f][FIELD_LEN - 1] = 0;
    lastSeq = prefs.getULong64("seq", 0);
    haveScore = true;
  }
  prefs.end();
  Serial.printf("[flash] %d cabinet(s) restored%s\n", n, haveScore ? ", last score restored" : "");
}

static void markDirty() { saveDirty = true; saveAt = millis() + 10000; }
