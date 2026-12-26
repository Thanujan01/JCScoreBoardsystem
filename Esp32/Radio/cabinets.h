/* =====================================================================
   cabinets.h - the radio board's table of cabinets
   ---------------------------------------------------------------------
   Cabinets are known by the ID in their own code (cabinet.h on the
   receiver), never by MAC. The MAC is only where to send, and it is
   learned from the packet, so a replacement board with the same ID simply
   takes over the saved settings.

   A cabinet has 2 or 3 output channels; its board says how many. "nch" is
   that number and every loop over a cabinet's channels stops there.

   The table, every setting and the last score are kept in flash.
   ===================================================================== */
#pragma once
#include <Preferences.h>
#include <ArduinoJson.h>
#include "proto.h"

#define FONT_METADATA_ONLY 1     // only the font list is needed here
#include "fonts.h"

typedef struct {
  bool     used;
  uint8_t  mac[6];
  char     id[CAB_ID_LEN];
  char     name[CAB_NAME_LEN];
  uint8_t  linkMode, spiMHz, ident, flip;
  uint8_t  nch;                       // output channels of its board: 2 or 3
  uint8_t  field[MAX_CH];             // from the cabinet's code, refreshed on every announce
  uint32_t rxUptime;
  // Per channel from here on. Only nch of each are written to flash (see cabPack).
  struct { uint8_t px, py, serp, right, below, rev, bright;
           uint8_t ord[MAX_PANELS], custom; } c[MAX_CH];
  struct { char text[160]; uint8_t sizePx, modeSel, font; uint16_t speed; int8_t yOff; } s[MAX_CH];   // font: see FONT in proto.h
} Cab;

static inline uint8_t allCh(int nch) { return (uint8_t)((1 << nch) - 1); }

static Cab      cab[MAX_CAB];
static uint8_t  adopted[MAX_CAB];            // channels that have reported since start
static uint32_t lastSeen[MAX_CAB], nextPush[MAX_CAB], dupUntil[MAX_CAB];
// Sure delivery: the channels whose state was sent but not yet answered by the
// cabinet itself, how often it was sent again, and when to do so next.
static uint8_t  waitAck[MAX_CAB], tries[MAX_CAB];
static volatile uint32_t ackDue[MAX_CAB];
static uint16_t nSent[MAX_CAB], nAck[MAX_CAB], nFail[MAX_CAB];
static bool     wasOnline[MAX_CAB];
// Typed test text pinned on a surface: the live score does not overwrite it.
// Not saved, so a restart of the radio board goes back to the score. Cleared
// by "untest" from the dashboard, or when the score really changes.
static bool     testOn[MAX_CAB][MAX_CH];
// Channels whose cabinet answered with another font than it was sent: its
// receiver was flashed before that font (or bold) existed.
static uint8_t  oldFont[MAX_CAB];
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
static int surfOf(int i, int c) { return linkSurf(cab[i].linkMode, c); }   // the display channel c is part of

/* ---------- slots ---------- */
// Default settings for a board with nch outputs, to be replaced by what the
// cabinet reports. Its ID, name and address stay.
static void cabReset(int i, int nch) {
  cab[i].nch = nch;
  cab[i].linkMode = 0; cab[i].ident = 0; cab[i].flip = 0;
  memset(cab[i].c, 0, sizeof(cab[i].c));
  memset(cab[i].s, 0, sizeof(cab[i].s));
  memset(cab[i].field, 0, sizeof(cab[i].field));
  for (int c = 0; c < MAX_CH; c++) {
    cab[i].c[c].px = 1; cab[i].c[c].py = 1; cab[i].c[c].serp = 1;
    cab[i].c[c].bright = 100;
    buildOrder(i, c);
    cab[i].s[c].speed = 40; cab[i].s[c].font = FONT_DEFAULT;
    testOn[i][c] = false;
  }
  adopted[i] = 0;
}

