# Jaffna College Score Board System

A single-file (HTML + CSS + JavaScript, no framework, no build step) live cricket scoreboard. It reproduces the wall-board layout plan of the Jaffna College scoreboard as a web dashboard, with a scorer's control panel underneath. Everything on the board updates automatically when a button is pressed.

Live page: https://claude.ai/artifact/EVAhGBMVZfJWLGpBwi6Jbg
Source file: `jaffna_college_scoreboard.html` (full code is at the end of this document).

---

## 1. Purpose and users

- **Scorer:** one person with a phone or laptop, tapping buttons ball by ball.
- **Audience:** people looking at the board display (top of the page).
- The page is mobile first. The board scales to any width; the control panel is touch friendly.

---

## 2. Reference layout (from the original plan drawing)

The first request came with a drawing "Layout plan of the Jaffna College score board". Each box number maps to a cabinet size (mm):

| No | Cabinet (mm) | Used for on the web board |
|----|--------------|---------------------------|
| 1  | 1280 x 480   | TOTAL (largest digits) |
| 2  | 320 x 320    | WKTS, bowler W |
| 3  | 640 x 320    | EXTRAS, INN overs, DAY overs, bowler O |
| 4  | 960 x 320    | Batsman score, bowler RUN, the four innings score boxes |
| 5  | 2560 x 320   | Names: batsmen, bowler, two team names |

Overall board 6900 wide; upper part 2750, lower part 2400 high. In the web version the proportions were kept as a grid, not as exact millimetres.

---

## 3. Final board layout (top to bottom)

```
+---------------------------------------------+
|     JAFFNA COLLEGE SCORE BOARD SYSTEM       |  header (crimson, gold text)
+---------------------------------------------+
|                  TOTAL                      |
|                [ 36 ]                       |
|       WKTS [ 2 ]        EXTRAS [ 0 ]        |
| BATSMAN                          OVERS      |
| [> NAME         ] [ 3(1) ]   INN  [ 3.0 ]   |
| [  NAME         ] [ 5(2) ]   DAY  [ 3.0 ]   |
| BOWLER                                      |
| [ NAME      ] [ O ] [ RUN ] [ W ]           |
| [ TEAM 1 NAME ]   [ TEAM 2 NAME ]           |
| 1st   2nd         1st   2nd   (innings)     |
| [36/2] [ - ]      [ - ]  [ - ]              |
+---------------------------------------------+
```

Things that were in earlier versions and were deliberately removed: the gold roof, the two round lamps, the crest box, the "THIS OVER" ball strip, and the bottom "Jaffna College Cricket" bar (its text moved to the top and renamed).

Details:
- The `>` marker shows who is on strike.
- Batsman score box shows `runs(balls)`.
- Overs are shown as `overs.balls`, e.g. `3.2`.
- Team innings boxes show `runs/wickets`, or `-` when that innings has not started. The live innings has a white outline.

---

## 4. Design tokens

| Item | Value |
|------|-------|
| Board wall | crimson `#9b1030` |
| Header | crimson `#9b1030`, gold text `#f6c94a` |
| Border | gold `#e3b23c` (0.8 cqw) |
| Digit box background | `#04060c`, border `#4a0816` |
| Digit colour | amber `#ffb020` with a soft glow (`text-shadow`) |
| Labels | `#f6dfe4` |
| Digit font | **Orbitron** (600/800), fallback monospace |
| UI font | **Barlow Condensed** (500/700), fallback system-ui |
| Page background | light `#e9edf5` / dark `#0a0f1d` |
| Panel | light `#fff` / dark `#131b30` |
| Primary button | navy `#0b2a6b` (light) / gold `#f2b632` (dark) |
| Danger button | `#c62828` |

Fonts load from Google Fonts. The page is allowed to use only scripts from cdnjs/jsdelivr/jquery/tailwind and stylesheets/fonts from Google Fonts. Nothing else is needed.

### Responsive scaling trick
The board wrapper has `container-type: inline-size`, and every size inside the board uses `cqw` (1 cqw = 1 percent of the board width). So the whole board scales like a picture on any screen with no media queries.

### Theme
CSS variables on `:root`. A light theme by default, a dark theme via `prefers-color-scheme: dark` and a manual "Switch light / dark page" button (`data-theme` on `<html>`). The board itself always keeps its crimson look.

