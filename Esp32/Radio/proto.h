/* =====================================================================
   proto.h - the radio protocol and the 19 score values.
   ---------------------------------------------------------------------
   ONE SOURCE: Esp32/shared/proto.h. Run  node scripts/esp32-sync.mjs
   to copy it into RX_panel/, Radio/ and Gateway/. The sketches cannot
   share a folder, so the copies must stay identical; npm test checks it.

   Radio protocol v7 = v6 + the cabinet's ID (set in its own code) and the
   score value its channel shows. Nodes are known by ID, never by MAC.

   UART commands between the gateway and the radio board (JSON lines):
     gateway to radio:  score set push forget discover save hello
     radio to gateway:  ready cab offline hb
   ===================================================================== */
#pragma once
#include <stdint.h>

#define PROTO_MAGIC    0xA7
#define PROTO_VER      7
#define MAX_PANELS     32      // per channel
#define NCH            2       // output channels per receiver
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
#define LINK_LINE_MAX  1536    // longest JSON line, with the terminator

enum { MSG_ANNOUNCE = 1, MSG_DISCOVER = 2, MSG_STATE = 3, MSG_ACK = 4 };

typedef struct __attribute__((packed)) {
  uint8_t  magic, type, ver, flags;
  uint8_t  ch;                             // which channel this packet describes
  uint8_t  linkMode, spiMHz, ident;        // node level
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
  char     text[160];
} Msg;

// Same order as hardwareFields() in src/live/hardware.js.
static const char *const FIELD_NAMES[FIELD_COUNT] = {
  "Total", "Wickets", "Extras",
  "Batsman 1 name", "Batsman 1 runs", "Batsman 2 name", "Batsman 2 runs",
  "Innings overs", "Day overs",
  "Bowler name", "Bowler overs", "Bowler runs", "Bowler wickets",
  "Team 1 name", "Team 2 name",
  "Team 1, 1st innings", "Team 1, 2nd innings", "Team 2, 1st innings", "Team 2, 2nd innings"
};
