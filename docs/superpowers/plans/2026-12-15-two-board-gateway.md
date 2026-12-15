# Two-board gateway and ID-based cabinets: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the single transmitter with a gateway ESP32-S3 and a radio ESP32-S3, and make every cabinet identify itself by an ID and name set in its own code.

**Architecture:** The receiver announces `{id, name, fields}` over ESP-NOW. The radio board owns the cabinet table, settings and last score, keyed by ID, on a fixed channel. The gateway owns Wi-Fi, MQTT, the signed-score check and the dashboard, and talks to the radio board in JSON lines over UART.

**Tech Stack:** Arduino core esp32 2.0.17 (installed), ArduinoJson v7, PubSubClient, Crypto (Ed25519), Node `node --test` for consistency checks.

**Spec:** `docs/superpowers/specs/2026-12-15-two-board-gateway-design.md`

## Global Constraints

- Packet `Msg` is `__attribute__((packed))`, protocol `PROTO_VER 7`, **244 bytes** (limit 250). Byte-identical wherever it appears; one source, `Esp32/shared/proto.h`, copied into each sketch folder.
- ESP-NOW channel is `1` on the radio board, always. The radio board never joins Wi-Fi.
- Cabinet ID: at most 7 characters. Name: at most 15. 19 cabinets, 19 score values, field numbers 1 to 19, 0 = typed text. Order of the 19 values is the order in `src/live/hardware.js` and must not change.
- UART between boards: 460800 baud, 8N1, one JSON object per line, gateway TX GPIO17 / RX GPIO16, radio the mirror. Lines at most 1024 bytes.
- Heartbeat 3 s. Offline after 8 s silence. Re-push to every online cabinet every 15 s. Send failures retried 3 times, 200 ms apart.
- Timings and sizes above are taken from the existing sketches; do not retune.
- `secrets.h` is never committed. `secrets.example.h` is.
- Web app, Firebase and `test/scoreboard.test.js` are unchanged and must still pass (20 tests).
- Nothing here can be run on hardware. The final report says what was compiled and what was only checked by script.

## Review Focus

1. Two cabinets flashed with the same ID: the radio board must keep one entry, show it as a conflict on the dashboard, not crash or swap settings silently.
2. A cabinet ID or name containing characters that break JSON (quote, backslash, non-ASCII): UART lines must still parse.
3. A score message with fewer or more than 19 values, or an older sequence number: ignored, last good score kept.
4. UART line over 1024 bytes, or garbage with no newline: dropped without hanging or corrupting the next line.
5. More than 19 distinct IDs announcing: the 20th is ignored and reported, not written past the table.

---

### Task 1: Shared protocol and the consistency check

**Files:**
- Create: `Esp32/shared/proto.h`, `scripts/esp32-sync.mjs`, `test/esp32.test.js`
- Modify: `package.json` (script `check:esp32`)

**Interfaces:**
- Produces `proto.h`: `PROTO_MAGIC 0xA7`, `PROTO_VER 7`, `MAX_PANELS 32`, `NCH 2`, `ESPNOW_CHANNEL 1`, `FIELD_COUNT 19`, `CAB_ID_LEN 8`, `enum { MSG_ANNOUNCE=1, MSG_DISCOVER=2, MSG_STATE=3, MSG_ACK=4 }`, `typedef struct Msg` (version-6 fields plus `char id[8]; uint8_t field;` where `field` is the score value this channel shows), and `static const char *const FIELD_NAMES[FIELD_COUNT]`.
- `esp32-sync.mjs [--check]`: copies `shared/proto.h` into `Radio/`, `Gateway/`, `RX_panel/`; with `--check` exits non-zero if any copy differs.