### Mobile safe areas
`viewport-fit=cover` plus `env(safe-area-inset-*)` padding keep content clear of phone bars.

---

## 5. State model (JavaScript)

All match data lives in one object `S`, created by `fresh()`:

```js
S = {
  teams: { A: 'Jaffna College', B: 'Opponent' },
  cur: 'A1',                       // live innings: A1, A2, B1, B2
  slots: { A1:{r:0,w:0}, A2:{r:0,w:0}, B1:{r:0,w:0}, B2:{r:0,w:0} },
  extras: 0,
  balls: 0,                        // legal balls this innings
  day: 0,                          // legal balls today
  bat: [ {n:'Batsman 1', r:0, b:0}, {n:'Batsman 2', r:0, b:0} ],
  s: 0,                            // index of striker (0 or 1)
  bw: { n:'Bowler', balls:0, r:0, w:0 },   // current bowler
  bws: {},                         // saved figures of other bowlers
  rec: []                          // recent balls (kept in state, not shown)
}
```

Separate variables:
- `SQ = { A: [], B: [] }` squads (player name lists). Kept **outside** `S` so renaming/Send does not get mixed with match history.
- `H` undo stack, `R` redo stack (see section 7).

The **Total** and **Wickets** on the board are not stored separately. They are read from the live innings slot: `cs() = S.slots[S.cur]`. Changing "Live innings" therefore switches the big TOTAL and WKTS to that innings automatically.

Which team bats is the first letter of `S.cur` (`A1`/`A2` -> team A bats; `B1`/`B2` -> team B bats). The bowling team is the other one.

---

## 6. Scoring rules

All actions call `ready()` first (see section 9), then `snap()` (save undo state), change `S`, then `draw()` (re-render everything).

| Button | Effect |
|--------|--------|
| 0, 1, 2, 3, 4, 6 | Add runs to team total, to the striker (runs and balls), to the bowler. One legal ball. Odd runs (1, 3) swap strike. |
| Wicket | Team wickets +1, bowler wickets +1, striker faces the ball, one legal ball. Striker is replaced by "New batsman" and his name is removed from the batting squad list. Ignored once 10 wickets are down. |
| Wide | +1 to total, +1 extra, +1 bowler runs. Not a legal ball. |
| No ball | Same as wide. |
| Bye / Leg bye | +1 total, +1 extra, striker faces the ball, one legal ball, strike swaps. Not charged to the bowler. |
| Swap strike | Switches the striker. |

**Legal ball handling** (`legal()`): `balls++`, `day++`, bowler `balls++`. When `balls` reaches a multiple of 6 the over is finished and strike swaps (this stacks correctly with an odd-run swap, because the odd-run swap is skipped on the last ball of the over).

**Over format:** `Math.floor(b/6) + '.' + b%6`.

Assumptions: a wide or no ball adds exactly 1 run (no extra runs off the bat); no batting limit on overs; DAY overs only increase through play or Manual edit.

---

## 7. Undo and redo (3 steps each way)

- `snap()` pushes a JSON copy of `[S, SQ]` onto `H`, keeps only the last **3**, and clears `R`.
- **Undo:** push current state to `R`, restore from `H`.
- **Redo:** push current state to `H`, restore from `R`.
- Restoring goes through `load()`, which keeps the **current team names** (so renaming a team is never undone) and re-saves squads.
- Because squads are part of the snapshot, undoing a wicket also puts the batsman's name back in the list.
- Buttons are disabled (greyed) when their stack is empty.
- Reset clears both stacks.
- Manual Send and dropdown selections also create undo steps.

---

## 8. Teams, squads and dropdowns

**Teams and players** section of the control panel:
- Two team name inputs.
- Two textareas, "one player per line".
- **Send** button: trims, removes blanks and duplicates, saves.

Squads and team names are stored in `localStorage` under the key `jc-sb` (wrapped in try/catch, so the page still works if storage is blocked). They survive a refresh and are kept by Reset.

**Dropdowns** (in the Score controls area):
- Batsman 1 and Batsman 2: filled from the **batting** team squad.
- Bowler: filled from the **bowling** team squad.
- A batsman dropdown hides the player already chosen in the other batsman dropdown, so one player cannot be both batsmen. `pick()` also rejects it.
- Choosing a new batsman starts him on 0(0). Choosing the same name again does nothing.
- Choosing a **bowler** saves the old bowler's figures in `S.bws[name]` and loads the new bowler's saved figures (or zero). Switching back restores earlier figures.
- When "Live innings" changes: overs, extras, batsmen and bowler figures reset for the new innings (the slot scores stay).
- If a squad is empty the dropdown shows "Add players below".

