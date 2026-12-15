# Two-board gateway and ID-based cabinets

Date: 2026-12-15. Status: awaiting approval.

## Why

The scoreboard works, but one ESP32 does everything on the sending side: Wi-Fi,
the internet, MQTT, the signed-score check, the setup page and the radio link to
the cabinets. The Home Automation project shows a better split: a **gateway**
for the internet and the dashboard, a **radio board** for ESP-NOW, a text link
between them, and **nodes that identify themselves by a fixed ID and name written
in their own code**.

Goal: the same split for the scoreboard, so it is more reliable at a real match,
a cabinet board can be swapped with no setup, and the dashboard is always
reachable.

## What we learned from Home Automation

- Gateway ESP32-S3 (Wi-Fi, HiveMQ over TLS, web dashboard, saved config) and
  ESP-NOW controller ESP32-S3, joined by UART at GPIO16/17, one JSON object per
  line. The controller sketch is **not in the folder**; we rebuild its role from
  the messages the gateway expects.
- Nodes have a fixed 7-character ID in code. They register, are paired, send a
  heartbeat every 3 s, and are shown offline after 8 s of silence. A node that
  returns after a reboot gets its last state sent again.
- Gateway has Online (router + MQTT) and Offline (own network only) modes, a
  button to switch, and MQTT credentials in an uncommitted `secrets.h`.

## What changes for us

| Today | After |
|---|---|
| One board does Wi-Fi, MQTT and radio | **Gateway S3** does Wi-Fi, MQTT, score check, dashboard. **Radio S3** does only ESP-NOW. |
| Radio shares the chip with Wi-Fi, so receivers must follow the router's channel and hunt for it | Radio S3 never joins Wi-Fi: **fixed channel 1 for ever**, nothing to follow |
| Receivers are known by MAC address | Receivers are known by **ID and name in their own code** |
| Replacing a board loses its settings | Settings are stored **by ID**, so a replacement flashed with the same ID takes over |
| Dashboard only in setup mode, switching restarts the board | Dashboard **always available** on the gateway's own network |
| What each cabinet shows is chosen on the dashboard | It is set **in the cabinet's code** |
| Radio drops if the internet drops | Radio board keeps the **last score** and keeps re-sending it |
| Broker fixed to the public HiveMQ in code | Broker and login in **`secrets.h`** (public HiveMQ by default, HiveMQ Cloud possible) |

## Goals

1. Gateway and radio sketches for two ESP32-S3 boards, joined by UART.
2. Receiver sketch (ESP32 dev module, panel driver unchanged) with `CAB_ID`,
   `CAB_NAME` and the score value it shows, set in code.
3. Cabinets register, send a heartbeat, go offline and come back by themselves,
   and the dashboard shows each one by ID and name.
4. The web app and Firebase are **not touched**. It still publishes the signed
   score to `jcsb/v1/<match>/hw`.

## Non-goals

- Panel drawing, fonts, scan timing: unchanged.
- ESP-NOW encryption: still open, noted for later.
- Running on real hardware: **not possible here**. Verification below is
  simulation and compile checks only, and the final report will say exactly
  which.

## Approaches considered

- **A. Thin bridge.** The radio board only relays; the gateway keeps the cabinet
  table and settings. Simplest radio code, but if the gateway or the internet
  fails the cabinets stop getting anything, and settings live on the board that
  restarts most.
- **B. Radio board owns the cabinets (recommended).** The radio board keeps the
  cabinet table, settings and the last score; the gateway is the internet and
  the screen. This is the Home Automation arrangement. Cabinets keep working if
  the gateway, Wi-Fi or internet fail.
- **C. Keep one board, only add IDs.** Least work, but it does not give the
  split asked for and the radio stays tied to the router's channel.

Chosen: **B**.

## Design

### Cabinet identity (receiver sketch)

```
#define CAB_ID     "BOWLN"        // unique, up to 7 characters
#define CAB_NAME   "Bowler name"  // shown on the dashboard, up to 15
#define CAB_FIELD  14             // which of the 19 score values; 0 = typed text
#define CAB_PANELS_X 3            // first-boot default grid, optional
#define CAB_PANELS_Y 2
```

The 19 cabinets match the 19 score values one for one, so each receiver shows one
value on channel A. Proposed IDs (all within 7 characters):

