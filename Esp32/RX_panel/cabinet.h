/* =====================================================================
   cabinet.h - WHO THIS BOARD IS
   ---------------------------------------------------------------------
   The only thing to change between the 19 receiver boards. Set CAB_PRESET
   to the cabinet this board drives, flash, and it appears on the
   dashboard by its ID and name. No MAC address, no setup.

   A replacement board flashed with the same preset takes over: the radio
   board keeps every cabinet's settings by ID.

   CAB_ID     unique, up to 7 characters (also the key for saved settings)
   CAB_NAME   shown on the dashboard, up to 15 characters
   CAB_FIELD  score value this cabinet shows, 1..19 (0 = typed text)
   CAB_PX/PY  panels across and down, used until the dashboard changes it
              (one 32x16 pixel panel is 320 x 160 mm)

   CAB_SPLIT  the cabinet's rows are shared out over 3 outputs, stacked. Only
              used on the 3-output board (ESP32-S3); the same preset on a
              2-output board drives the whole cabinet from channel A.

   PRESET  ID       CABINET (mm)  SHOWS
        1  TOTAL    1280 x 480   Total       (ESP32-S3: A top row, B middle, C bottom)
        2  WKTS      320 x 320   Wickets
        3  EXTRAS    640 x 320   Extras
        4  BAT1N    2560 x 320   Batsman 1
        5  BAT1R     960 x 320   Batsman 1 runs
        6  BAT2N    2560 x 320   Batsman 2
        7  BAT2R     960 x 320   Batsman 2 runs
        8  OVINN     640 x 320   Innings overs
        9  OVDAY     640 x 320   Day overs
       10  BOWLN    2560 x 320   Bowler
       11  BOWLO     640 x 320   Bowler overs
       12  BOWLR     960 x 320   Bowler runs
       13  BOWLW     320 x 320   Bowler wickets
       14  TEAM1    2560 x 320   Team 1
       15  TEAM2    2560 x 320   Team 2
       16  T1I1      960 x 320   Team 1 1st inn
       17  T1I2      960 x 320   Team 1 2nd inn
       18  T2I1      960 x 320   Team 2 1st inn
       19  T2I2      960 x 320   Team 2 2nd inn
   ===================================================================== */
#pragma once

#define CAB_PRESET 5          // <-- 1..19, set this before flashing each board

// Channels B and C are for a board that drives more chains, each a display of
// its own: the score value it shows, 0 = typed text. Not used by a channel that
// is joined to A.
#define CAB_FIELD_B 0
#define CAB_FIELD_C 0

#if CAB_PRESET == 1
  #define CAB_ID    "TOTAL"
  #define CAB_NAME  "Total"
  #define CAB_FIELD 1
  #define CAB_PX    4
  #define CAB_PY    3
  #define CAB_SPLIT 3
#elif CAB_PRESET == 2
  #define CAB_ID    "WKTS"
  #define CAB_NAME  "Wickets"
  #define CAB_FIELD 2
  #define CAB_PX    1
  #define CAB_PY    2
#elif CAB_PRESET == 3
  #define CAB_ID    "EXTRAS"
  #define CAB_NAME  "Extras"
  #define CAB_FIELD 3
  #define CAB_PX    2
  #define CAB_PY    2
#elif CAB_PRESET == 4
  #define CAB_ID    "BAT1N"
  #define CAB_NAME  "Batsman 1"
  #define CAB_FIELD 4
  #define CAB_PX    8
  #define CAB_PY    2
#elif CAB_PRESET == 5
  #define CAB_ID    "BAT1R"
  #define CAB_NAME  "Batsman 1 runs"
  #define CAB_FIELD 5
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 6
  #define CAB_ID    "BAT2N"
  #define CAB_NAME  "Batsman 2"
  #define CAB_FIELD 6
  #define CAB_PX    8
  #define CAB_PY    2
#elif CAB_PRESET == 7
  #define CAB_ID    "BAT2R"
  #define CAB_NAME  "Batsman 2 runs"
  #define CAB_FIELD 7
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 8
  #define CAB_ID    "OVINN"
  #define CAB_NAME  "Innings overs"
  #define CAB_FIELD 8
  #define CAB_PX    2
  #define CAB_PY    2
#elif CAB_PRESET == 9
  #define CAB_ID    "OVDAY"
  #define CAB_NAME  "Day overs"
  #define CAB_FIELD 9
  #define CAB_PX    2
  #define CAB_PY    2
#elif CAB_PRESET == 10
  #define CAB_ID    "BOWLN"
  #define CAB_NAME  "Bowler"
  #define CAB_FIELD 10
  #define CAB_PX    8
  #define CAB_PY    2
#elif CAB_PRESET == 11
  #define CAB_ID    "BOWLO"
  #define CAB_NAME  "Bowler overs"
  #define CAB_FIELD 11
  #define CAB_PX    2
  #define CAB_PY    2
#elif CAB_PRESET == 12
  #define CAB_ID    "BOWLR"
  #define CAB_NAME  "Bowler runs"
  #define CAB_FIELD 12
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 13
  #define CAB_ID    "BOWLW"
  #define CAB_NAME  "Bowler wickets"
  #define CAB_FIELD 13
  #define CAB_PX    1
  #define CAB_PY    2
#elif CAB_PRESET == 14
  #define CAB_ID    "TEAM1"
  #define CAB_NAME  "Team 1"
  #define CAB_FIELD 14
  #define CAB_PX    8
  #define CAB_PY    2
#elif CAB_PRESET == 15
  #define CAB_ID    "TEAM2"
  #define CAB_NAME  "Team 2"
  #define CAB_FIELD 15
  #define CAB_PX    8
  #define CAB_PY    2
#elif CAB_PRESET == 16
  #define CAB_ID    "T1I1"
  #define CAB_NAME  "Team 1 1st inn"
  #define CAB_FIELD 16
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 17
  #define CAB_ID    "T1I2"
  #define CAB_NAME  "Team 1 2nd inn"
  #define CAB_FIELD 17
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 18
  #define CAB_ID    "T2I1"
  #define CAB_NAME  "Team 2 1st inn"
  #define CAB_FIELD 18
  #define CAB_PX    3
  #define CAB_PY    2
#elif CAB_PRESET == 19
  #define CAB_ID    "T2I2"
  #define CAB_NAME  "Team 2 2nd inn"
  #define CAB_FIELD 19
  #define CAB_PX    3
  #define CAB_PY    2
#else
  #error "CAB_PRESET must be 1 to 19"
#endif

// The layout a new board starts with. After that the dashboard's settings rule.
#if NCH == 3 && defined(CAB_SPLIT)
  #if CAB_PY % CAB_SPLIT
    #error "CAB_PY must divide evenly over the outputs"
  #endif
  #define CAB_FIRST_LINK   2                       // A, B and C stacked, one display
  #define CAB_FIRST_PX(c)  CAB_PX
  #define CAB_FIRST_PY(c)  (CAB_PY / CAB_SPLIT)
#else
  #define CAB_FIRST_LINK   0
  #define CAB_FIRST_PX(c)  ((c) == 0 ? CAB_PX : 1)
  #define CAB_FIRST_PY(c)  ((c) == 0 ? CAB_PY : 1)
#endif