Field order in the first control group (2-column grid): Batsman 1, Batsman 2, Bowler, Live innings. The Live innings field is moved last with CSS `order:1` (`.f label:has(#cur)`).

### Out batsmen
On wicket his name is removed from that team's squad (list and dropdown). To use him again, type the name in the players box and press Send. Note: he is also missing from that team's next innings until re-entered.

---

## 9. Input check before scoring

`ready()` blocks every scoring button (runs, wicket, wide, no ball, bye, leg bye) until Batsman 1, Batsman 2 and the Bowler are all selected. A name counts as "not selected" if it is one of: empty, `Batsman 1`, `Batsman 2`, `New batsman`, `Bowler`.

When blocked:
- nothing is added;
- a red toast appears at the bottom: "Select Batsman 1, Bowler first" (only missing players are named);
- the missing dropdowns get a red outline (`select.need`) that clears once a player is chosen.

---

## 10. Manual edit with Send

Fields: Total runs, Wickets (0-10), Extras, Overs this innings, Overs today. Nothing changes while typing. Pressing **Send** (or Enter in a field) applies all five values at once, clamps them (total max 9999, wickets 10, others 999), creates an undo step and shows "Sent ✓" for about a second. Overs are whole overs (`value * 6` balls).

Typed-but-unsent text is replaced by current values if another button re-renders the page. This is the intended behaviour.

---

## 11. Control panel (top to bottom)

1. **Score controls** buttons: `0 1 2 3`, `4 6` (primary), `Wicket` (red), `Wide`, `No ball`, `Bye`, `Leg bye`, `Swap strike`, `Undo`, `Redo`, `Reset`.
2. Dropdowns: Batsman 1, Batsman 2, Bowler, Live innings.
3. **Teams and players**: names, squads, Send.
4. **Manual score edit**: five numbers, Send.
5. **Switch light / dark page** button.

**Reset** needs two taps: the first changes the label to "Tap to confirm" for 3 seconds, the second resets the match. Team names and squads are kept.

---

## 12. Rendering

A single `draw()` function writes every value into the board and calls `sync()` to refresh the control panel (undo/redo disabled state, dropdown options, input values). Input values are only overwritten if that field is not currently focused (`put()`), so typing is never interrupted.

Element ids used by the board: `total, wkts, extras, bn0, bn1, bs0, bs1, inn, day, bwn, bwo, bwr, bww, tnA, tnB, A1, A2, B1, B2`.

---

## 13. Update history (how it was built)

1. **Version 1:** board from the layout drawing (roof, lamps, all boxes), plus scoring buttons, undo, reset, manual edit and name inputs.
2. Removed the crest and "This over" boxes.
3. Undo and Redo limited to 3 steps each.
4. Team squads, dropdowns for batsmen and bowler, Send buttons for typed input, per-bowler figures, saved squads.
5. Dropdown field order changed to Batsman 1, Batsman 2, Bowler, Live innings.
6. Out batsman removed from the list (undo restores it).
7. Fix: same player can no longer be both batsmen.
8. Roof and lamps removed, crimson board, bottom title moved to the top and renamed "Jaffna College Score Board System".
9. Scoring blocked with a notice until batsmen and bowler are selected.

---

## 14. Known limits and ideas

- Single device only: no live sharing between phones. To show the score on another screen, open the page there or add a shared-state backend.
- No ball-by-ball history list, scorecard export, wide/no-ball with extra runs, run-outs of the non-striker, retired players, powerplay or target/required-run display.
- Squads are per browser (localStorage).
- The crest/logo image was dropped. A real Jaffna College logo could be added to the header as an inline data URI.

---

## 15. Test checklist

- Tap 4 then 1: total 5, striker +5, bowler runs 5, overs 0.2, strike swapped after the 1.
- Six legal balls: INN and DAY show 1.0, strike swaps at over end.
- Wide: total +1, extras +1, overs unchanged.
- Wicket: WKTS +1, bowler W +1, name vanishes from the list, striker becomes New batsman; scoring is blocked until a new batsman is chosen.
- Undo, then Redo, up to three times.
- Select no players and tap a run: red notice, nothing added.
- Manual edit: change values, nothing changes until Send.
- Refresh the page: squads and team names are still there.

