# Smart_P10 — ESP32 P10 HUB12 LED Display System

**Project record and engineering reference.**
Written so that a person *or an AI assistant* can pick this project up cold and
have every fact needed to continue it: measured hardware behaviour, wiring,
protocol, every bug hit and how it was diagnosed, and how the code is verified.

Last updated: 2026-12-13  ·  protocol v6 (dual channel + font + panel order + pixel text height + row offset)

---

## 0. How to use this file

If you are an AI assistant joining this project:

1. Read **§2 Measured panel facts** first. Those six constants were established
   by physical measurement, not from a datasheet. Do not change them, and do
   not "correct" them from general knowledge of HUB12 panels — several
   contradict the common wisdom and the common wisdom is wrong *for these
   panels*.
2. Read **§8 Bug log** before proposing a fix to anything. Most obvious ideas
   have already been tried and the reasons they failed are recorded.
3. Read **§9 Verification** before claiming code works. A host compiler cannot
   see three whole classes of failure in this project.

---

## 1. The problem being solved

A cricket scoreboard in Sri Lanka. 19 cabinets, 154 P10 panels, roughly 78,800
pixels.

| Cabinet type | Count | Panels each | Pixels |
|---|---|---|---|
| Type 5, 2560x320 mm | 5 | 16 (8 across x 2 down) | 256x32 |
| Type 4, 960x320 mm | 7 | 6 (3 x 2) | 96x32 |
| Type 3, 640x320 mm | 4 | 4 (2 x 2) | 64x32 |
| Type 1 (TOTAL) | 1 | 12 | — |
| Type 2 | 2 | 2 each | — |
| **Total** | **19** | **154** | |

**The original fault.** The board ran on an HD-W64A controller card. Every score
update re-uploaded a program file and restarted the card's display engine, so
the whole board went black for 2 to 15 seconds. That is the card's firmware
design — a program-based card with no fast path for "change these three
characters". No software on the user's side can fix it.

**The fix.** A custom ESP32 controller holds the whole chain in one framebuffer
and refreshes it continuously at ~200 Hz from a timer that never stops.
Changing a score is writing a few bytes of RAM between two refresh ticks: the
new digits appear within one frame (~5 ms) and nothing else flickers. Blanking
becomes *impossible*, because nothing ever reloads or restarts.

---

## 2. Measured panel facts — THE CRITICAL REFERENCE

Panel: **P10 single-colour white, 32x16 px, HUB12 connector, 1/4 scan.**

Every value below was measured on the actual hardware with the `P1_hub12_probe`
sketch. None is assumed.

| Constant | Value | How it was established |
|---|---|---|
| `OE_ON_HIGH` | `1` | Panel lights only with OE high, across every DATA/CLK combination tried |
| `DATA_ON_LOW` | `1` | Panel lights only with DATA low — the data line is inverted |
| `SPI_EDGE_MODE` | `SPI_MODE0` | Not determinable by bit-banging (see §8.4); MODE0 suits rising-edge shift registers and works |
| `SCAN` | `4` | Each phase lights 4 of the 16 rows |
| `ROWMAP_INTERLEAVED` | `1` | A section lights 4 lines with 3 dark rows between → phase *p* drives rows p, p+4, p+8, p+12 |
| `SECTION_HIGH_FIRST` | `1` | Stream bit 0 lands on row 13 (1-based), bit 8 on row 9 → highest row of the group goes first |
| `COLBLOCK_OUTER` | `1` | Bits 0–7 fill 8 columns of one row; bit 8 jumps to the next row **up** |

### 2.1 The stream layout, in words

**This panel is not DMD-mapped, and that single fact explains why every
off-the-shelf library failed.**

The panel wants: 8 pixels of one row, then 8 pixels of the next row up, four
rows deep, then move 8 columns right. Each driver IC covers a 4x4 block of LEDs
rather than 16 consecutive pixels in a line.

Packing loop, per phase:

```
for colByte b in 0 .. bytesPerRow-1:        # OUTER
    for n in 0 .. 3:                         # INNER
        k   = 3 - n                          # highest row first
        row = p + k*4                        # interleaved row map
        emit framebuffer[row][b]
```

Driving it with the row-major order a standard library uses puts **36 of 64
bytes in the wrong place**. The failure mode is *not* a blank panel — it is
letters broken into fragments scattered across the display, which looks exactly
like a wiring fault and sends you hunting in the wrong place.

### 2.2 HUB12 connector pinout (16-way IDC)

Odd pins are OE then all grounds; even pins carry signals.

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | OE | 2 | A |
| 3 | GND | 4 | B |
| 5 | GND | 6 | C (1/8 scan only) |
| 7 | GND | 8 | CLK |
| 9 | GND | 10 | LAT (also marked STB / SCLK) |
| 11 | GND | 12 | DR — the data line |
| 13 | GND | 14 | DG — second colour, unused on white panels |
| 15 | GND | 16 | D, or not connected |

Note the names are a trap: the pin called OE is active **high** on these panels
even though HUB75 uses active low, and the data line is inverted.

### 2.3 Chain direction

The first bits sent travel furthest, so **framebuffer panel 1 ends up in the
panel furthest from the ESP32**. This is counterintuitive and depends on which
end you ran the ribbon from, so it is never hardcoded — see §6.2.

---

## 3. Wiring

### 3.1 Direct drive (current design, no level shifter)

Single channel:

| ESP32 | → | HUB12 pin | Signal |
|---|---|---|---|
| GPIO22 | → | 1 | OE |
| GPIO32 | → | 2 | A |
| GPIO33 | → | 4 | B |
| GPIO18 | → | 8 | CLK (VSPI SCK — must stay 18) |
| GPIO4 | → | 10 | LAT |
| GPIO23 | → | 12 | DR data (VSPI MOSI — must stay 23) |
| GND | → | 3 | ground (any odd pin 3–15) |

Dual channel (one ESP32, two independent chains):

| Signal | HUB12 pin | Channel A | Channel B |
|---|---|---|---|
| OE | 1 | GPIO22 | GPIO26 |
| A | 2 | GPIO32 | GPIO27 |
| B | 4 | GPIO33 | GPIO21 |
| CLK | 8 | GPIO18 (VSPI) | GPIO14 (HSPI) |
| LAT | 10 | GPIO4 | GPIO25 |
| DR | 12 | GPIO23 (VSPI) | GPIO13 (HSPI) |
| GND | 3 | GND | GND |

Only CLK and DR are fixed, because they are the hardware SPI pins of their
respective buses. Everything else is a plain GPIO and can move.

