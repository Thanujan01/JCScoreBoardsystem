/* =====================================================================
   proto.h - the radio protocol.
   ---------------------------------------------------------------------
   ONE SOURCE: Esp32/shared/proto.h. Run  node scripts/esp32-sync.mjs
   to copy it into RX_panel/, Radio/ and Gateway/. The sketches cannot
   share a folder, so the copies must stay identical; npm test checks it.

   Radio protocol v8 = v6 + the cabinet's ID (set in its own code), the
   score value its channel shows, and "flip" (swap outputs A and B). Nodes are known by ID, never by MAC.

   A receiver has 2 outputs (ESP32) or 3 (ESP32-S3). It reports how many in
   "flags" of every announce and ack; 0 means 2, from a receiver flashed before
   the 3-output board existed. The packet did not change, so those still work.

   UART commands between the gateway and the radio board (JSON lines):
     gateway to radio:  score set push forget discover save hello
     radio to gateway:  ready cab offline hb
   ===================================================================== */
#pragma once
#include <stdint.h>

#define PROTO_MAGIC    0xA7
#define PROTO_VER      8
#define MAX_PANELS     32      // per channel
#define MAX_CH         3       // most output channels a receiver can have
#define ESPNOW_CHANNEL 1       // the radio board never leaves it
#define CAB_ID_LEN     8       // 7 characters and the terminator
#define CAB_NAME_LEN   16      // 15 characters and the terminator
#define FIELD_COUNT    19      // score values, numbered 1..19 (0 = typed text)
#define FIELD_LEN      41      // longest value, with the terminator
#define MAX_CAB        19      // cabinets the radio board keeps
#define OFFLINE_MS     8000    // no packet for this long: cabinet is offline
#define HEARTBEAT_MS   3000    // cabinets announce this often
#define REPUSH_MS      15000   // radio board re-sends the state this often
#define LINK_BAUD      460800  // UART between gateway and radio board
#define LINK_LINE_MAX  2048    // longest JSON line, with the terminator

enum { MSG_ANNOUNCE = 1, MSG_DISCOVER = 2, MSG_STATE = 3, MSG_ACK = 4 };

typedef struct __attribute__((packed)) {
  uint8_t  magic, type, ver, flags;
  uint8_t  ch;                             // which channel this packet describes
  uint8_t  linkMode, spiMHz, ident;        // node level; see LINK MODE and TEST below
  char     name[CAB_NAME_LEN];             // node level, from the cabinet's code
  uint8_t  px, py, serp, right, below, rev, bright;        // per channel
  uint8_t  sizePx, modeSel, font;          // per surface; sizePx 0 = fit
  int8_t   yOff;                           // per surface; rows from centre, + is down
  uint8_t  custom;                         // per channel: ord[] was edited
  uint8_t  ord[MAX_PANELS];                // per channel: grid cell -> module
  uint16_t speed;
  uint32_t uptime;
  char     id[CAB_ID_LEN];                 // node level, from the cabinet's code
  uint8_t  field;                          // per channel: score value 1..19, 0 = typed
  uint8_t  flip;                           // node level: which socket each channel drives, see OUTPUT MAP
  char     text[160];
} Msg;

/* ---------- LINK MODE ----------
   bits 0-1  how channels are joined: 0 separate, 1 side by side, 2 stacked, 3 mirror
   bits 2-3  which ones (3-output boards): 0 all, 1 A+B, 2 B+C, 3 A+C
   So 0..3 mean what they always meant. A joined display is known by its first
   channel, and that channel's text, style and score value are the ones used.  */
static inline bool linkValid(int link, int nch) {
  if (link < 0 || link > 15) return false;
  return (link >> 2) == 0 || (nch == 3 && (link & 3) != 0);
}
static inline int linkSurf(int link, int c) {      // channel c -> first channel of its display
  if ((link & 3) == 0) return c;
  switch (link >> 2) {
    case 1:  return c <= 1 ? 0 : c;                // A+B | C
    case 2:  return c >= 1 ? 1 : c;                // A | B+C
    case 3:  return c == 1 ? 1 : 0;                // A+C | B
    default: return 0;                             // all joined
  }
}

/* ---------- FONT ----------
   Bits 0-6 are the font's number in fonts.h, bit 7 is bold. A receiver flashed
   before a font existed shows another one instead and reports that one back,
   which is how the radio board knows it needs flashing. fontFix() in fonts.h
   replaces the numbers of removed fonts.                                      */
#define FONT_BOLD 0x80

/* ---------- TEST (ident) ----------
   0 off, 1 identify panels, 2 every LED on, 3 a frame round every panel       */
#define TEST_MAX 3

/* ---------- OUTPUT MAP (flip) ----------
   OUT_MAPS[flip][channel] = socket. 0 is straight, 1 swaps A and B. A 2-output
   board only has those two.                                                   */
static const uint8_t OUT_MAPS[6][MAX_CH] = {
  { 0, 1, 2 }, { 1, 0, 2 }, { 0, 2, 1 }, { 2, 1, 0 }, { 1, 2, 0 }, { 2, 0, 1 },
};
static inline int outMapCount(int nch) { return nch == 3 ? 6 : 2; }