TOTAL, WKTS, EXTRAS, BAT1N, BAT1R, BAT2N, BAT2R, OVINN, OVDAY, BOWLN, BOWLO,
BOWLR, BOWLW, TEAM1, TEAM2, T1I1, T1I2, T2I1, T2I2.

Channel B is kept for a board driving two chains and is set the same way.

### Radio protocol (receiver to radio board), version 7

Same packet as version 6 plus the 8-byte ID and the two field numbers: 244 of the
250 bytes allowed. Both ends are reflashed together. Every packet carries the ID,
so the radio board matches by ID, never by MAC (the MAC is only the address to
send to, learned from the packet).

- **Announce** (3 s, doubles as heartbeat): ID, name, field per channel, uptime,
  current settings.
- **State** (radio board to receiver): text and style, as today.
- **Offline:** no packet for 8 s. A drop in uptime means the receiver restarted
  and is sent its state at once.

### UART protocol (gateway and radio board), JSON lines, 460800 baud

Gateway to radio: `score` (seq and the 19 values), `set` (id, channel, settings),
`push`, `forget`, `discover`, `save`, `hello` (send me everything).
Radio to gateway: `ready`, `cab` (one cabinet's full state, sent on any change
and on `hello`), `offline`, `hb` (uptime, free memory, cabinet counts, last
score seq).

The gateway keeps a copy of each cabinet's state only to show it. All settings
live on the radio board, in flash, keyed by ID.

### Gateway

- Always raises its own network `P10-CONTROL` with the dashboard at
  `192.168.4.1`. Online mode also joins the saved router (up to five networks)
  and subscribes to the match. Offline mode skips the router. Switch by BOOT hold
  or on the page; it does not lose any settings.
- Looks up the match code from Firestore, verifies the Ed25519 signature,
  forwards a valid new score once over UART. Rejects older sequence numbers.
- Page: the existing dashboard adapted to IDs: cabinet list with ID, name,
  online state, link statistics, panel layout, font, size, position, brightness,
  identify. The "shows" choice is read-only (set in code); the typed message box
  works only for cabinets whose `CAB_FIELD` is 0.
- `secrets.h` (not committed, with a committed `secrets.example.h`): broker host,
  port, user, password, access point password.

### Radio board

- Wi-Fi in station mode, never connected, ESP-NOW on channel 1.
- Cabinet table by ID (19), settings in flash, last score in flash (debounced).
- On a new score, pushes only cabinets whose text changed; every 15 s re-sends
  to all; retries failed sends three times.
- Sends `ready` at start so the gateway re-sends the current score.

### Failure behaviour

| Failure | Result |
|---|---|
| Internet or router lost | Last score stays on the panels; gateway shows offline and keeps retrying |
| Gateway restarts | Panels unaffected; gateway sends `hello`, then the next score |
| Radio board restarts | Loads its table and last score, pushes them; sends `ready` |
| Cabinet restarts | Announces with a lower uptime, gets its state within ~1 s |
| Cabinet board replaced | Same ID in code: same settings, no setup |
| UART silent 10 s | Dashboard shows "radio board not responding" |

## Constraints

- Receivers are ESP32 dev modules; the transmitter side is two ESP32-S3. Core
  2.0.17 is the installed Arduino core.
- Libraries for the S3 boards: `ArduinoJson` v7, `PubSubClient`, `Crypto`.
- The web app must use the same `VITE_MQTT_*` values as `secrets.h` if the
  broker is changed.

## Verification (no hardware available)

1. A script checks that the radio packet definition is byte-identical in the
   receiver and radio sketches, and that the order of the 19 values matches the
   web app, the gateway and the dashboard page.
2. A simulation of the radio board's logic (table by ID, offline detection,
   restart repair, push only on change) and of the UART line handling.
3. A compile check of each sketch for its board with the installed toolchain,
   if the needed libraries can be fetched; otherwise a syntax check against
   stubs, stated as such.
4. The existing 20 web tests still pass.

What this does **not** prove: timing, radio range, the S3 UART link, flash
wear, panel behaviour. Those need the boards, in the order already in the README
(one panel, one cabinet, then all).

## Left to the builder

File layout (`Esp32/Gateway/`, `Esp32/Radio/`, receiver updated in place, the
single-board v6 sketches moved into `original/`), exact ID list per cabinet,
documentation update (`Smart_P10.md`, README).