**Deliberately avoided:** GPIO19 (VSPI MISO, and the pin that failed on the
user's board — see §8.6), GPIO2 (boot strapping pin and onboard LED), GPIO 6–11
(flash), GPIO 34–39 (input only), GPIO 0/12/15 (strapping).

GPIO14 pulses briefly at power-up, so channel B may flash while booting. Harmless.

### 3.2 The 3.3 V question — honest position

The panel's input buffer is a 5 V 74HC-class part. At a 5 V supply its datasheet
needs ~3.5 V to guarantee a logic HIGH; the ESP32 gives 3.3 V. **This is
formally out of spec.**

In practice typical HC silicon switches near 2.5 V at room temperature, which is
why direct drive works on the bench. What is lost is *margin*: the threshold
rises with temperature and with supply voltage, so a display that is perfect
indoors can turn flaky in the sun.

**If it is marginal, the single best fix is to turn the panel's 5 V supply down
to about 4.5 V** on its trim pot. An HC threshold scales at roughly 0.7 x VCC,
so 5.0 → 4.5 V drops the guaranteed threshold from ~3.5 V to ~3.2 V, which 3.3 V
then clears properly. Slightly dimmer, runs cooler. Do **not** use a series
diode: at 4 A it burns watts and sags.

Other mitigations, in order: keep the ribbon under ~20 cm; lower the SPI clock
(`/f 2`); maximum GPIO drive strength (already set in code via
`gpio_set_drive_capability(..., GPIO_DRIVE_CAP_3)` — this cannot raise 3.3 V but
it stiffens the output against the ribbon's capacitance).

**For a permanent 19-cabinet install, put a 74HCT245 back in.** Not 74HC — see
§8.5.

### 3.3 74HCT245 wiring (if used)

Counter-intuitive numbering: input **An is pin (n+1)**, its output **Bn is pin
(19−n)**. A1 is pin 2 but B1 is pin 18 — they are *not* opposite each other.

| 245 pin | Connect to | Why |
|---|---|---|
| 20 (VCC) | +5 V | must be 5 V, not 3.3 V |
| 10 (GND) | GND | common with ESP32 and panel |
| 1 (DIR) | +5 V | selects A→B direction |
| 19 (/OE) | GND | enables the outputs |

### 3.4 Power

The HUB12 ribbon carries **no power**. Each panel is fed from its own pair of
wires back to the 5 V supply — **parallel, never daisy-chained** through another
panel's terminals, because the volt drop dims the far panels and corrupts their
logic.

Budget ~4 A per panel at full white (a 32x16 white module can pull 3–4 A). A
5 V 4 A supply is fine for one panel of text but will brown out on an all-white
test. All grounds common with the ESP32.

**A browning-out panel looks exactly like a wiring fault.** Rule this out first.

---

## 4. Software architecture

### 4.1 Refresh

- **The tick is a hardware timer, the row work is a task on core 1** (changed
  2026-12-16, §8.23). One hardware timer per channel (Arduino timers 2 and 3;
  `esp_timer` owns group 0 timer 1) fires at exactly the row period. Its
  interrupt, in IRAM, only wakes the `scan` task (core 1, priority 20, above
  `loop()`), which does the SPI write, latch and address as before. SPI is
  legal there; it is not legal in the interrupt itself.
- `/d` on the serial monitor prints the clock, chip temperature and free memory, and the worst start delay of the scan task;
  the sketch also warns by itself when a row starts more than a third of a
  period late.
- Per phase: pack framebuffer → SPI write → blank OE → latch → set address →
  unblank OE → schedule the blank.
- **At full brightness a row stays lit until the next row is latched.** Below
  100% it is blanked early by a one-shot `esp_timer` (95% of phase x
  brightness). The older note here, that a fixed 95% on-time made a late
  callback dim a row, did not hold: the blank was timed from the end of the SPI
  shift, so it always fell after the next tick and did nothing at full
  brightness. What keeps rows even is a steady tick (above), not the blank.
- **Phase length adapts** to panel count and SPI clock:
  `phaseUs = max(1200, shiftTime*2 + 250)`, so a long chain cannot starve
  itself. 1–8 panels ≈ 208 Hz, 16 ≈ 196 Hz, 32 ≈ 108 Hz. All flicker-free.

### 4.2 Double buffering

Drawing goes to a back buffer; `present()` swaps a pointer and copies forward.
Without it the scan timer catches a half-cleared framebuffer and scrolling text
tears visibly 25 times a second. The swap is a single pointer store, so the scan
task always sees one complete frame.

### 4.3 Geometry: grid mapping

Panels are described as a **grid: across x down**. That covers every
arrangement, including the Type 5 cabinets:

```
logical (lx, ly)  ->  grid cell (gx, gy) = (lx/32, ly/16)
                  ->  chain module via gridToModule()
                  ->  chain x = module*32 + (lx%32),  chain y = ly%16
```

`gridToModule()` takes four switches that cover every sane cabling scheme:

| Switch | Meaning |
|---|---|
| serpentine | the cable snakes back along each row (the usual way) |
| start right | the chain begins at the right end of its row |
| start below | the chain begins on the bottom row |
| reverse | the whole order is back to front |

Buffers are `calloc`'d at runtime when the grid changes, so the panel count is a
dashboard setting rather than a recompile.

### 4.4 Surfaces (dual-channel builds)

A **Surface** is one logical picture that lands on one or more channels (three
outputs and joining only two of them: §14):

| Link mode | Result |
|---|---|
| Separate | two surfaces, one per channel, independent messages |
| Side by side | one surface: A left, B right |
| Stacked | one surface: A top, B underneath |
| Mirror | B repeats exactly what A shows |

The joined modes are the real "parallel display" idea: the picture is split
across two **shorter** chains that refresh simultaneously, so a big wall
refreshes faster and brighter than one very long chain would.

### 4.5 Fonts

Six fonts, selectable per surface from the dashboard, each with a **Bold** button.
Fonts 2 and 3 are in `fonts.h`; 4 onward and the bold faces are in `fonts_win.h`, which only the
receiver needs. The firmware has **one** decoder, because every font is stored the same
way.

| # | Font | Rows stored | Bold | Best from |
|---|------|------|------|------|
| 2 | Tahoma 32 | 44 | Tahoma Bold | 10 px |
| 3 | Times Serif | 41 | Times New Roman Bold | 14 px |
| 4 | Times New Roman | 67 | own bold face | 14 px |
| 5 | Arial | 62 | own bold face | 12 px |
| 7 | Bell MT | 70 | own bold face | 20 px |
| 8 | Calisto MT | 63 | own bold face | 14 px |

**Removed on request (2026-12-25): 0 System 5x7, 1 Bodoni Blk 24, 6 Arial Black.** Their
numbers stay empty, so the other fonts keep theirs. A cabinet that still has one saved gets
Arial (`fontFix()` in `fonts.h`; Arial Bold for 1 and 6). A new cabinet starts with Arial.
The 5x7 letters are kept as `LABEL_FONT`, only for the A1, A2 ... labels of Identify.

About 280 KB of flash; the receiver then fills 81% of an ESP32 and 77% of an S3 app
partition. `GFONT_META` in `fonts.h` sets the font order. **Add new fonts only at the
end**: cabinets remember a font by its number.

* **`fonts_win.h` is generated** by `scripts/esp32-fonts.py` (needs `pip install pillow`)
  from the fonts installed in Windows, then copied by `node scripts/esp32-sync.mjs`. A
  capital H is exactly 46 rows, so the Total wall at Fit shows it unscaled.
* **Licences:** Times New Roman, Arial, Tahoma, Bell MT and Calisto MT belong
  to Monotype and Microsoft. The bitmaps were made on a licensed PC for this scoreboard.
  Check the licences before putting `fonts_win.h` in a public repository or selling
  boards with it. Font 3, Times Serif, is the free look-alike: Liberation Serif Regular
  2.1.5 (SIL OFL 1.1; Google 2010, Red Hat 2012), attribution in the `fonts.h` header.
* **Bell MT's digits** are a quarter shorter than its capitals in the original. They are
  drawn at capital height here, so a score fills the panel.
* **Bold without a bold face** (no font needs it now): each stroke grows 1 LED to the right (2 from 24 px, 3 from
  40 px) but always leaves one dark LED, so the holes in 8 and B stay open.
* **Thin strokes:** below full size a stroke 1-3 rows thick can fall between two LED rows
  and vanish (e reads as c, 4 as 1). For the `fonts_win.h` faces the painter lights the
  best-covered LED of such a stroke. Fonts 2 and 3 do not need it.
* **One line for all letters:** see 8.25.
* **On the air:** bit 7 of the packet's `font` byte is bold. The packet is still 244 bytes,
  protocol 8. A cabinet flashed before this shows its own last font (Times Serif) instead;
  the dashboard then says which cabinets need `RX_panel` flashed again.
* **Serial:** `/t N` font, `/k` bold on or off.

**Font indexes changed** (the list got shorter), so the saved-font NVS key is
now `fn4`; a font chosen before this change is not reinterpreted as a
different font, the surface simply starts on the default font once.

Heights are the **measured ink extent**, not the name ("Tahoma 32" is 44 rows
tall). Every font can be drawn at any pixel height - see 4.7 - so a tall font is
no longer limited to a tall wall. The dashboard warns, before anything is sent,
when the chosen text height is taller than the wall or the message uses
characters the font does not have.

The transmitter defines `FONT_METADATA_ONLY` before including `fonts.h`, so it
gets the names and heights for its dropdown and links **none** of the bitmaps.


### 4.6 Panel order

Which physical panel is which position in the HUB12 chain used to be derived
on the fly from four switches (snake, start right, start below, reverse).
That covers the tidy cable paths and nothing else. Now those switches only
**build** an explicit table, and the table is the truth:

```c
uint8_t ord[MAX_PANELS];   // grid cell index -> chain position
bool    custom;            // true once hand-edited
```

`gridToModule()` is a lookup into it. Any arrangement can be described, so a
cabinet that was cabled awkwardly is fixed from the dashboard instead of with
a screwdriver.

Rules:

* The four switches regenerate the table and discard hand edits - that is
  what a switch is for.
* Changing the grid size regenerates it too; a 16-entry order is meaningless
  on an 8-panel wall.
* `swapModules(a, b)` exchanges where two panel **numbers** sit. The
  dashboard and the serial console both address panels this way, so there is
  one primitive, not two.

**The table must always be a permutation of `0..nPanels-1`.** It is not a
tidiness rule: `chanLogPixel()` multiplies the module number by `PANEL_W` to
get a framebuffer column, so a duplicate blanks one panel and doubles another,
and an out-of-range entry **writes past the end of the framebuffer**. Every
path that can set a table - NVS, the web form, the serial console, an ESP-NOW
packet - runs `orderValid()` first and falls back to the cable path if it
fails. Nothing trusts a table it did not build.

#### The workflow this exists for

Identify mode draws, on each panel, the number of the chain position that
panel occupies. That label is routed through the same mapping it describes,
so **each physical panel always shows its own chain number no matter what the
order table says** - the display is invariant. So:

1. Press **Identify panels**. Every panel shows its real chain number.
2. Read the wall.
3. Tap two cells in the dashboard grid to swap them, until the grid on the
   phone matches the numbers on the wall.
4. Press Save.

### 4.7 Text size in pixels, Fit, and text position

Replaced the old Auto/1x/2x/3x/4x buttons (protocol <= 4). The dashboard has
**Fit**, presets **8 11 16 24 30**, a slider from 3 px to the wall height and
**- / +** buttons for single-pixel steps (press and hold repeats about 9 times
a second). The number is the **height of the lit text in LED rows**, so "30"
on a 32 px wall lights 30 rows. A value just tapped is held for 0.7 s so the
reply to an earlier tap cannot snap the slider back under a later one.

**Fit** = the lit text fills the surface leaving **exactly one dark row at the
top and one at the bottom** (a 32 px wall -> 30 rows, rows 0 and 31 off).

*Why the size is measured on the ink and not the font's line box.* A font's
height includes room for ascenders and descenders that capitals never use.
Tahoma 32 is 44 rows tall but its capitals and digits are only 31-33 rows of
ink, so fitting the *box* to 30 rows would shrink capitals to ~21 rows and
leave about 5 dark rows top and bottom instead of 1. The window is therefore
the rows the message really lights, widened to at least the font's capital
height (`H`, or `0` in digit-only fonts) so a lone `-` or `.` is not blown up
to full height.

*Resampling* (rewritten 2026-12-16, §8.24). Each output pixel is lit when at
least half its area is ink, in exact integer arithmetic, with three rules:

- **Overshoot fold.** A glyph that pokes at most `os` rows (about 1/16 of the cap
  height, at least 1) past the cap line, and no further, has those rows read as
  part of its cap row. Round and flat capitals and digits are then the same
  height at every size.
- **Edges pinned.** A glyph's first and last ink column land on whole LED
  columns, so left and right stems round the same way and the same stem is
  never 3 LEDs in one letter and 4 in the next (a spread of at most 1 remains
  in a few sizes, in the other direction of rounding).
- **Tips.** Below half size, the output row holding a glyph's own top or bottom
  row lights on any ink, so the point of a V or 4 is not lost.

An exact multiple of the font height is still bit-identical to integer scaling.
Fonts are single-size bitmaps being resampled, not hinted at each size, so
small sizes of the serif fonts are rougher than large ones.

*Caveat.* The scale is derived from the current message, so adding a character
that extends the ink (a descender, a slash) changes the scale a little. For a
scoreboard whose text is capitals and digits the window is the same every time.

#### Text position (row offset)

**Up / Down / Centre** move the text by whole LED rows without changing its
size. `yOff` is added to the centred y: **+ is down**, 0 is centred, range
-127..127 (a signed byte; -128 is clamped so the value can be negated). Text
moved off the edge is clipped, never wrapped. Up/Down are *relative*
(`/set?ydy=1`) so quick taps and hold-repeat can never lose a step to a stale
reply; Centre is absolute (`/set?yoff=0`). Press and hold repeats.

On a **scrolling** surface a nudge redraws in place (`drawScrollFrame`) and
does **not** restart the scroll; the receiver does the same when only the
offset differs between two pushed states.

Wire: `Msg.sizePx` (one byte, 0 = Fit, 1-255) and `Msg.yOff` (signed byte),
protocol **v6**. Saved in NVS under the keys **`spx`** (size) and **`yo`**
(offset), so an old saved `size` value of 0-4 is never read as 0-4 pixels. Web
arguments: `/set?szpx=` (not `px`, which is the panel count), `ydy`, `yoff`.

### 4.8 The dashboard page is a separate header

The web page (HTML, CSS and JavaScript) is one raw string, `PAGE`, in its own
header: **`web_p5.h`** for `P5_dual_channel.ino` and **`web_tx.h`** for
`TX_dashboard.ino`. The sketch only does `#include "web_xx.h"` and serves it
with `server.send_P(200, "text/html", PAGE)`. Nothing is substituted into the
page, so the header is exactly what the phone receives; the move out of the
sketch was verified byte-for-byte (the compiled `PAGE` equals the text that used
to be inside each sketch).

To change the look or add a control, edit only the header. Rules (also at the
top of each header):

- it stays one raw string with delimiter `HTML`; the closing delimiter must not
  appear inside the page; no external resources (the access point has no
  internet);
- the page talks to the firmware only through `/state` (P5) or `/devs` (TX),
  `/set`, `/fonts`, `/save` (and `/discover`, `/push`, `/forget` on the TX);
- a **new setting** still needs firmware edits: the field in `stateJson()`,
  the argument in `handleSet()` / `applyArg()`, and, for the transmitter and
  receiver, the `Msg` field at both ends with the protocol version bumped;
- after editing, re-flash the board that serves the page. Receivers do not use
  it.

The headless-browser tests (`render_size.py`, `render_order.py`) read the page
from these headers.

---

## 5. ESP-NOW transmitter / receiver split

### 5.1 Topology

- **TX**: a bare ESP32, **no panels attached**. Hosts the WiFi AP and dashboard,
  discovers receivers, pushes state to each individually.
- **RX**: one ESP32 per cabinet, wired to panels.

**Why the transmitter drives nothing itself:** serving a web page means handling
TCP at unpredictable moments, and a delayed panel refresh is visible flicker.
Separating radio work from refresh work means ten phones connecting cannot
disturb the display. It also makes one spare ESP32 a universal replacement.

### 5.2 You never type a MAC address

ESP-NOW *is* MAC-addressed — that cannot be avoided. What is avoided is having
to look the addresses up:

1. The receiver broadcasts an announce to `FF:FF:FF:FF:FF:FF` on boot and every
   3 seconds. Broadcast needs no prior knowledge of anyone.
2. **The radio hands the transmitter the sender's MAC with every received
   packet** (`info->src_addr`, or the `mac` parameter on older cores). It is
   free; you do not have to ask.
3. The transmitter stores it, registers it with `esp_now_add_peer()`, and
   unicasts from then on.

Most tutorials hardcode a MAC because they only demonstrate one-way
sender → receiver: the sender never *receives* anything, so it has no packet to
learn the address from. Add the announce in the other direction and the problem
disappears.

### 5.3 Packet format (protocol v6)

233 bytes, inside the 250-byte ESP-NOW limit. **One packet per channel**, so
the 160-character message survives dual channel without being halved.

```c
typedef struct __attribute__((packed)) {
  uint8_t  magic, type, ver, flags;
  uint8_t  ch;                                 // which channel this describes
  uint8_t  linkMode, spiMHz, ident;            // node level
  char     name[16];                           // node level
  uint8_t  px, py, serp, right, below, rev, bright;        // per channel
  uint8_t  sizePx, modeSel, font;              // per surface; sizePx 0 = fit
  int8_t   yOff;                               // per surface; rows from centre, + is down
  uint8_t  custom;                             // per channel
  uint8_t  ord[MAX_PANELS];                    // per channel
  uint16_t speed;
  uint32_t uptime;
  char     text[160];
} Msg;                                          // sizeof == 234
```

Version 3 added the font for free - the spare `pad` byte became `font`.
Version 4 added the 32-byte panel-order table and its flag, taking the packet
to **233 bytes, 17 under the 250-byte ESP-NOW limit**. Version 5 renamed
`sizeMode` (0-4) to `sizePx` (0-255) in place - same byte, new meaning, so the
size did not change; the version bump makes an old receiver go quiet instead
of reading "2" as 2 pixels. Version 6 added the signed row offset (one byte), taking
the packet to **234 bytes, 16 under the 250-byte limit**. That headroom is the
budget for anything added later; past it the state has to be split across
packets.

Both ends must be reflashed together - an older receiver drops the packet on
the version check and goes quiet.

In a joined link mode both packets carry **surface 0's** text and style, so
whichever arrives first paints the same picture and the two can never
disagree. **This struct must stay byte-identical in `TX_dashboard.ino` and
`RX_panel.ino`** — any drift breaks the link silently. The link test asserts
`sizeof(Msg)` matches at both ends.

### 5.4 Reliability design

| Choice | Reason |
|---|---|
| Whole-state pushes, never incremental | A dropped packet costs one late update instead of leaving a cabinet permanently out of step |
| Send again until the cabinet itself answers with what was sent, up to 6x | The radio-level ack only says a packet arrived, not which channel shows what (§15.2) |
| Re-push every 15 s | A receiver that reboots repairs itself with nobody touching the dashboard |
| Receiver ignores an identical push | Otherwise every re-push would jerk a scrolling message back to its start |
| Reboot detected by uptime going backwards | Uptime only ever climbs, so a lower figure proves a restart. Recovery ~100 ms instead of up to 16 s |
| Receiver saves pushed state to flash, debounced 30 s | A cabinet powered up with the transmitter off still shows the right content; debounced because NVS has a finite erase count |

### 5.5 Channel

**Both ends must be on the same WiFi channel.** This is the number one ESP-NOW
failure and it is *silent* — everything looks correct and nothing arrives. Pinned
to channel 1 (`ESPNOW_CHANNEL`) at both ends; the TX's AP forces it and the RX
matches with `esp_wifi_set_channel()` wrapped in promiscuous on/off.

### 5.6 Range

Use **ESP32-32U** boards with external antennas at both ends. Across a cricket
ground that matters far more than anything in software.

---

## 6. Operating procedure

### 6.0 Before you flash: the sketch folder

Arduino requires a sketch to sit in a folder of its own name, and every
header it includes must sit **beside the .ino in that same folder**:

```
P5_dual_channel/            (single board, one or two channels)
    P5_dual_channel.ino
    fonts.h
    web_p5.h                <- the dashboard page
RX_panel/                   (receiver: no web page)
    RX_panel.ino
    fonts.h
TX_dashboard/               (transmitter)
    TX_dashboard.ino
    fonts.h                 <- the same file, copied
    web_tx.h                <- the transmitter's dashboard page
```

A missing header stops the build with `fatal error: fonts.h: No such file or
directory` (or `web_p5.h` / `web_tx.h`). The two web pages are different pages
and deliberately have different names, so the wrong one can never be dropped
into the wrong folder unnoticed. Keep the copies of `fonts.h` identical: the
font list is also the font order, so if they drift the dashboard index stops
meaning the same font on the receiver. The transmitter's copy adds no flash -
it defines `FONT_METADATA_ONLY` and links no bitmaps.

`RX_panel.ino` is flashed **unchanged** to every receiver. Receivers are told
apart by MAC (learned automatically) and named from the dashboard.

### 6.1 Bring-up order for a new panel or cabinet

Each step proves something the next one assumes. This is the whole point — you
stop guessing which of five things is wrong.

| Step | Sketch | Proves |
|---|---|---|
| P0 | `P0_pin_test` | the ESP32 drives each pin (and the 245 passes it at 5 V) |
| P1 | `P1_hub12_probe` | OE polarity, DATA polarity, scan rate, row map, chain order |
| P2 | `P2_hello` | a real framebuffer driver showing HELLO |
| P3+ | the application sketch | the finished behaviour |

### 6.1a Fixing a scrambled cabinet without re-cabling

Identify, read the wall, tap to match, save. See 4.6 - the panel order is a
dashboard setting now, so a cabinet whose chain does not follow any of the
four cable-path presets no longer needs rewiring.

Serial equivalent: `/o 3 5` swaps panels 3 and 5, `/o` alone resets to the
cable path and prints the current table.

### 6.2 Finding which panel is which

Never worked out by hand. The dashboard **draws the grid with the number it
expects on each panel**, and **Identify** puts those same numbers on the real
panels. Compare the two and flip the four path switches until they match. No
rewiring, no recompiling.

### 6.3 Per-receiver setup (no code edits)

1. Power it up — it appears in the device list by itself, usually within 3 s.
2. Tap it; set **Across x Down** for that cabinet (per channel on dual-channel
   builds).
3. Press **Identify**, compare with the grid shown, flip switches until they match.
4. Name it (BAT1, SCORE, OVERS).
5. Pick the font and **Text height** (Fit, or a pixel size such as 8, 11, 30; use - / + for single pixels) and nudge **Text position** up or down until it sits where you want.
6. Press **Save all** on the transmitter.

---

## 7. Diagnostic table — symptom to cause

| Symptom | Likely cause | Fix |
|---|---|---|
| Nothing at all, panel dark | panel has no 5 V of its own | the ribbon carries no power; feed the power header |
| Nothing, power confirmed | OE or DATA polarity inverted | P1: press `o`, then `d`, all four combinations |
| Nothing, polarities tried | plugged into the output connector | move to the input header |
| Works only while you touch a pin | floating input | a connection is loose — see §8.5 |
| Intermittent, works then fails | 74HC instead of 74HCT | replace with 74HCT245 or 74AHCT125 |
| Flickers and dims under test | supply too small for all-LEDs-on | 5 V 4 A or more per panel |
| Only every 4th row ever lights | panel is 1/8 scan, not 1/4 | P1 `k`, wire C to HUB12 pin 6 |
| **Letters appear but fragmented** | **stream layout wrong** | **set `COLBLOCK_OUTER 1`** |
| Text in wrong 4-row bands | row map or section order | P1 mode 4, set `ROWMAP_INTERLEAVED` / `SECTION_HIGH_FIRST` |
| Text smeared or shifted 1 px | wrong clock edge | `SPI_MODE2` instead of `SPI_MODE0` |
| Multi-panel: right image, wrong panel | chain direction | flip the path switches / Identify |
| Faint ghost of the next row | latch and OE overlap | already blanked across the latch; try blank-during-shift |
| Flicker bands rolling down | OE on-time not fixed | see §4.1 |
| Scrolling text tears | no double buffering | see §4.2 |
| Board will not accept a sketch | GPIO2 held by external circuit | move LAT off GPIO2 |
| Dashboard says online but display never changes | **ESP-NOW `ifidx`** | see §8.10 |

### 7.1 If you own a logic analyser

A cheap 8-channel USB analyser is the single biggest time-saver here. Capture
OE, A, B, CLK, LAT and DATA on a *known-good* controller driving a working
panel, then compare against the ESP32. Every unknown becomes something you read
off the trace.

### 7.2 Use a known-good reference

The user's W64A already drove these panels. Taking one module and one ribbon off
it, confirming they work there, then moving that exact module and cable to the
ESP32 rig eliminates panel, cable and power supply as variables in one move.
**Never debug with a module you have never seen working.**

---

## 8. Bug log — every problem and how it was found

This section exists so nobody re-derives these. Several are not findable by
reading code.

### 8.1 DMD32 cannot run on ESP32 core 3.x
Core 3.x rewrote the timer API: `timerBegin(0, 80, true)` became
`timerBegin(1000000)`, and `timerAlarmWrite` / `timerAlarmEnable` no longer
exist. Errors: *"too many arguments to function `hw_timer_t* timerBegin(uint32_t)`"*.
There are also community reports of CLK/LAT/DATA stuck at 0 V on core 2.0.14,
fixed by downgrading to 2.0.2 — consistent with the scan timer never firing.
**Resolution:** dropped the library entirely; `esp_timer` is version-stable.

### 8.2 GPIO19 is VSPI MISO
DMD32 puts the A address line on GPIO19, which is also VSPI's default MISO. A
bare `SPI.begin()` can claim the pin that A needs.
**Resolution:** always `SPI.begin(clk, -1, data, -1)` — MISO is never needed,
since the panel sends nothing back.

### 8.3 `NSIG` is a reserved macro
`const int NSIG = ...` failed with *"expected unqualified-id before numeric
constant"*. `NSIG` is defined in `signal.h`, which the ESP32 core pulls in via
`HardwareSerial.h`, so it expands to a number.
**Resolution:** renamed to `PIN_COUNT`; also avoided `HOLD`, `WALK`, `TOGGLE`.

### 8.4 The CLK toggle in the bit-bang probe is a no-op
P1 sets DATA, then pulses the clock through *both* a rising and a falling edge
before DATA changes. DATA is stable across the whole pulse, so both polarities
work whichever edge the shift register samples on. The panel behaving
identically either way is the **correct** result, not a bad reading. The clock
edge only becomes real with hardware SPI, where DATA changes on one edge and is
sampled on the other.

### 8.5 74HCT245 `/OE` floating, then a dead GPIO
Symptom: *"the LEDs only light while I touch pin 19"*. That is the textbook
signature of a floating CMOS input — a finger is a weak path to ground.
`/OE` (pin 19) must be hard-wired to GND and `DIR` (pin 1) to 5 V.
Later measurement showed GPIO19 itself reading 0.12 V when driven high.
**Resolution:** moved to direct drive with no buffer, and moved the A line off
GPIO19 to GPIO32. Also: **74HC is not a substitute for 74HCT** — at 5 V the HC
version needs ~3.5 V for a logic HIGH and the ESP32 gives 3.3 V, so it works on
the bench and fails in the field.

### 8.6 The packing loops were nested the wrong way — the big one
The first driver sent a whole 32-pixel row before moving to the next row. The
panel wants 8 pixels of a row, then the next row up. **36 of 64 bytes landed in
the wrong place**, producing scattered letter fragments.

Diagnosed by measuring where single bits land using the pixel-walk mode: bit 0 →
column 1, row 13; bit 8 → column 1, row 9. Those two readings plus the shape of
one lit section pinned the mapping exactly.

**Method note:** the original "verification" round-tripped the packing against
*its own assumption* and passed while being wrong. A self-consistency test
cannot catch a wrong assumption about physical hardware — only a measurement
can. The replacement test builds a model of the panel **from the measurements**
and runs the real driver source against it.

### 8.7 Scrolling text tears
The scan timer catches the framebuffer mid-redraw.
**Resolution:** double buffering (§4.2).

### 8.8 Flicker bands once WiFi is running
WiFi delays the scan callback; OE staying on "until the next callback" made late
rows brighter.
**Resolution:** fixed OE on-time (§4.1).

### 8.9 Arduino auto-prototype ordering
`error: 'Msg' was not declared in this scope`, pointing at a function the IDE
had not reached yet. The Arduino builder generates a prototype for **every**
function in a `.ino` and inserts them all **before the first function
definition**. Any user-defined type in a signature must be declared above that
point.
**Resolution:** protocol types moved to the top of the file, above every
function. A host compiler can never see this — it is an Arduino-only
transformation. Covered now by `ino_lint.py`.

Related: **default arguments in definitions** also clash with the generated
prototype (*"default argument given for parameter N"*). Avoided throughout.

### 8.10 ESP-NOW peer `ifidx` — sends fail silently
Symptom: discovery worked, the dashboard listed the receiver as online, and
nothing ever reached the panel.

`esp_now_peer_info_t p = {}` defaults `ifidx` to `WIFI_IF_STA`. The transmitter
runs `WiFi.mode(WIFI_AP)` — AP only — so the STA interface is not started and
every `esp_now_send()` returned `ESP_ERR_ESPNOW_IF` (0x3067) without
transmitting. **Receiving does not care about `ifidx`**, which is why
announcements arrived perfectly and the fault looked like a receiver problem.

**Resolution:** `p.ifidx = WIFI_IF_AP;` on the transmitter. Every send now
checks its return value and logs failures, and the dashboard shows
**"NOT REACHING RECEIVER"** when sends are not being acknowledged.

### 8.11 Appending a `char` to a `String` became a number
`j += *p` resolved to the integer overload, so `"GALLE"` serialised as
`"7165767669"` — the ASCII codes.
**Resolution:** `j.concat(c)` explicitly.

### 8.12 Word wrap split mid-word
`"WELCOME TO GALLE"` on a 32-px panel became `"WELCO"` / `"ME TO GALLE"`,
because only 5 characters fit and there is no space that early.
**Resolution:** if no word break fits on one line, scroll the whole message on
one line instead.

### 8.13 Receiver did not persist pushed state
A cabinet powered up with the transmitter off showed factory defaults.
**Resolution:** save to NVS 30 s after the last change (debounced, because
saving on every slider movement would burn the flash erase count).

### 8.14 Slow recovery after a receiver reboot
Repair relied on the 15 s re-push, so a reset cabinet showed stale content for
up to 16 s.
**Resolution:** detect the restart from uptime going backwards and push
immediately. Measured recovery: ~100 ms.

### 8.15 Misleading dead defines
The receiver still carried `AP_SSID` / `AP_PASS` / `AP_CHANNEL` from an earlier
single-box sketch. It runs no access point, but `AP_CHANNEL` looks exactly like
the setting you would change to move the radio channel — change it and nothing
happens; the real one is `ESPNOW_CHANNEL`.
**Resolution:** removed, with a comment naming the real one.

### 8.16 Dual-channel review findings (formal code review, 2026-12-13)

A reviewer with no knowledge of the session history was given the
dual-channel sketch. Findings worth recording:

**`setGrid()` could enable scanning with NULL framebuffers.** The
out-of-memory fallback allocated 1-panel buffers but never checked whether
*those* succeeded, then fell through to `scanEnabled = true`. The next timer
tick dereferences NULL inside the esp_timer task and panics the board.
*Fixed:* every pointer is checked; on failure the channel is left dark and
stopped, and `setGrid` returns false.

**`delay(10)` was a timing assumption, not a handshake.** `setGrid` freed
buffers and rewrote `bytesRow`/`bytesPhase` 10 ms after stopping the timer.
The worst-case scan callback duration scales with panel count and *inversely
with the SPI clock*, both user-settable — so 1 MHz on a long chain turns this
into a use-after-free inside `writeBytes()`. *Fixed:* `scanCb` claims a
`scanBusy` flag **before** testing `scanEnabled`, and `setGrid` spins until it
clears. That ordering is what makes it airtight: a callback that has already
passed the enable test is always waited for.

**`chanPresent()`'s swap was not atomic.** It swapped the pointers and *then*
`memcpy`'d into what had just become the back buffer — possibly the exact
buffer an in-flight `scanCb` had latched, producing a part-old part-new frame.
*Fixed:* the copy-forward is gone entirely. It was never needed, because every
draw path here clears first, and `present()` is now a single pointer store.
`fbShow` is `volatile`.

**A user-reachable UI lockup.** `sText`/`sChar` rasterised every character and
rejected off-screen pixels only *after* the call. 190 characters at 4x in
mirror mode cost ~425,000 `sPixel` calls per scroll step; at the fastest scroll
speed `loop()` never returned to `server.handleClient()` and the dashboard
died. Every one of those settings is reachable from the UI itself.
*Fixed:* whole-character clipping. Measured on the same worst case: **864
calls, a 490x reduction.**

**Stale surface reference in `handleSet()`.** The surface index was resolved
*before* the handler could change `linkMode` or the grid. `GET
/set?ch=1&link=0&text=HI` wrote "HI" to channel **A**. Latent with the stock
dashboard (it sends one field per request) but reachable from any hand-typed
URL. *Fixed:* the surface is resolved after link and grid are settled.

**The web hijacked the serial console's channel.** Both `/state` and `/set`
assigned to `selCh`, which `handleLine()` uses. Typing `/h 1` then waiting
2.5 s for a dashboard poll silently redirected every subsequent serial command
to channel A. *Fixed:* the web request's channel is a local, never `selCh`.

**Blank timer queued behind the other channel's scan.** Both channels'
callbacks share one esp_timer task, so channel A's blank can wait behind
channel B's scan — making that row *brighter*, which is exactly what the fixed
on-time design exists to prevent. Worst case measured on paper: 8 panels at
1 MHz gives a ~45% brightness error. *Fixed as far as is portable:* the blank
callback is `IRAM_ATTR`, writes OE through the GPIO registers directly, reads
only DRAM (the OE pin is cached in `Chan` because reading `PINS[]` from flash
in an ISR crashes when the cache is disabled), and is created with
`ESP_TIMER_ISR` dispatch — **falling back to task dispatch** if the IDF build
does not support it. This is the one change that could not be verified on
hardware here.

**Two-tone wall after a reboot.** Brightness is stored per channel but written
to both whenever linked. Saved in Separate mode with A at 100% and B at 20%,
then switched to joined and saved, the board came back visibly two-tone.
*Fixed:* on load, a joined mode forces both channels to channel A's brightness.

Also fixed: `px*py` computed on unvalidated ints could overflow and pass the
bounds test; `constrain()` is a macro that evaluated its first argument up to
three times (three NVS reads per setting); the scroll slider could not express
the firmware's 10–500 ms range; the dashboard overwrote the user's channel
selection from the server's response; and identify mode left `msgScale` and
`scrolling` stale if the grid changed while it was on.

---

### 8.17 Font band alignment - the tall glyphs split in two

The first decode of the uploaded fonts put the digits of Arial 38 bold in rows
0-23 and **their own bottoms again in rows 29-31**, with a blank gap between.
Droid Sans did the same. Reading the apetech format as plain band-major with
every band top-aligned in its byte is wrong whenever the declared height is
not a multiple of 8: the generator **bottom-aligns the final band**, so for a
27 px font in 4 bands the last band holds rows 24-26 in bits 5-7, not rows
24-31 in bits 0-7.

Found by counting all-blank rows strictly inside each glyph's ink extent under
both readings. On glyphs that must be vertically solid (`H I l 0 1 ...`):

| font | top-aligned gaps | bottom-aligned gaps |
|------|------------------|---------------------|
| Arial 14 | 62 | **0** |
| Arial 38 bold | 50 | **0** |
| every other apetech font | 0 | **0** |

Bottom-alignment is never worse and decisively better on the two fonts where
it matters. A single-band font has no padded final band, so System 5x7 stays
top-aligned - confirmed by rendering its `A` against the classic 5x7 glyph.

Had this shipped, half the fonts would have drawn recognisable-but-wrong
characters: the same failure mode as 8.6, and the same lesson - the decode was
only trusted once it had been rendered and looked at.

### 8.18 The font warning was invisible

`.warn{color:#d29922}` was inserted **before** `.hint{...color:#8b949e}` in the
stylesheet. Equal specificity, so the later rule won and every warning -
"no glyph in this font for: ...", "44 px tall, display is 32 px" - rendered in
the ordinary grey nobody reads. Caught by reading the computed colour in a
headless browser instead of trusting that the class had been applied. The rule
now comes after `.hint`, and the check asserts `rgb(210, 153, 34)`.

### 8.19 `ESP_TIMER_ISR` does not exist on Arduino core 2.x

Reported from a real build:

```
error: 'ESP_TIMER_ISR' was not declared in this scope
note: suggested alternative: 'ESP_TIMER_MAX'
```

The blank timer asks for ISR dispatch so it cannot queue behind the other
channel's scan callback (8.16). That was written with a **runtime** fallback:
try `esp_timer_create` with `ESP_TIMER_ISR`, and on failure retry with
`ESP_TIMER_TASK`. Useless, because the problem is at **compile** time. The
real enum is

```c
typedef enum {
    ESP_TIMER_TASK,
#if CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD
    ESP_TIMER_ISR,
#endif
    ESP_TIMER_MAX,
} esp_timer_dispatch_t;
```

so on a core built without that option the name does not exist at all, and no
amount of runtime checking rescues a symbol that never compiled. The compiler
suggesting `ESP_TIMER_MAX` is the giveaway: it can see the enum, and
`ESP_TIMER_ISR` is not in it. Arduino-ESP32 2.x is normally built without it.

Fixed with `#ifdef CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD` around the
whole choice, keeping the runtime fallback inside the branch where the symbol
exists.

**Why the host build missed it.** `stub/esp_timer.h` declared
`typedef enum { ESP_TIMER_TASK, ESP_TIMER_ISR } esp_timer_dispatch_t;`
unconditionally — the stub was **more permissive than the target**, so it
could not reproduce the stricter core. A stub that only models the easy
configuration cannot catch a configuration bug.

The stub now mirrors the real enum shape under the same `#ifdef`, defaulting
to the stricter form, and every sketch is compiled **both ways**. Reverting
the fix now reproduces the exact reported error on the host, which is the only
evidence that the check works.

### 8.20 Text cut off on the 32x32 stack; no way to size text

Reported with photos: a giant "M" on two stacked panels with the top rows
missing. The dashboard was set to **Tahoma 32 at 1x**, and the font is **44 rows
tall** on a 32-row wall - exactly what the amber warning said ("44 px tall but
the display is only 32 px - will be cut off"). It was the documented height
mismatch, not a wiring or firmware fault, but the only remedy was to pick a
different font. The old size control (Auto/1x-4x) could only multiply, never
shrink.

Fix: sizing by pixel height with **Fit** (4.7). First version fitted the
font's line box; measuring the real fonts showed that leaves ~5 dark rows
instead of 1 for capitals in Tahoma, so the window became the message's ink.

Caught on the way: the first build of 4.7 failed the Arduino prototype
simulation with `'Sz' does not name a type` - the same class as 8.9, a new
struct defined after the first function. Moved above `struct Surf`.
`ino_proto_sim.py` is what found it; the host compiler alone had accepted it.

### 8.21 `#include nested too deeply` - `fonts.h` was the sketch

Reported from a Windows build:

```
In file included from ...\P5_dual_channel\fonts.h:54,
                 from ...\P5_dual_channel\fonts.h:54,   (repeated ~200 times)
...\fonts.h:46:21: error: #include nested too deeply
 #include <Arduino.h>
```

Line 54 of `fonts.h` was `#include "fonts.h"`, and lines 46-54 were the sketch's
include block. That is the **sketch's own text** saved under the name
`fonts.h`: the file includes itself until the compiler gives up. The real
`fonts.h` has no `#include` of itself (checked: 0 occurrences).

Cause: `fonts.h` was not re-sent with the previous batch because it had not
changed, and the sketch ended up saved over it. Fix: replace it with the real
file (about 176 KB as a text file, 28 KB of flash; it starts with
`fonts.h - glyph tables for the ESP32 P10 HUB12 controller`). The sketch itself
is about 60 KB, so a `fonts.h` of that size is the wrong file. A folder holds
exactly `<sketch>.ino` and `fonts.h`. Always re-send `fonts.h` with the sketches.

### 8.22 A check that read the wrong file

While proving the new `fonts.h`, a small test program printed Arial 14 where
Bodoni should be. The test was fine; it was **reading an old `fonts.h` left in
`/tmp`** from an earlier session, because `#include "fonts.h"` searches the
directory of the file that includes it before `-I`. Fixed by including the file
by absolute path, and the stale copy was deleted. The same trap applies to any
host test compiled from a scratch directory.

---

### 8.23 Flicker: the scan ran where Wi-Fi runs, and the score was written to flash

Reported: "sometimes a little flickering". No instrument on the boards, so this
is from reading the code; **not confirmed on hardware**.

1. The scan was an `esp_timer` task callback. That task is pinned to core 0 with
   the Wi-Fi driver and the ESP-NOW callbacks, and is outranked by the Wi-Fi
   task. The receiver hears a discover every second, sends its own announce
   every 3 s and takes a push every 15 s, each of which can hold the scan back.
   A row is lit until the next row is latched, so a late tick lengthens one row
   and shortens the next. The §4.1 claim that the blank timer made this
   harmless was wrong (the blank fell after the next tick).
2. `applyState()` scheduled `settingsSave()` 30 s after **every** state change,
   which includes every ball, and it rewrote the message text. A flash write
   stops the instruction cache for milliseconds, and the scan callback runs
   from flash, so the panel froze with one row lit: one visible flash per ball.

Fix: hardware-timer tick + scan task on core 1 (§4.1); the score is no longer
saved or loaded, and a save is scheduled only when a **setting** differs
(`sameSettings()`). Cost: after a power cut a cabinet is blank until the radio
board's next push (a few seconds) instead of showing its old score. To check on
hardware: leave the board running with Wi-Fi traffic and type `/d`; "worst start
delay" should stay far below the period, and change the score a few times and
watch for a blink 30 s later (there should be none).

### 8.24 Fonts: the same size gave letters 1 px apart

Reported: raising the size gave two letters of different size, 1 px apart.
Measured with the painter ported to Node on the real tables
(`scripts/font-sim.mjs`). Two causes:

1. **Height.** In Tahoma the round glyphs (0 3 6 8 9 O C S) span source rows
   3-35 and the flat ones (1 4 7 H E I) rows 4-34, a row of overshoot top and
   bottom. The scale window covered the overshoot, so at 18 px the digits came
   out `18,17,18,18,17,17,18,17,18,18` rows tall. Other fonts have no overshoot.
2. **Stem width.** Each glyph was stretched over its own width with "light if any
   source pixel is lit", so a stem met the LED grid at a different fraction in
   each letter: 3 LEDs in one, 4 in the next. The stem width of the left and right
   stems of Tahoma was off by 1 or more LEDs in 17 of 25 sizes from 8 to 32 px.

Fix: §4.7 (overshoot fold, pinned edges, area coverage). Now height spread is 0
at every size from 5 to 40 px in all fonts, and the Tahoma stem spread is 1 LED in
2 of 33 sizes. Pinned by `test/fonts.test.js`, which was checked to fail with the
fold switched off.

### 8.25 Fonts: some letters stood 1 px higher or lower than others

Reported with "Thanujan". Measured in every font: the round small letters (a c e m n o r s)
are stored one row taller than the flat ones (u v w x z), so at about half of all sizes
their tops landed one LED higher. Bell MT b and v ended one LED above the bottom line, and
Times Serif V and W did at a few sizes.

Fix, in `RX_panel.ino`: each font has shared lines (bottom of letters, top of small letters,
top of tall letters, bottom of tails). `linesFor` rules (`topLine`, `botLine`) say which a
letter belongs to, `snapTop`/`snapBot` move a glyph that misses its line by a row onto it,
and `cutsFor` puts every line on a whole LED row and scales evenly in between. The height
asked for is unchanged. A test checks every letter and digit in all fonts, normal and bold,
from 7 to 46 px.

## 9. Verification — how this code is actually checked

**A host compiler cannot see three whole classes of failure in this project.**
Each needed its own tool.

| Tool | Catches |
|---|---|
| Host stubs for the Arduino/ESP32 APIs + `g++ -Wall -Wextra` | ordinary compile and type errors, unused variables |
| `ino_lint.py` | Arduino-only failures: auto-prototype ordering (§8.9) and default arguments in definitions |
| Font render to ASCII art | wrong glyphs, before they reach a panel |
| Packing simulator built **from the measured panel** | wrong stream layout (§8.6) |
| Grid-mapping test vs an independent reference render | wrong pixel placement across layouts and cable paths |
| TX/RX link test with a routing radio that enforces `ifidx` | protocol faults and the silent-send class (§8.10) |
| Surface test across link modes and unequal channel grids | wrong placement in side-by-side / stacked / mirror |
| Worst-case scroll cost measurement | UI lockups from unclipped rasterising |
| Formal code review by a reviewer with no session history | everything in §8.16 |
| Proof-rendering every glyph of every font as ASCII art | a wrong decode of a font format (8.17) |
| C render of `fonts.h` vs an independent Python decode of the originals | packing and the firmware pixel formula, 774 glyphs |
| Firmware `sText` into a real framebuffer, read back through the inverse panel mapping, vs a model | the whole render path including clipping |
| Font 0 diffed against the pre-change 5x7 renderer | regression on the one font that already worked |
| Arduino prototype hoisting simulated and compiled | `'X' was not declared in this scope` for types from a header |
| Computed CSS colour read in a headless browser | warnings that are present but invisible (8.18) |
| Generated order table vs the pre-change formula over 512 grid x switch combinations | any regression in the ordinary cable paths |
| 1600 random swaps across every grid, checking every cell stays in the framebuffer | the out-of-range write that a bad order would cause |
| Malformed order tables (duplicate, out of range, wrong length) pushed over the protocol | a corrupt packet reaching `gridToModule()` |
| Tap-to-swap driven in a headless browser, checking the request actually sent | a grid that looks right but wires up to nothing |
| Fit rendered on 5 wall sizes x 10 fonts x 11 messages (550 cases): rows 0 and H-1 never lit | Fit leaving a gap smaller than one LED (4.7) |
| Single glyphs at Fit: lit rows are exactly 1..H-2 | Fit not actually filling the wall |
| 8/11/30 px etc. across all fonts: lit rows == requested px and centred | a "30 px" that is not 30 LEDs |
| Every glyph of every font at scales 1-3 vs the OLD integer algorithm, rewritten independently | any regression for sizes that already worked (1830 checks) |
| Shrinking a one-row `-` at every height; lone `-` stays thin | strokes lost when shrinking; punctuation blown up |
| Deliberately broken renderers (gap 0, box window, point sampling, off-by-one centring) | the above tests going red when they should (626 / 97 / 3 / 717 failures) |
| Size card driven in a headless browser: presets, slider, over-height warning, request actually sent | a control that looks right but sends nothing |
| Worst-case scroll step with the new sampler | UI lockup from the heavier per-pixel work (about 14 us on the host) |
| fonts.h arrays for the three kept fonts compared with the previous file | an unintended change to fonts that already worked |
| C decode of fonts.h vs the source bitmaps, all four fonts (376 glyphs); one Times byte corrupted to prove the check reacts | wrong packing, wrong Times rasterisation |
| Offset 0..+-6 for every font and size: lit rows move exactly one per step, the picture is the centred one shifted, size unchanged | an offset that rescales, wraps or drifts (213 checks) |
| Offset extremes +-127 and +-60; scroll mode; scroll position kept when only the offset changes | crashes, writes outside the buffer, scroll restarting on every nudge |
| Offset through the protocol, 128 clamped, and through a real save/load (in-memory `Preferences` stub) incl. negative values | an offset that is lost, sign-flipped or not saved |
| Deliberate breakages (sign flipped, scroll ignores offset, receiver ignores it, not saved, sameAsCurrent ignores it, -128 unclamped, receiver always restarts scroll) | the tests going red when they should |
| Dashboard in headless Chrome: -/+ steps, quick taps, clamps at 3 and the wall height, Up/Down/Centre requests, hold repeats and release stops, font list | controls that look right but send the wrong thing |
| Every sketch compiled under BOTH core configurations (with and without `CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD`) | symbols that exist on one core build and not another (8.19) |

Each check above is only trusted once it has been shown to **fail** on the
broken version of the code. A green check that was never made to go red
proves nothing.

Two methodology lessons worth keeping:

1. **A round-trip test proves reversibility, not correctness.** The first
   packing test passed while the mapping was wrong because it validated the
   code against its own assumption. Ground truth has to come from the hardware.
2. **Prove the test fails before trusting it.** Each new check here was run
   against a deliberately broken version first. The `ifidx` test, for instance,
   reproduces the exact live symptom (discovery passes, everything else fails)
   when the one-line fix is reverted.

---

## 10. Sketch inventory

| File | Role |
|---|---|
| `P0_pin_test.ino` | Static pin driver; prove GPIOs and buffer with a multimeter |
| `P1_hub12_probe.ino` | Bit-bang probe; finds polarity, scan rate, row map, chain order |
| `P2_hello.ino` | Minimal verified driver, prints HELLO — keep as the known-good reference |
| `P2b_serial_text.ino` | Serial text entry, auto scroll, double buffered |
| `P2c_two_panels.ino` | Two panels side by side, runtime chain direction |
| `P2d_stacked_32x32.ino` | Two panels stacked, 32x32 with two text lines |
| `P2e_no_buffer.ino` | Direct 3.3 V drive, no 74HCT245, runtime SPI clock |
| `P2f_web_dashboard.ino` | Single channel + AP + web dashboard |
| `P3_scoreboard_node.ino` | Named fields updating independently (scoreboard shape) |
| `P4_multi_panel.ino` | Any grid of panels, runtime reconfigurable |
| `P5_dual_channel.ino` | **Two output channels from one ESP32**, link modes |
| `web_p5.h` | Dashboard page for `P5_dual_channel.ino` (HTML + CSS + JS) |
| `web_tx.h` | Dashboard page for `TX_dashboard.ino` |
| `fonts.h` | Glyph tables (four fonts), needed by P5, RX and TX |
| **`TX_dashboard.ino`** | **FINAL transmitter**: AP + dashboard + ESP-NOW master, dual-channel aware |
| **`RX_panel.ino`** | **FINAL receiver**: two panel chains + ESP-NOW slave |
| **`fonts.h`** | **ten glyph tables; required in the sketch folder of BOTH final sketches** |

The two files in bold are the ones to flash for the scoreboard. `RX_panel.ino`
goes **unchanged** to every receiver; they are distinguished by MAC (learned
automatically) and named from the dashboard. Everything else is a diagnostic
or a stepping stone, kept because `P1` and `P2` remain the right tools when a
new cabinet misbehaves.

---

## 11. Known limits and next steps

- Direct 3.3 V drive is out of spec (§3.2). Fine for development; add 74HCT245
  buffers for the permanent install.
- WiFi/ESP-NOW is fine as a prototype. For a permanent outdoor install consider
  wired RS485 or Ethernet (W5500) — far more reliable in a crowd of a few
  thousand phones, which is a real effect at a match.
- Rollout order: one module on a bench → one small cabinet (get the grid mapping
  right where it is cheap) → one Type 5 (largest case) → master + two cabinets →
  the rest. Only then consider a custom PCB; perfboard is adequate for a season
  and you will have learned what the PCB should be.
- Power and panels do **not** change. This replaces one control card per
  cabinet with a few dollars of parts.

---

## 12. Online and setup modes (added 2026-12-14)

This section replaces what §5.5 says about a fixed channel and an always-on
dashboard.

```
web app -> HiveMQ topic jcsb/v1/<match code>/hw -> TX (router Wi-Fi) -> ESP-NOW -> RX
```

| Mode | Wi-Fi | Web page |
|---|---|---|
| Online (normal) | joins a saved network | none |
| Setup (offline) | own network `P10-CONTROL` | http://192.168.4.1 |

* **Button:** hold BOOT (or a button from GPIO27 to GND) for 2 s, let go. The TX
  restarts into the other mode. With no network saved it starts in setup mode.
  A power cut brings it back online.
* **LED (GPIO2):** on = setup, fast blink = looking for Wi-Fi, slow blink =
  reaching the server, short flash every 3 s = listening.
* **Wi-Fi:** up to 5 saved networks, tried in turn. 2.4 GHz only.
* **Libraries** (TX only): `PubSubClient` (Nick O'Leary), `Crypto` (Rhys Weatherley).
* **Files:** `mode.h`, `cloud.h`, `rootca.h`, `web_tx.h` beside `TX_dashboard.ino`. Flash TX
  and every RX together.
* **Message:** `signature\nsequence\n` then 19 values, one per line. The order is
  set in `src/live/hardware.js`, `cloud.h` and `web_tx.h` (`FIELDS`).
* **Match code:** looked up after each start from Firestore `liveScores/current`
  (HTTPS, roots in `rootca.h`), then remembered. Nothing to paste.
* **P10-CONTROL password:** fixed, `AP_PASS` in `cloud.h`.
* **Security:** the score is Ed25519 signed and checked against the match code.
  The ESP-NOW radio link itself is not authenticated.
* **Channel:** the router decides it. TX puts its channel in `Msg.flags`; a
  receiver that hears nothing for 10 s steps through channels 1-13.
* **Settings:** after a restart the TX's saved copy wins over the receivers'.
* Originals from before these changes are in `original/`.
* **Not yet tested on hardware.** Both sketches compile on core 2.0.17.

---

## 13. Two-board transmitter and ID-based cabinets (protocol v8)

The v6 single transmitter (`original/single_board_v6/`) did Wi-Fi, MQTT, the
setup page and ESP-NOW on one chip, so ESP-NOW had to follow the router's
channel. v7 splits the work, in the style of the Home Automation system:

```
web app -> HiveMQ -> GATEWAY (S3) --UART 460800--> RADIO (S3) --ESP-NOW ch 1--> 19 cabinets
                     Wi-Fi, match, signature,       cabinet table, settings,     ESP32 dev modules
                     dashboard, Online/Offline      last score, re-push          drive the P10 panels
```

| Part | Folder | Owns |
|---|---|---|
| Gateway board | `Gateway/` | AP `P10-CONTROL` (Offline mode, or until the router is joined; off while Online and connected, then use the router address shown on the serial monitor), router, Firestore match lookup, MQTT, Ed25519 check, dashboard |
| Radio board | `Radio/` | ESP-NOW on channel 1 only, cabinets by ID, settings and last score in flash |
| Cabinet | `RX_panel/` | one P10 cabinet: ID, name, shown field and first grid set in `cabinet.h` |
| Shared | `shared/` | `proto.h`, `fonts.h`, `fonts_win.h` (receiver only); `npm run check:esp32` fails if a copy differs |

* **Identity:** a cabinet is its ID (`TOTAL`, `BOWLN`, ...; 1-7 characters), not its MAC.
  Replacing a dead board with one flashed with the same `CAB_PRESET` takes over the slot.
* **Fixed channel:** the radio board never joins Wi-Fi, so ESP-NOW stays on channel 1.
* **Flip A/B:** the dashboard switch "Swap outputs A and B" (stored per cabinet, `flip` in
  `Msg`, protocol 8) makes channel A drive the second socket and B the first, for
  ribbons plugged in the wrong way round. No re-wiring or reflash. The receiver
  swaps its pin/SPI-bus pointers live (`applyFlip()`) and saves the choice.
* **Packet:** 244 bytes (`Msg`, protocol 8). All receivers and the radio board must be
  reflashed together; a v6 packet is ignored.
* **The shown score field is fixed in the cabinet's code**, so the dashboard shows it
  read-only. The typed-message box appears only when the field is 0.
* **Failure behaviour:** gateway or internet down: the radio board keeps the last score and
  re-pushes it every 15 s. Radio board down: panels keep what they last drew. A restarted
  cabinet is sent its state within one announce (3 s).
* **UART:** one JSON object per line, longest accepted line 2048 bytes (`LINK_LINE_MAX`).
  Messages are listed in `shared/proto.h`.
* **Credentials:** copy `Gateway/secrets.example.h` to `secrets.h` (git-ignored). Without
  it the public broker is used and the dashboard password is made from the board's own
  address and printed on the serial monitor at 115200.
* **Not yet compiled or run on hardware.** The tests in `test/esp32.test.js` check the
  files against each other (sizes, names, commands, routes), not against a compiler.

---

## 14. Three-output receiver (ESP32-S3) and the Total cabinet (added 2026-12-25)

`RX_panel/` is one sketch for two boards. The board chosen in the Arduino IDE picks
the driver; radio, drawing, settings and serial console are the same code.

| Board in the IDE | Outputs | Driver | Core |
|---|---|---|---|
| ESP32 Dev Module | A, B | `driver_esp32.h` (one SPI bus each) | 2.0.x |
| ESP32S3 Dev Module, USB CDC On Boot: Enabled | A, B, C | `driver_s3.h` (all three shifted together) | built on 2.0.17; written for 3.x too |

`driver_s3.h` is the scan from the bench sketch `ESP32 S3 3 channel/P10_3ch`.

### 14.1 Wiring the Total cabinet (4 x 3 panels, 1280 x 480 mm)

One ribbon per row, four panels in each chain, instead of twelve in one chain.

| Row | Channel | OE 1 | A 2 | B 4 | CLK 8 | LAT 10 | DATA 12 | GND 3 |
|---|---|---|---|---|---|---|---|---|
| top | A, socket 1 | GPIO4 | GPIO5 | GPIO6 | GPIO7 | GPIO15 | GPIO16 | GND |
| middle | B, socket 2 | GPIO17 | GPIO18 | GPIO8 | GPIO9 | GPIO10 | GPIO11 | GND |
| bottom | C, socket 3 | GPIO1 | GPIO2 | GPIO12 | GPIO13 | GPIO14 | GPIO21 | GND |

By default the ribbon enters each row at its **left** panel, seen from the front.
Entering at the right: turn on "Chain starts at the right" for that channel.

1. `#define CAB_PRESET 1` in `cabinet.h`, board ESP32S3 Dev Module, flash.
2. The board starts as A + B + C stacked, 4 x 1 each, showing the Total. `CAB_SPLIT`
   does this; the same preset on a 2-output board still drives 4 x 3 from channel A.
3. Switch the old Total board off before the new one goes on: two boards with one ID
   show as DUPLICATE and the first one is kept.
4. On the dashboard press **Test pattern: Identify**. The wall must match the
   grid on the page: with ribbons entering at the left, A4 A3 A2 A1 on top, then B4-B1,
   then C4-C1 (number 1 is the panel furthest from the board). Ribbons in the wrong sockets: Advanced, "Which socket each channel uses".

### 14.2 What changed for every cabinet

* **Test patterns:** Identify, All LEDs, Panel edges (`ident` 0-3; serial `/p N`). All
  LEDs on draws the most power (about 4 A a panel).
* **Dimming** below 100% is timed by a 20 kHz hardware interrupt, not an esp_timer on the
  Wi-Fi core (same cause as §8.23).
* **Scrolling:** a short message forced to scroll no longer shows its second copy popping
  up inside the display.
* A channel left without memory stays dark instead of crashing the board.

### 14.3 Protocol: still version 8, still 244 bytes

* A receiver reports its number of outputs in `flags` of every announce. 0 means 2, so a
  receiver flashed before this change keeps working. (It treats test 2 and 3 as Identify.)
* `linkMode`: bits 0-1 separate / side by side / stacked / mirror, bits 2-3 which channels:
  all, A+B, B+C, A+C. `flip` is a row of `OUT_MAPS`; 1 is still "A and B swapped".
* **Flash the radio board and the gateway together** with the first 3-output receiver:
  the UART message has a third channel in it.
* The radio board stores cabinets in a new format (`k0`..`k18`). On its first start it has
  no cabinets; each one that is on reports its own settings and is listed again in
  seconds. Do this with the cabinets powered.
* When an ID comes back with a different number of outputs, the radio board drops the
  saved layout and takes the new board's.

### 14.4 How it was checked

* Receiver (both boards), radio and gateway compile on core 2.0.17.
* The real sketches were built for a PC and joined by a simulated radio, with panels
  simulated from the bits on the pins (§2). The 3-output Total wall is LED for LED the
  picture the old 4 x 3 board draws, in all four fonts. Also: patterns, socket maps,
  dimming, partial joins, chains of different length, board swap, restart from flash, and
  a receiver with the old firmware beside new ones. Four deliberate breakages were caught.
* `npm test` checks the pins, link modes and maps against each other.
* **Not run on hardware yet.** Bring-up order: one panel on socket 1, then row A, then B and
  C, then the whole cabinet; look for speckle (lower the panel clock) and flicker (serial `/d`).

## 15. Power, heat and sure delivery (added 2026-12-26)

Flash all three sketches. Order does not matter: old and new boards work together, and
saved settings are kept.

### 15.1 Cooler boards

* The Radio and receiver loops used to spin without a pause. They now sleep until a packet
  comes (which wakes them at once) or the next job is due: 2 ms at most on the Radio board,
  5 ms on a receiver.
* Radio, Gateway and the 2-output ESP32 receiver run at 160 MHz. **The S3 receiver stays at
  240**: its processor makes the panel clock, so a slower one would lower the refresh rate.
* Datasheet figures for an ESP32-S3 (v2.2, table 5-9, radio not counted): one core busy at
  240 MHz 65.9 mA, idle at 160 MHz 42.3 mA. Not measured on these boards.
* A scrolling message is painted once and then copied, not painted twice at every step. It
  takes up to 24 KB while it scrolls; when memory is short it is painted as before.
* Wi-Fi power saving stays off and transmit power stays full. Both would cost delay or range.
* **The LEDs use far more than all the boards together.** Brightness is the setting that
  really lowers power and heat: turn it down at night, and do not leave "All LEDs" on.

### 15.2 Sure delivery

* The Radio board waits for each cabinet's own answer and compares it with what was sent.
  Unanswered channels are sent again after 200, 400, 800 ms, then every second, 6 times at
  most; after 30 ms when the radio itself reports the failure. The push every 15 s remains.
* Before, one channel's success cancelled the retry of another, so a lost packet could wait
  15 s; and a cabinet switched off during play was called about 20 times a second for ever.
* Gateway: if the Radio board reports another score number than ours, the score is sent
  again (within 3 s). The match lookup runs in its own task, so it no longer holds up a
  score. After a lost MQTT connection it tries again after 2, 4, 8, then every 15 s.
* The Radio board writes flash only for a real change, not for every repeated score. After
  going back to older firmware, score cabinets start empty until the next score arrives.

### 15.3 How it was checked

Real sketches in the PC simulation (§2), before and after:

| | Before | After |
|---|---|---|
| Radio packets in 30 s with one cabinet switched off | 620 | 34 |
| Score shown, 20% of packets lost: 95% within | 15 s | 0.2 s |
| Two quick setting changes, 30% lost: missing after 4 s | 66 of 200 | 0 of 200 |
| Flash writes, same score for 10 min | 60 | 0 |
| One scroll step (PC time) | 0.465 ms | 0.025 ms |

Panel pictures are identical to the firmware before, LED for LED. Old Radio with new
receiver, new Radio with old receiver, and a restart from settings saved by the old firmware
all work. **Not run on hardware yet**: after flashing, type `/d` on a receiver once it is
warm and note the temperature, and watch for flicker.