static int cabAdd(const char *id, int nch) {
  for (int i = 0; i < MAX_CAB; i++) {
    if (cab[i].used) continue;
    memset(&cab[i], 0, sizeof(cab[i]));
    cab[i].used = true;
    strlcpy(cab[i].id, id, sizeof(cab[i].id));
    cabReset(i, nch);
    lastSeen[i] = 0; nextPush[i] = 0; waitAck[i] = 0; oldFont[i] = 0;
    nSent[i] = nAck[i] = nFail[i] = 0; wasOnline[i] = false; dupUntil[i] = 0;
    return i;
  }
  return -1;
}

static void cabForget(int i) {
  memset(&cab[i], 0, sizeof(cab[i]));
  for (int c = 0; c < MAX_CH; c++) testOn[i][c] = false;
  adopted[i] = 0; lastSeen[i] = 0; waitAck[i] = 0; oldFont[i] = 0; wasOnline[i] = false; dupUntil[i] = 0;
  nSent[i] = nAck[i] = nFail[i] = 0;
}

/* ---------- settings from the dashboard ---------- */
// One setting, one cabinet, one channel. Node-level keys ignore c. A cabinet's
// name and the score value it shows come from its own code, so they are not
// settable here.
static void cabApply(int i, int c, const char *k, long v) {
  int si = surfOf(i, c);
  if      (!strcmp(k, "link"))     { if (linkValid(v, cab[i].nch)) {
                                       cab[i].linkMode = v;     // a joined display has one brightness
                                       for (int x = 0; x < cab[i].nch; x++)
                                         cab[i].c[x].bright = cab[i].c[surfOf(i, x)].bright; } }
  else if (!strcmp(k, "spi"))      { cab[i].spiMHz = constrain(v, 1, 20); }
  else if (!strcmp(k, "untest"))   { testOn[i][si] = false; }
  else if (!strcmp(k, "ident"))    { cab[i].ident = constrain(v, 0, TEST_MAX); }
  else if (!strcmp(k, "flip"))     { cab[i].flip = constrain(v, 0, outMapCount(cab[i].nch) - 1); }
  else if (!strcmp(k, "px"))       { cab[i].c[c].px = constrain(v, 1, 32); }
  else if (!strcmp(k, "py"))       { cab[i].c[c].py = constrain(v, 1, 32); }
  else if (!strcmp(k, "serp"))     { cab[i].c[c].serp  = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "right"))    { cab[i].c[c].right = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "below"))    { cab[i].c[c].below = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "rev"))      { cab[i].c[c].rev   = v ? 1 : 0; buildOrder(i, c); }
  else if (!strcmp(k, "ordreset")) { buildOrder(i, c); }
  else if (!strcmp(k, "bright"))   { cab[i].c[c].bright = constrain(v, 1, 100);
                                     for (int x = 0; x < cab[i].nch; x++)
                                       if (surfOf(i, x) == si) cab[i].c[x].bright = cab[i].c[c].bright; }
  else if (!strcmp(k, "szpx"))     { cab[i].s[si].sizePx = constrain(v, 0, 255); }
  else if (!strcmp(k, "yoff"))     { cab[i].s[si].yOff = (int8_t)clampY(v); }
  else if (!strcmp(k, "ydy"))      { cab[i].s[si].yOff = (int8_t)clampY((long)cab[i].s[si].yOff + clampY(v)); }
  else if (!strcmp(k, "font"))     { cab[i].s[si].font = fontFix((cab[i].s[si].font & FONT_BOLD) | constrain(v, 0, 127)); }
  else if (!strcmp(k, "bold"))     { cab[i].s[si].font = (cab[i].s[si].font & ~FONT_BOLD) | (v ? FONT_BOLD : 0); }
  else if (!strcmp(k, "mode"))     { cab[i].s[si].modeSel = constrain(v, 0, 2); }
  else if (!strcmp(k, "speed"))    { cab[i].s[si].speed = constrain(v, 10, 500); }
}

// "swap" arrives as "a,b" (1-based panel numbers).
static void cabSwap(int i, int c, const char *v) {
  const char *comma = strchr(v, ',');
  if (comma) swapModules(i, c, atoi(v) - 1, atoi(comma + 1) - 1);
}

