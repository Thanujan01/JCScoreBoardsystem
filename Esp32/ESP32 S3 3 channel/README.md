# P10 3-Channel Display (ESP32-S3)

One ESP32-S3 drives **three chains of P10 HUB12 panels**. Use each chain as its own
display, or join two or all three into one bigger display. The board makes its own
Wi-Fi network and a control page. It is a separate project: it shares no code or
settings with the scoreboard sketches. The scoreboard receiver (`Esp32/RX_panel`) has its
own copy of this driver for the Total cabinet: see `Esp32/Smart_P10.md` section 14.

**Status: compiles and links for the ESP32-S3 on core 2.0.17 and 3.3.5. It has not been
run on a board yet.** `node "Esp32/ESP32 S3 3 channel/check.mjs"` checks the pin map, the
page, the routes and the shift logic. Follow the bring-up order at the bottom.

## Flash

Open `P10_3ch/P10_3ch.ino` in the Arduino IDE.

- Board: **ESP32S3 Dev Module**, USB CDC On Boot: **Enabled**, core 2.0.17 or 3.x
- Libraries: none to install
- All files in `P10_3ch/` must stay together (`config.h driver.h paint.h scene.h
  settings.h web.h web_page.h fonts.h`)

## Use

1. Join the Wi-Fi network **P10-3CH** (password: `AP_PASS` in `config.h`, change it there).
2. Open **http://192.168.4.1**. A phone or Windows laptop may offer to open it for you.
3. Pick a **Layout**, type a message, set the number of panels on each output.

| Layout | Displays you get |
|---|---|
| A \| B \| C | three separate displays |
| A+B \| C | A and B joined, C alone |
| A \| B+C | B and C joined, A alone |
| A+C \| B | A and C joined, B alone |
| A+B+C | one display from all three |

Joined outputs can sit **side by side**, **stacked**, or **mirror** the first output.
Each display has its own message, font, text height, position, scrolling and speed.
Messages and settings are saved by themselves a few seconds after the last change.

Other controls: brightness per channel, panel count and cable path per channel, a
tap-to-swap panel order grid (with **Identify panels** to read the real numbers off the
wall), test patterns (identify, all LEDs on, panel edges), clock speed, and which
socket each channel uses.

## Wiring

Each output has its own six lines, so no ribbon is shared. Connect HUB12 pins:

| HUB12 pin | OE (1) | A (2) | B (4) | CLK (8) | LAT (10) | DATA (12) | GND (3) |
|---|---|---|---|---|---|---|---|
| **OUT1** | GPIO4 | GPIO5 | GPIO6 | GPIO7 | GPIO15 | GPIO16 | GND |
| **OUT2** | GPIO17 | GPIO18 | GPIO8 | GPIO9 | GPIO10 | GPIO11 | GND |
| **OUT3** | GPIO1 | GPIO2 | GPIO12 | GPIO13 | GPIO14 | GPIO21 | GND |

Channel A drives OUT1, B drives OUT2, C drives OUT3 by default. If a ribbon went into the
wrong socket, change it on the page under **Wiring and speed** instead of moving it.

- Feed every panel's 5 V directly from the supply, **in parallel**, never through another
  panel. About 4 A per panel at full white. Join all grounds.
- The panel inputs are 5 V parts driven at 3.3 V. That works on the bench but is out of
  spec. For a permanent install put a **74HCT245** (not 74HC) between the board and each
  ribbon, and keep ribbons short.
- Pins not used: 0 3 19 20 26-32 35-37 43-46 (boot, USB, flash, PSRAM, UART0).

## How it works

- **Parallel scan.** All three chains are shifted at the same time (three data lines, one
  clock write), so three chains cost the time of one and joined displays never show a
  seam. A shorter chain gets padding first, so its data still ends up in the right place.
- **Core 1 does nothing but scan** (hardware timer, IRAM, priority 20). Core 0 does Wi-Fi,
  the page, drawing and saving. The one exception is a flash write (saving): the ESP32
  pauses both cores for it, so one row can stay lit for a moment, a few seconds after a change.
- **Refresh rate** adapts to the work: shown on the page. Up to 32 panels per chain.
  If the picture is speckled lower the **clock speed**; for a faster refresh raise it.
- Text uses the painter proven on the scoreboard receivers: sized by pixel height, centred
  on the lit pixels, letters the same height at every size.

## Limits to know

- Printable ASCII only (the fonts have nothing else). Four fonts: 5x7, Bodoni 24,
  Tahoma 32 and Times Serif.
- Joined outputs of different size: the display is as tall or wide as the largest and the
  smaller one shows its part from the top left. Equal sizes look best.
- The Wi-Fi network password and page have no further login: anyone who joins the network
  can change the display. Change the password in `config.h`.
- When two or three outputs are joined and you change the picture, the outputs swap their
  new frame one after another within a few microseconds, so a joined display may tear for
  a single row phase (a few milliseconds). It is not normally visible.

## Bring-up order

Each step proves what the next one relies on.

1. **One output, one panel.** Power it, open the page, press **All LEDs on**, then
   **Identify panels**. If text is scrambled, lower the clock speed first.
2. **Add panels** to that output, set Across x Down, then use **Identify** and tap to match.
3. **Second and third output** one at a time. Check **Panel edges** on each.
4. **Join** outputs with the layouts. Watch for a seam or a shifted half.
5. Leave it running with a phone connected and look for flicker. The row period and Hz
   on the page should stay steady.