- [ ] **Step 1: Write the failing test** `test/esp32.test.js`: `Msg is 244 bytes` (parse the typedef in `Esp32/shared/proto.h`, sum field sizes, assert 244); `proto.h copies are identical` (run the sync script with `--check`); `field names match the web app` (the 19 names in `FIELD_NAMES`, in order, equal the 19 slots produced by `hardwareFields` in `src/live/hardware.js`, compared by count and by a fixed list of expected labels in the test).
- [ ] **Step 2: Run** `npm test` → the three new tests FAIL (files missing).
- [ ] **Step 3: Write `Esp32/shared/proto.h` and `scripts/esp32-sync.mjs`**; the test parses `Msg` field by field, so each member sits on its own line with a size-evident type.
- [ ] **Step 4: Run** `node scripts/esp32-sync.mjs` then `npm test` → all pass (23).
- [ ] **Step 5: Commit** `git add Esp32/shared scripts test package.json && git commit -m "Shared radio protocol v7 and consistency check"`

### Task 2: Cabinet identity in the receiver

**Files:**
- Create: `Esp32/RX_panel/cabinet.h`
- Modify: `Esp32/RX_panel/RX_panel.ino`, `Esp32/RX_panel/proto.h` (copy)
- Test: `test/esp32.test.js`

**Interfaces:**
- `cabinet.h` defines `CAB_PRESET` (1 to 19, the one number to change per board) and a table of 19 rows `{id, name, field, px, py}` selecting `CAB_ID`, `CAB_NAME`, `CAB_FIELD`, `CAB_PX`, `CAB_PY`. IDs: TOTAL, WKTS, EXTRAS, BAT1N, BAT1R, BAT2N, BAT2R, OVINN, OVDAY, BOWLN, BOWLO, BOWLR, BOWLW, TEAM1, TEAM2, T1I1, T1I2, T2I1, T2I2. Grids from the cabinet sizes: TOTAL 4x3, WKTS and BOWLW 1x2, EXTRAS/OVINN/OVDAY/BOWLO 2x2, BAT1R/BAT2R/BOWLR/T1I1/T1I2/T2I1/T2I2 3x2, BAT1N/BAT2N/BOWLN/TEAM1/TEAM2 8x2.
- Receiver announces `Msg.id = CAB_ID`, `Msg.name = CAB_NAME`, `Msg.field = CAB_FIELD` on channel A (0 on channel B); ignores any name sent to it; first-boot grid is `CAB_PX x CAB_PY`.

- [ ] **Step 1: Failing tests:** `cabinet table has 19 unique ids of at most 7 characters`, `each field 1..19 appears exactly once`, `every grid is at most 32 panels`.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement `cabinet.h` and the receiver edits** (identity in announce, name no longer taken from the transmitter, PROTO_VER 7, first-boot grid default).
- [ ] **Step 4: Compile** the receiver for `esp32:esp32:esp32` (Task 6 sets up the compile command; until then `node --test` only) and run `npm test` → pass.
- [ ] **Step 5: Commit.**

### Task 3: Radio board

**Files:**
- Create: `Esp32/Radio/Radio.ino`, `Esp32/Radio/cabinets.h`, `Esp32/Radio/uartlink.h`, `Esp32/Radio/proto.h` (copy), `Esp32/Radio/fonts.h` (metadata-only copy)
- Test: `test/esp32.test.js`

**Interfaces:**
- `cabinets.h`: `struct Cab` (id, name, mac, per-channel layout and style, field per channel, last text per channel, lastSeen, rxUptime, counters); `int cabFind(const char *id)`; `int cabAdd(const char *id)` (returns -1 when full); `bool cabOnline(int i)`; `void cabSave()` / `void cabLoad()` (NVS, key by ID).
- `uartlink.h`: `void linkBegin()`; `void linkPoll()` reading lines up to 1024 bytes and dispatching; `void linkSend(JsonDocument &d)`. Commands handled: `score`, `set`, `push`, `forget`, `discover`, `save`, `hello`. Emits `ready`, `cab`, `offline`, `hb` (every 3 s).
- `Radio.ino`: ESP-NOW on channel 1, handles announce by ID, repairs a restarted cabinet (uptime drop), pushes only changed text, re-pushes every 15 s, restores last score from flash on boot.

