# Power, heat, memory and delivery: implementation plan

**Goal:** cooler boards, less memory churn, and every score change shown quickly and surely, with no change to what the panels, the dashboard or the scorer page do.

**Architecture:** measure first, change one thing at a time, measure again. The behaviour that matters is checked by running the real sketches in a PC simulation; `test/esp32.test.js` guards the decisions in the source.

**Spec:** the request of 2026-12-26 (power, heat, medium to high performance, memory, stable connections, fast and accurate delivery, functions unchanged).

## Measured before starting (PC simulation of the real sketches)

| What | Now |
|---|---|
| Radio packets in 30 s, two cabinets on | 38 |
| Same, one of them switched off as the score changes | 620, for ever |
| 20% packet loss: 95% of score changes shown within | 15 s |
| Flash writes, same score repeated for 10 min (2 cabinets) | 60 |
| One scroll step of a 21-letter name | 0.465 ms of PC time |
| Clock, all boards | 240 MHz; Radio and RX_panel loops never sleep |

Espressif ESP32-S3 datasheet v2.2, table 5-9 (radio not counted, all peripheral clocks on):
240 MHz, one core busy 65.9 mA; 160 MHz, idle 42.3 mA; 240 MHz, idle 47.6 mA.

## Global constraints

- Protocol stays v8, 244 bytes. Receivers flashed earlier must keep working with a new Radio board, and the reverse.
- Pictures on the panels must be identical, LED for LED.
- Row refresh is not slowed: the scan task, its timers and the S3 receiver's 240 MHz are not touched.
- Wi-Fi power saving stays OFF and transmit power stays full: both would cost delays or range.
- Saved settings on every board must still load.
- `secrets.example.h` is not touched. Nothing is committed without being asked.

## Considered and rejected

| Idea | Why not |
|---|---|
| Wi-Fi modem sleep / ESP-NOW wake window | packets wait or are lost while the radio sleeps |
| Lower transmit power | shorter range; transmitting is a tiny part of the time |
| 80 MHz | saves a few mA more, but slows drawing and signature checks 3 times |
| 160 MHz on the S3 receiver | its CPU makes the panel clock, so refresh would drop |
| Lower default brightness | changes the picture: it stays the user's choice |
| Faster panel clock by default | depends on ribbon length: cannot be checked here |

## Task 1: Radio, sure delivery and no endless retries
**Files:** `Radio/Radio.ino`, `Radio/cabinets.h`, test.
**Produces:** `sendState(int i, uint8_t channels)`, `waitAck[]`, `tries[]`, `ackDue[]`; `retries[]` and `nextRetry[]` go.
- [x] Test: `every state sent waits for the cabinet's own answer, and gives up on a cabinet that is off`. See it fail.
- [x] `pushCab` sends all channels, sets `waitAck` to all of them. An ACK clears its bit only when it reports the text and settings the table holds. After 200 ms (doubling, at most 1 s) the unanswered channels alone are sent again, 6 times at most, and never to an offline cabinet. A failure reported by the radio shortens the wait to 30 ms (doubling).
- [x] Expect: under 60 packets with a cabinet off; 95% within 1 s at 20% loss.

## Task 2: Radio, flash written only for a real change
**Files:** `Radio/cabinets.h`, `Radio/uartlink.h`, test.
- [x] Test: `a repeated score is not written to flash`. See it fail.
- [x] `cmdScore` calls `markDirty()` only when a value differs. `cabPack` stores uptime as 0 and leaves out text that is a copy of the score; `cabLoad` fills it in again with `applyFields`. `markDirty` waits for 10 quiet seconds but never more than 60 in all.
- [x] Expect: 0 writes for a repeated score; after a restart every cabinet's text is unchanged; data saved by the present firmware loads.

## Task 3: RX_panel, scrolling text painted once
**Files:** `RX_panel/panel.h`, `RX_panel/RX_panel.ino`, test.
**Produces:** `Surf::strip`, `stripRow`, `stripW`; `stripBuild(Surf&)`, `stripFree(Surf&)`.
- [x] Test: `a scrolling message is painted once, then copied`. See it fail.
- [x] `applySurf` paints a scrolling message into a 1-bit strip; each step copies the visible part. No strip (too big for 24 KB, or under 40 KB would stay free): paint as today. Freed when the text stops scrolling.
- [x] Expect: identical pictures in the 349-picture comparison plus a long scroll; a step at least 5 times cheaper.

## Task 4: chips that rest
**Files:** the three `.ino`, test.
- [x] Test: `the boards sleep between jobs and run at 160 MHz, except the S3 receiver`. See it fail.
- [x] RX_panel waits on its packet queue until the next scroll step, 5 ms at most; Radio waits on its queue 2 ms; Gateway waits 1 ms. A packet ends the wait at once. `setCpuFrequencyMhz(160)` first in `setup()` on Radio, Gateway and the ESP32 receiver. `WiFi.setSleep(false)` said explicitly on Radio and RX_panel. `/d` on the receiver also prints clock, chip temperature and free memory.
- [x] Expect: delivery time no worse; scroll speed unchanged.

## Task 5: Gateway, nothing blocks the score
**Files:** `Gateway/match.h`, `link.h`, `Gateway.ino`, `web_gw.h`, test.
- [x] Test: `the match lookup never holds up the score, and a score lost on the wire is sent again`. See it fail.
- [x] The match lookup (TLS) runs in its own short-lived task; `loop()` picks up the result. MQTT reconnects after 2, 4, 8, then 15 s. The radio board's heartbeat already carries its score number: if it is not ours, send the score again. `devsJson` reserves its size once. The page stops polling while its tab is hidden and polls at once when shown.
- [x] Expect: dashboard browser checks pass; compiles.

## Task 6: whole-system check and guide
- [x] All tests, both receiver boards + Radio + Gateway compiled, benchmark before/after, picture comparison, old Radio with new receiver and the reverse, dashboard checks. Section 15 in `Smart_P10.md`.

## Review focus
- A cabinet that answers with an older font must not be retried for ever.
- A score that changes again while the last one is still unanswered: the newest one wins.
- Power cut during play: panels get the right score back.
- A row offset change while scrolling must move the text, not restart it.
- A new match found while an old score is on the wire.