---

## 16. Prompt to recreate it

> Build a single-file HTML/CSS/JS cricket scoreboard for Jaffna College laid out like a wall board (header title, TOTAL, WKTS, EXTRAS, two batsmen with runs(balls), INN and DAY overs, bowler with O/RUN/W, two team names with 1st and 2nd innings score boxes). Crimson board with gold border, amber LED digits (Orbitron). Controls: 0,1,2,3,4,6, Wicket, Wide, No ball, Bye, Leg bye, Swap strike, Undo/Redo (3 steps each), Reset (confirm). Squad entry per team (one name per line, saved in localStorage); batsman and bowler dropdowns from the squads; out batsmen removed from the list; block scoring until players are selected with a red notice; Manual edit fields applied only with a Send button. Make it responsive with container query units.

---

## 17. Full source code

Copy everything in the block below into a file named `jaffna_college_scoreboard.html` and open it in a browser.

```html
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Jaffna College Scoreboard</title>
<meta name="claude:search" content="A live cricket scoreboard for Jaffna College laid out like a stadium wall board with total, wickets, extras, batsmen, bowler, overs and innings scores. Tap run, wicket and extras buttons and every display updates. Dark LED board with amber digits.">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<link href="https://fonts.googleapis.com/css2?family=Orbitron:wght@600;800&family=Barlow+Condensed:wght@500;700&display=swap" rel="stylesheet">
<style>
:root{--bg:#e9edf5;--panel:#fff;--ink:#14213d;--line:#c5cde0;--btn:#eef1f8;--acc:#0b2a6b;--accink:#fff;color-scheme:light}
@media (prefers-color-scheme:dark){:root:not([data-theme="light"]){--bg:#0a0f1d;--panel:#131b30;--ink:#e6ebf7;--line:#2a3555;--btn:#1c2744;--acc:#f2b632;--accink:#10182c;color-scheme:dark}}
:root[data-theme="dark"]{--bg:#0a0f1d;--panel:#131b30;--ink:#e6ebf7;--line:#2a3555;--btn:#1c2744;--acc:#f2b632;--accink:#10182c;color-scheme:dark}
*{box-sizing:border-box}
:root{padding-top:env(safe-area-inset-top,0px);padding-bottom:env(safe-area-inset-bottom,0px)}
body{margin:0;background:var(--bg);color:var(--ink);font:500 16px 'Barlow Condensed',system-ui,sans-serif;padding:14px}
.wrap{max-width:820px;margin:0 auto}
.board{container-type:inline-size;filter:drop-shadow(0 10px 22px #0005)}
.roof{height:15cqw;background:linear-gradient(#e3b23c,#a97c14);clip-path:polygon(50% 0,100% 100%,0 100%);display:flex;align-items:flex-end;justify-content:center;padding-bottom:1.2cqw}
.roof span{font:800 3.4cqw Orbitron,sans-serif;color:#0b2a6b;letter-spacing:.3cqw}
.wall{background:#9b1030;border:.8cqw solid #e3b23c;border-top:0;padding:2cqw 3.5cqw 3cqw;color:#f6dfe4;margin-top:-.1cqw}
.lbl{font-size:2.9cqw;text-align:center;letter-spacing:.15cqw;line-height:1.1;margin-bottom:.5cqw}
.seg,.name{background:#04060c;border:.35cqw solid #4a0816;border-radius:.8cqw;color:#ffb020;text-shadow:0 0 1.2cqw #ff9a0099;font-family:Orbitron,monospace;font-weight:800;display:flex;align-items:center;justify-content:center;white-space:nowrap;overflow:hidden}
.seg{font-size:5.4cqw;height:8.6cqw;padding:0 1cqw}
.name{font-size:3.6cqw;height:7cqw;justify-content:flex-start;padding:0 1.5cqw;text-transform:uppercase}
.name b{margin-left:auto;color:#fff;font-size:2.6cqw;text-shadow:none;padding-left:1cqw}
.row{display:grid;gap:2cqw;align-items:end;margin-bottom:1.8cqw}
.center{display:flex;justify-content:center;margin-bottom:1.8cqw}.center .seg{width:34cqw;height:11cqw;font-size:8cqw}
.lamps{grid-template-columns:1fr 1fr;align-items:center}
.lamp{width:9cqw;height:9cqw;border-radius:50%;border:.4cqw solid #e6ebf7;background:radial-gradient(circle at 35% 30%,#fff8,#1b2f6b 60%)}
.lamp.on{background:radial-gradient(circle,#fff,#ffd45a 55%,#a97c14);box-shadow:0 0 3cqw #ffd45a}
.lamps>div{display:flex;flex-direction:column;align-items:center}.lamps .seg{width:14cqw}
.r3{grid-template-columns:2.4fr 1fr 1.35fr}
.io{display:flex;align-items:center;gap:1.2cqw;justify-content:flex-end}.io .lbl{margin:0;font-size:3cqw}.io .seg{width:15cqw}
.r5{grid-template-columns:2.4fr 1fr 1fr 1fr}
.teams{grid-template-columns:1fr 1fr;gap:3cqw;align-items:start}
.t .pair{display:grid;grid-template-columns:1fr 1fr;gap:1.5cqw;margin-top:1cqw}
.pair .seg{font-size:4cqw;height:7cqw;padding:0}
.pair>div.act .seg{box-shadow:0 0 0 .5cqw #fff}
.logos{grid-template-columns:1fr 1fr;gap:3cqw;margin:0}
.logo{height:17cqw;border:.35cqw solid #2c3a63;border-radius:.8cqw;background:#081a44;display:flex;align-items:center;justify-content:center;gap:1.2cqw;font:800 4cqw Orbitron}
.logo i{font-style:normal;width:7cqw;height:7cqw;border-radius:50%;background:#e3b23c;color:#0b2a6b;display:grid;place-items:center;font-size:2.8cqw}
.ball{width:6.2cqw;height:6.2cqw;border-radius:50%;background:#1d2d63;color:#fff;font:700 2.6cqw Orbitron;display:grid;place-items:center}
.ball.w{background:#d33}.ball.x{background:#2a8a6a}.ball.f{background:#e3b23c;color:#10182c}
.logo.balls{flex-wrap:wrap;padding:1cqw}
.base{height:14cqw;background:#0c2358;border:.8cqw solid #e3b23c;border-top:.3cqw solid #e3b23c;margin-top:-.1cqw;display:grid;place-items:center;font:700 3cqw Orbitron;color:#e3b23c;letter-spacing:.4cqw}
.ctl{background:var(--panel);border:1px solid var(--line);border-radius:12px;padding:14px;margin-top:18px}
.ctl h2{font:700 20px 'Barlow Condensed';margin:0 0 10px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(74px,1fr));gap:8px}
button,input,select,textarea{font:inherit;color:var(--ink)}
button{background:var(--btn);border:1px solid var(--line);border-radius:8px;padding:12px 6px;font-size:18px;font-weight:700;cursor:pointer}
button:active{transform:scale(.96)}button:disabled{opacity:.4;cursor:not-allowed}#toast{position:fixed;left:50%;bottom:calc(20px + env(safe-area-inset-bottom,0px));transform:translate(-50%,30px);background:#c62828;color:#fff;padding:12px 20px;border-radius:10px;font-weight:700;font-size:18px;opacity:0;pointer-events:none;transition:.25s;z-index:20;max-width:90vw;text-align:center}#toast.show{opacity:1;transform:translate(-50%,0)}select.need{outline:3px solid #c62828}.send{padding:12px 28px;margin-top:12px}.f label:has(#cur){order:1}.hd{background:#9b1030;border:.8cqw solid #e3b23c;border-bottom:.3cqw solid #e3b23c;padding:3.2cqw 2cqw;text-align:center;font:800 3.6cqw Orbitron,sans-serif;letter-spacing:.3cqw;color:#f6c94a}button:focus-visible,input:focus-visible,select:focus-visible{outline:3px solid var(--acc);outline-offset:2px}
button.p{background:var(--acc);color:var(--accink);border-color:var(--acc)}button.d{background:#c62828;color:#fff;border-color:#c62828}
.f{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px;margin-top:12px}
.f label{display:flex;flex-direction:column;font-size:14px;gap:3px}
.f input,.f select,.f textarea{background:var(--bg);border:1px solid var(--line);border-radius:6px;padding:8px;font-size:16px;width:100%}
.sp{margin-top:14px}
</style>
</head>
<body>
<div class="wrap">
<div class="board">
  <div class="hd">Jaffna College Score Board System</div>
  <div class="wall">
    <div class="lbl">TOTAL</div>
    <div class="center"><div class="seg" id="total">0</div></div>
    <div class="row lamps">
      <div><div class="lbl">WKTS</div><div class="seg" id="wkts">0</div></div>
      <div><div class="lbl">EXTRAS</div><div class="seg" id="extras">0</div></div>
    </div>
    <div class="row r3" style="margin-bottom:.8cqw"><div class="lbl" style="grid-column:1/3">BATSMAN</div><div class="lbl">OVERS</div></div>
    <div class="row r3" style="margin-bottom:1cqw">
      <div class="name" id="bn0"></div><div class="seg" id="bs0" style="font-size:4cqw"></div>
      <div class="io"><span class="lbl">INN</span><div class="seg" id="inn"></div></div>
    </div>
    <div class="row r3">
      <div class="name" id="bn1"></div><div class="seg" id="bs1" style="font-size:4cqw"></div>
      <div class="io"><span class="lbl">DAY</span><div class="seg" id="day"></div></div>
    </div>
    <div class="lbl" style="text-align:left">BOWLER</div>
    <div class="row r5">
      <div class="name" id="bwn"></div>
      <div><div class="lbl">O</div><div class="seg" id="bwo"></div></div>
      <div><div class="lbl">RUN</div><div class="seg" id="bwr"></div></div>
      <div><div class="lbl">W</div><div class="seg" id="bww"></div></div>
    </div>
    <div class="row teams">
      <div class="t"><div class="name" id="tnA"></div>
        <div class="pair"><div id="A1"><div class="lbl">1st Innings</div><div class="seg"></div></div><div id="A2"><div class="lbl">2nd Innings</div><div class="seg"></div></div></div></div>
      <div class="t"><div class="name" id="tnB"></div>
        <div class="pair"><div id="B1"><div class="lbl">1st Innings</div><div class="seg"></div></div><div id="B2"><div class="lbl">2nd Innings</div><div class="seg"></div></div></div></div>
    </div>
  </div>
</div>

<div id="toast" role="alert"></div>
<div class="ctl">
  <h2>Score controls</h2>
  <div class="grid">
    <button data-r="0">0</button><button data-r="1">1</button><button data-r="2">2</button><button data-r="3">3</button>
    <button class="p" data-r="4">4</button><button class="p" data-r="6">6</button>
    <button class="d" id="wk">Wicket</button>
    <button data-x="wd">Wide</button><button data-x="nb">No ball</button><button data-x="bye">Bye</button><button data-x="lb">Leg bye</button>
    <button id="sw">Swap strike</button><button id="un">Undo</button><button id="rd">Redo</button><button id="rs" class="d">Reset</button>
  </div>
  <div class="f">
    <label>Live innings<select id="cur"><option value="A1">Team 1 – 1st</option><option value="A2">Team 1 – 2nd</option><option value="B1">Team 2 – 1st</option><option value="B2">Team 2 – 2nd</option></select></label>
    <label>Batsman 1<select id="sb0"></select></label>
    <label>Batsman 2<select id="sb1"></select></label>
    <label>Bowler<select id="sbw"></select></label>
  </div>
  <h2 class="sp">Teams and players</h2>
  <div class="grp"><div class="f">
    <label>Team 1 name<input data-t="A"></label><label>Team 2 name<input data-t="B"></label>
    <label>Team 1 players (one per line)<textarea id="sqA" rows="6"></textarea></label>
    <label>Team 2 players (one per line)<textarea id="sqB" rows="6"></textarea></label>
  </div><button class="p send" id="sendT">Send</button></div>
  <h2 class="sp">Manual score edit</h2>
  <div class="grp"><div class="f">
    <label>Total runs<input type="number" min="0" id="mT"></label>
    <label>Wickets (0–10)<input type="number" min="0" max="10" id="mW"></label>
    <label>Extras<input type="number" min="0" id="mE"></label>
    <label>Overs this innings<input type="number" min="0" id="mO"></label>
    <label>Overs today<input type="number" min="0" id="mD"></label>
  </div><button class="p send" id="sendM">Send</button></div>
  <div class="sp"><button id="th">Switch light / dark page</button></div>
</div>
</div>
<script>
const $=i=>document.getElementById(i);
const fresh=()=>({teams:{A:'Jaffna College',B:'Opponent'},cur:'A1',slots:{A1:{r:0,w:0},A2:{r:0,w:0},B1:{r:0,w:0},B2:{r:0,w:0}},extras:0,balls:0,day:0,bat:[{n:'Batsman 1',r:0,b:0},{n:'Batsman 2',r:0,b:0}],s:0,bw:{n:'Bowler',balls:0,r:0,w:0},bws:{},rec:[]});
let S=fresh(),H=[],SQ={A:[],B:[]};
try{const d=JSON.parse(localStorage.getItem('jc-sb')||'null');if(d){SQ=d.SQ;S.teams=d.teams}}catch(e){}
const save=()=>{try{localStorage.setItem('jc-sb',JSON.stringify({SQ,teams:S.teams}))}catch(e){}};
let R=[];const cap=()=>JSON.stringify([S,SQ]);const snap=()=>{H.push(cap());if(H.length>3)H.shift();R=[]};
const load=j=>{const t=S.teams;[S,SQ]=JSON.parse(j);S.teams=t;save()};
const cs=()=>S.slots[S.cur];
const ov=b=>Math.floor(b/6)+'.'+b%6;
function legal(){S.balls++;S.day++;S.bw.balls++;if(S.balls%6==0){S.s^=1;S.rec=[]}}
function note(t,c){S.rec.push([t,c]);if(S.rec.length>12)S.rec.shift()}
const BAD=['','Batsman 1','Batsman 2','New batsman','Bowler'];
const toast=t=>{const e=$('toast');e.textContent=t;e.className='show';clearTimeout(toast.t);toast.t=setTimeout(()=>e.className='',2800)};
function ready(){const m=[];if(BAD.includes(S.bat[0].n))m.push(['sb0','Batsman 1']);if(BAD.includes(S.bat[1].n))m.push(['sb1','Batsman 2']);if(BAD.includes(S.bw.n))m.push(['sbw','Bowler']);
 ['sb0','sb1','sbw'].forEach(id=>$(id).classList.toggle('need',m.some(x=>x[0]==id)));
 if(m.length){toast('Select '+m.map(x=>x[1]).join(', ')+' first');return false}return true}
function run(n){if(!ready())return;snap();if(cs().w>=10)return;const b=S.bat[S.s];cs().r+=n;b.r+=n;b.b++;S.bw.r+=n;note(n,n>=4?'f':'');legal();if(n%2&&S.balls%6)S.s^=1;draw()}
function extra(k){if(!ready())return;snap();const e=S.extras;if(k=='wd'||k=='nb'){cs().r++;S.extras++;S.bw.r++;note(k=='wd'?'Wd':'Nb','x')}
 else{cs().r++;S.extras++;S.bat[S.s].b++;note(k=='bye'?'B':'Lb','x');legal();if(S.balls%6)S.s^=1}draw()}
function wicket(){if(!ready())return;snap();if(cs().w>=10)return;cs().w++;{const k=S.cur[0],n=S.bat[S.s].n;SQ[k]=SQ[k].filter(x=>x!=n);save()}S.bat[S.s].b++;S.bw.w++;note('W','w');legal();S.bat[S.s]={n:'New batsman',r:0,b:0};draw()}
function draw(){
 const c=cs();$('total').textContent=c.r;$('wkts').textContent=c.w;$('extras').textContent=S.extras;
 [0,1].forEach(i=>{const b=S.bat[i];$('bn'+i).innerHTML=(S.s==i?'▶ ':'')+esc(b.n);$('bs'+i).textContent=b.r+'('+b.b+')'});
 $('inn').textContent=ov(S.balls);$('day').textContent=ov(S.day);
 $('bwn').textContent=S.bw.n;$('bwo').textContent=ov(S.bw.balls);$('bwr').textContent=S.bw.r;$('bww').textContent=S.bw.w;
 for(const k of['A','B']){$('tn'+k).textContent=S.teams[k];for(const n of[1,2]){const d=$(k+n),sl=S.slots[k+n];d.querySelector('.seg').textContent=(sl.r||sl.w||S.cur==k+n)?sl.r+'/'+sl.w:'-';d.className=S.cur==k+n?'act':''}}
 sync()}
const esc=s=>s.replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
function put(el,v){if(document.activeElement!==el)el.value=v}
function sync(){const c=cs();$('un').disabled=!H.length;$('rd').disabled=!R.length;$('cur').value=S.cur;put($('mT'),c.r);put($('mW'),c.w);put($('mE'),S.extras);put($('mO'),Math.floor(S.balls/6));put($('mD'),Math.floor(S.day/6));
 document.querySelectorAll('[data-t]').forEach(e=>put(e,S.teams[e.dataset.t]));
 const bt=S.cur[0],fl=bt=='A'?'B':'A';
 fill($('sb0'),SQ[bt].filter(x=>x!=S.bat[1].n),S.bat[0].n);fill($('sb1'),SQ[bt].filter(x=>x!=S.bat[0].n),S.bat[1].n);fill($('sbw'),SQ[fl],S.bw.n);
 put($('sqA'),SQ.A.join('\n'));put($('sqB'),SQ.B.join('\n'))}
const fill=(el,l,cur)=>{el.innerHTML='<option value="">'+(l.length?'Select player':'Add players below')+'</option>'+l.map(n=>`<option>${esc(n)}</option>`).join('');el.value=l.includes(cur)?cur:'';if(el.value)el.classList.remove('need')};
document.querySelectorAll('[data-r]').forEach(b=>b.onclick=()=>run(+b.dataset.r));
document.querySelectorAll('[data-x]').forEach(b=>b.onclick=()=>extra(b.dataset.x));
$('wk').onclick=wicket;$('sw').onclick=()=>{snap();S.s^=1;draw()};
$('un').onclick=()=>{if(H.length){R.push(cap());load(H.pop());draw()}};
$('rd').onclick=()=>{if(R.length){H.push(cap());load(R.pop());draw()}};
$('rs').onclick=()=>{if($('rs').dataset.arm){{const t=S.teams;S=fresh();S.teams=t}H=[];R=[];$('rs').textContent='Reset';delete $('rs').dataset.arm;draw()}else{$('rs').dataset.arm=1;$('rs').textContent='Tap to confirm';setTimeout(()=>{$('rs').textContent='Reset';delete $('rs').dataset.arm},3000)}};
$('cur').onchange=e=>{snap();S.cur=e.target.value;S.balls=0;S.extras=0;S.rec=[];S.bat=[{n:'Batsman 1',r:0,b:0},{n:'Batsman 2',r:0,b:0}];S.bw={n:'Bowler',balls:0,r:0,w:0};S.bws={};draw()};
const num=(id,max)=>Math.max(0,Math.min(max,parseInt($(id).value)||0));
const flash=b=>{const t=b.textContent;b.textContent='Sent ✓';setTimeout(()=>b.textContent=t,1200)};
$('sendM').onclick=e=>{snap();const c=cs();c.r=num('mT',9999);c.w=num('mW',10);S.extras=num('mE',999);S.balls=num('mO',999)*6;S.day=num('mD',999)*6;draw();flash(e.target)};
$('sendT').onclick=e=>{document.querySelectorAll('[data-t]').forEach(i=>{S.teams[i.dataset.t]=i.value.trim()||S.teams[i.dataset.t]});
 ['A','B'].forEach(k=>{SQ[k]=[...new Set($('sq'+k).value.split('\n').map(s=>s.trim()).filter(Boolean))]});save();draw();flash(e.target)};
const pick=(i,n)=>{if(!n||S.bat[1-i].n==n)return;snap();if(S.bat[i].n!=n)S.bat[i]={n,r:0,b:0};draw()};
$('sb0').onchange=e=>pick(0,e.target.value);$('sb1').onchange=e=>pick(1,e.target.value);
$('sbw').onchange=e=>{const n=e.target.value;if(!n||n==S.bw.n)return;snap();S.bws[S.bw.n]={balls:S.bw.balls,r:S.bw.r,w:S.bw.w};S.bw={n,...(S.bws[n]||{balls:0,r:0,w:0})};draw()};
document.querySelectorAll('.grp input').forEach(i=>i.onkeydown=ev=>{if(ev.key=='Enter')i.closest('.grp').querySelector('.send').click()});
$('th').onclick=()=>{const r=document.documentElement,d=getComputedStyle(r).colorScheme=='dark';r.dataset.theme=d?'light':'dark'};
draw();
</script>
</body>
</html>

```