- [ ] **Step 1: Failing tests:** `radio and gateway agree on UART command names` (a list in `proto.h` comments is parsed and compared to the strings handled in `Radio.ino` and `Gateway.ino`), `radio has no Wi-Fi join`, `radio sets channel 1`.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement** the four files. Duplicate ID: keep one entry, flag `dup` in the `cab` message. Table full: ignore and report once.
- [ ] **Step 4: Compile** for `esp32:esp32:esp32s3`; run `npm test`.
- [ ] **Step 5: Commit.**

### Task 4: Gateway

**Files:**
- Create: `Esp32/Gateway/Gateway.ino`, `net.h` (saved networks, mode, AP), `match.h` (Firestore lookup, MQTT, Ed25519 check, sequence rule), `link.h` (UART client), `secrets.example.h`, `rootca.h` (copy), `proto.h` (copy), `fonts.h` (metadata-only copy)
- Modify: `.gitignore` already ignores `secrets.h`

**Interfaces:**
- `secrets.example.h` defines `MQTT_HOST_DEFAULT`, `MQTT_PORT_DEFAULT`, `MQTT_USER_DEFAULT`, `MQTT_PASS_DEFAULT`, `MQTT_TLS` (0/1), `AP_SSID`, `AP_PASS`. Defaults: `broker.hivemq.com`, 1883, no login, TLS off.
- `match.h`: `bool scoreAccept(const char *msg, size_t len, uint64_t &seq, char values[FIELD_COUNT][41])` verifies the signature against the match code and checks 19 values and a non-decreasing sequence; on success the gateway sends `{"cmd":"score",...}`.
- Modes: Online (AP plus router plus MQTT) and Offline (AP only), saved, switched by BOOT held 3 s or the page; no restart loses settings.
- HTTP routes keep the existing names (`/`, `/devs`, `/set`, `/wifi`, `/scan`, `/forgetnet`, `/push`, `/forget`, `/save`, `/discover`, `/fonts`, `/mode`) and add `/status`.

- [ ] **Step 1: Failing tests:** `gateway forwards exactly the 19 values in web-app order`, `gateway keeps no MQTT password in tracked files` (grep tracked files for the credentials pattern; `secrets.example.h` allowed), `secrets.h is ignored`.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement** the files by porting `TX_dashboard/cloud.h` and `mode.h` logic; replace `esp_now` calls with UART commands; no WiFiManager.
- [ ] **Step 4: Compile** for `esp32:esp32:esp32s3`; run `npm test`.
- [ ] **Step 5: Commit.**

### Task 5: Dashboard page for IDs

**Files:**
- Create: `Esp32/Gateway/web_gw.h` (adapted from `Esp32/TX_dashboard/web_tx.h`)

**Interfaces:**
- Consumes the gateway's `/devs` JSON; the cabinet key is the ID. The "shows" choice becomes a read-only label from the cabinet's field; the typed-message box is enabled only when the field is 0. A header strip shows mode, Wi-Fi, MQTT, match code and radio-board status. A cabinet reporting a duplicate ID shows a warning.

- [ ] **Step 1: Failing test:** `page lists the same 19 field names as proto.h`, `page contains no external resources`.
- [ ] **Step 2: Run** → FAIL. **Step 3: Implement. Step 4: Run** `npm test` → pass.
- [ ] **Step 5: Commit.**

### Task 6: Compile checks, docs, tidy-up

**Files:**
- Create: `scripts/compile-esp32.mjs` (fetches libraries and compiles each sketch with the installed toolchain; reports what it could not do)
- Modify: `Esp32/Smart_P10.md` (replace §12), `README.md`, move `Esp32/TX_dashboard` and the v6 receiver to `Esp32/original/single_board_v6/`

- [ ] **Step 1:** Try `arduino-cli`-style compile of the receiver (ESP32), radio and gateway (ESP32-S3). If libraries cannot be fetched, record that and run the syntax-only fallback.
- [ ] **Step 2:** Update docs: wiring between the two boards, the `CAB_PRESET` table, flashing order, failure behaviour, what is untested.
- [ ] **Step 3:** `npm test` (all pass), `git status` clean, commit. Do not push without being asked.