// Typed text works on every cabinet. On one that normally shows a score value it
// is a TEST: it stays on the panels, and the live score is held back, until
// "Resume live score" or until the score changes.
static void cabText(int i, int c, const char *v) {
  int si = surfOf(i, c);
  strlcpy(cab[i].s[si].text, v, sizeof(cab[i].s[si].text));
  testOn[i][si] = true;
}

/* ---------- score -> cabinets ---------- */
// Copies the values into the channels that show them. True when text changed.
static bool applyFields(int i) {
  if (!haveScore || !cab[i].used) return false;
  bool changed = false;
  for (int c = 0; c < cab[i].nch; c++) {
    if (surfOf(i, c) != c) continue;                 // joined to an earlier channel
    const int f = cab[i].field[c];
    if (f < 1 || f > FIELD_COUNT) continue;          // 0 = typed by hand
    if (testOn[i][c]) continue;                      // a typed test is on show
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
  for (int c = 0; c < cab[i].nch; c++) f.add(cab[i].field[c]);
  o["on"] = cabOnline(i) ? 1 : 0;
  o["dup"] = (dupUntil[i] && (int32_t)(dupUntil[i] - millis()) > 0) ? 1 : 0;
  o["old"] = oldFont[i] ? 1 : 0;
  o["link"] = cab[i].linkMode;
  o["spi"] = cab[i].spiMHz;
  o["ident"] = cab[i].ident;
  { JsonArray t = o["tst"].to<JsonArray>(); for (int c = 0; c < cab[i].nch; c++) t.add(testOn[i][c] ? 1 : 0); }
  o["flip"] = cab[i].flip;
  o["sent"] = nSent[i]; o["ack"] = nAck[i]; o["fail"] = nFail[i];
  o["rxup"] = cab[i].rxUptime;
  JsonArray ca = o["c"].to<JsonArray>();
  for (int c = 0; c < cab[i].nch; c++) {
    JsonObject x = ca.add<JsonObject>();
    x["px"] = cab[i].c[c].px; x["py"] = cab[i].c[c].py; x["custom"] = cab[i].c[c].custom;
    JsonArray ord = x["ord"].to<JsonArray>();
    for (int k = 0; k < cab[i].c[c].px * cab[i].c[c].py && k < MAX_PANELS; k++) ord.add(cab[i].c[c].ord[k]);
    x["serp"] = cab[i].c[c].serp; x["right"] = cab[i].c[c].right;
    x["below"] = cab[i].c[c].below; x["rev"] = cab[i].c[c].rev;
    x["bright"] = cab[i].c[c].bright;
  }
  JsonArray sa = o["s"].to<JsonArray>();
  for (int c = 0; c < cab[i].nch; c++) {
    JsonObject x = sa.add<JsonObject>();
    x["text"] = cab[i].s[c].text; x["font"] = cab[i].s[c].font & ~FONT_BOLD;
    x["bold"] = (cab[i].s[c].font & FONT_BOLD) ? 1 : 0;
    x["szpx"] = cab[i].s[c].sizePx; x["yoff"] = cab[i].s[c].yOff;
    x["mode"] = cab[i].s[c].modeSel; x["speed"] = cab[i].s[c].speed;
  }
}

/* ---------- flash ---------- */
// Written after 10 quiet seconds, and at the latest 60 s after the first change.
#define SAVE_QUIET_MS 10000
#define SAVE_MAX_MS   60000
static bool saveDirty = false;
static uint32_t saveAt = 0, dirtySince = 0;

// One cabinet as it is stored: the fixed part, then nch channels, then nch
// texts. The flash partition is 20 KB; three full channels for all 19 cabinets
// would nearly fill it, and a 2-output cabinet has no use for the third.
#define CAB_HEAD offsetof(Cab, c)
static size_t cabBytes(int nch) { return CAB_HEAD + nch * (sizeof(cab[0].c[0]) + sizeof(cab[0].s[0])); }
static uint8_t cabBlob[sizeof(Cab)];

// True for a text that is only a copy of the score (kept once, under "vals").
static bool showsScore(const Cab &k, int c) {
  return haveScore && linkSurf(k.linkMode, c) == c && k.field[c] >= 1 && k.field[c] <= FIELD_COUNT;
}

// The uptime and copies of the score are stored empty: flash is then written
// for a real change only, and a new score is one small entry, not every cabinet.
static size_t cabPack(const Cab &k) {
  const size_t nc = k.nch * sizeof(k.c[0]), ns = k.nch * sizeof(k.s[0]);
  memcpy(cabBlob, &k, CAB_HEAD);
  memcpy(cabBlob + CAB_HEAD, k.c, nc);
  memcpy(cabBlob + CAB_HEAD + nc, k.s, ns);
  memset(cabBlob + offsetof(Cab, rxUptime), 0, sizeof(k.rxUptime));
  for (int c = 0; c < k.nch; c++)
    if (showsScore(k, c)) memset(cabBlob + CAB_HEAD + nc + c * sizeof(k.s[0]), 0, sizeof(k.s[0].text));
  return CAB_HEAD + nc + ns;
}

// False, and k left empty, when the stored bytes are not a whole cabinet.
static bool cabUnpack(Cab &k, size_t len) {
  memset(&k, 0, sizeof(k));
  if (len < CAB_HEAD) return false;
  memcpy(&k, cabBlob, CAB_HEAD);
  if (!k.used || (k.nch != 2 && k.nch != 3) || len != cabBytes(k.nch) || !idValid(k.id)) {
    memset(&k, 0, sizeof(k));
    return false;
  }
  const size_t nc = k.nch * sizeof(k.c[0]);
  memcpy(k.c, cabBlob + CAB_HEAD, nc);
  memcpy(k.s, cabBlob + CAB_HEAD + nc, k.nch * sizeof(k.s[0]));
  if (!linkValid(k.linkMode, k.nch)) k.linkMode = 0;
  return true;
}

// Keys are "k0".."k18". The older firmware used "c0".."c18" with another layout:
// those are removed, and the cabinets report their settings again by themselves.
static void cabSave() {
  prefs.begin("p10rx", false);
  bool ok = true;
  for (int i = 0; i < MAX_CAB; i++) {
    char k[8];
    snprintf(k, sizeof(k), "c%d", i);
    if (prefs.isKey(k)) prefs.remove(k);
    snprintf(k, sizeof(k), "k%d", i);
    if (cab[i].used) { const size_t n = cabPack(cab[i]); ok &= prefs.putBytes(k, cabBlob, n) == n; }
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
    char k[8]; snprintf(k, sizeof(k), "k%d", i);
    if (!prefs.isKey(k)) continue;
    const size_t len = prefs.getBytesLength(k);
    // A damaged entry must never become a cabinet.
    if (len > sizeof(cabBlob) || prefs.getBytes(k, cabBlob, sizeof(cabBlob)) != len || !cabUnpack(cab[i], len)) continue;
    adopted[i] = allCh(cab[i].nch);            // saved settings win over what a cabinet reports
    for (int c = 0; c < cab[i].nch; c++) {
      if (!orderValid(cab[i].c[c].ord, cab[i].c[c].px * cab[i].c[c].py)) buildOrder(i, c);
      cab[i].s[c].font = fontFix(cab[i].s[c].font);      // it may have a removed font saved
    }
    n++;
  }
  if (prefs.isKey("vals") && prefs.getBytesLength("vals") == sizeof(lastValues)) {
    prefs.getBytes("vals", lastValues, sizeof(lastValues));
    for (int f = 0; f < FIELD_COUNT; f++) lastValues[f][FIELD_LEN - 1] = 0;
    lastSeq = prefs.getULong64("seq", 0);
    haveScore = true;
  }
  for (int i = 0; i < MAX_CAB; i++) applyFields(i);      // the texts that were stored empty
  prefs.end();
  Serial.printf("[flash] %d cabinet(s) restored%s\n", n, haveScore ? ", last score restored" : "");
}

static void markDirty() {
  const uint32_t now = millis();
  if (!saveDirty) { saveDirty = true; dirtySince = now; }
  saveAt = now - dirtySince + SAVE_QUIET_MS < SAVE_MAX_MS ? now + SAVE_QUIET_MS : dirtySince + SAVE_MAX_MS;
}
