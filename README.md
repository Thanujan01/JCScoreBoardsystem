# Jaffna College Score Board System

A live cricket scoreboard. Scorers enter the match on a phone or laptop, and screens and LED panels follow over HiveMQ.

## Run

Needs Node 20.19 or newer.

```bash
npm install
npm run dev       # prints a Local and a Network address
npm test          # scoring rules and message signing
npm run build     # both pages in dist/
npm run build:live    # viewer only, in dist-live/
npm run build:editor  # scorer only, in dist-editor/
```

## Pages

| Address | For | What it does |
|---------|-----|--------------|
| `/` | Public | Live board only, with share and full screen |
| `/editor.html` | Scorers | Username and password, scoring controls and the board |
| `/live.html` | Old links | Same as `/` |

On the separate scorer site, its bare address opens the sign in page too.

Both addresses are permanent. The scorer records the match code in Firestore (`liveScores/current`, public to read), and the public page and the LED transmitter look it up there.

## Scorer account

In Firebase Console > Authentication > Users, add the user `jaffnacollege@jcsb.app`, then publish `firestore.rules`. On the sign-in page the username is `JaffnaCollege`. The password is kept by Firebase only, never in this code.

Several devices can score at once. If two enter the same ball, the second is refused with a warning.

## Put it online: two separate sites

The viewer and the scorer are two Netlify sites built from this one repository. They share nothing except Firebase and the HiveMQ broker, so the score entered on the scorer site appears on the viewer site.

| | Viewer site | Scorer site |
|---|---|---|
| Netlify build command | `npm run build:live` | `npm run build:editor` |
| Publish directory | `dist-live` | `dist-editor` |
| Opens at | `https://viewer-name.netlify.app` | `https://scorer-name.netlify.app` (the sign in page) |
| Environment variables | `VITE_FIREBASE_PROJECT_ID` | all six `VITE_FIREBASE_*` and `VITE_PUBLIC_URL` |

For each site: Netlify > Add new site > Import from Git > choose this repository > fill in the build command and publish directory above > add the variables (Site configuration > Environment variables, **Import from a .env file** works) > Deploy.

`VITE_PUBLIC_URL` on the scorer site is the viewer site's address, for example `https://viewer-name.netlify.app`. The scorer's **Share** and **Live page** buttons use it. Without it they point back at the scorer site.

To keep one site with both pages, use `npm run build` and publish `dist`.

A custom domain is added under Netlify > Domain management, and `VITE_PUBLIC_URL` is changed to match.

## Scoreboard hardware (two S3 boards + 19 cabinets)

See `Esp32/Smart_P10.md` sections 13 and 14.

| Board | Sketch | Libraries |
|---|---|---|
| ESP32-S3 "gateway" | `Esp32/Gateway/Gateway.ino` | ArduinoJson v7, PubSubClient, Crypto |
| ESP32-S3 "radio" | `Esp32/Radio/Radio.ino` | ArduinoJson v7 |
| 19 cabinet receivers: ESP32 dev module (2 outputs) or ESP32-S3 (3 outputs, used for Total) | `Esp32/RX_panel/RX_panel.ino` | none |

**Wire the two S3 boards** (cross TX and RX, and join GND): gateway GPIO17 to radio GPIO16,
gateway GPIO16 to radio GPIO17, GND to GND.

**Flash each cabinet:** set `#define CAB_PRESET n` at the top of `Esp32/RX_panel/cabinet.h`
(1 Total, 2 Wickets, 3 Extras, 4 Batsman 1 name, 5 Batsman 1 runs, 6 Batsman 2 name,
7 Batsman 2 runs, 8 Innings overs, 9 Day overs, 10 Bowler name, 11 Bowler overs, 12 Bowler runs,
13 Bowler wickets, 14 Team 1 name, 15 Team 2 name, 16 Team 1 1st inns, 17 Team 1 2nd inns,
18 Team 2 1st inns, 19 Team 2 2nd inns) and flash. Do one number per board.

**Order:** flash the radio board, then the gateway, then the cabinets. Join `P10-CONTROL`, open
`http://192.168.4.1`, add the router, press Online. Hold BOOT 3 s on the gateway to switch
Online/Offline. Copy `Esp32/Gateway/secrets.example.h` to `secrets.h` first if you use a private broker.

**3-output Total cabinet:** wiring and first start are in `Esp32/Smart_P10.md` section 14.

All sketches compile on ESP32 core 2.0.17. The 3-output receiver has not been run on real panels yet;
`npm test` checks the files against each other only.

## Match day

1. Open the app on the scorer's device.
2. **Teams**: enter both team names and players, then **Send**.
3. **Score**: choose the two batsmen and the bowler, then tap each ball.
4. **Share**: scan the QR code or open the link on the display screen, then press **Full screen**.

To try it before going online, open the app with the **Network** address, not `localhost`. Only devices on the same Wi-Fi can reach it.

The match is saved in Firestore and on each scorer's device. Viewers catch up when the connection returns.

## HiveMQ

By default it uses the free public broker `wss://broker.hivemq.com:8884/mqtt`, which needs no account. It has no uptime promise.

Anyone can publish to a public broker, so the match has its own signing key, kept in a Firestore document only scorers can read. Viewers and the LED transmitter ignore anything not signed with it. Scores are still **readable** by anyone who looks at the broker, including the player names.

### Using HiveMQ Cloud instead

Create a free cluster, then add a `.env` file and rebuild:

```
VITE_MQTT_URL=wss://YOUR-CLUSTER.s1.eu.hivemq.cloud:8884/mqtt
VITE_MQTT_USERNAME=scoreboard
VITE_MQTT_PASSWORD=your-password
```

These values are built into the website, so anyone who opens it can read them. Use a login made only for this app, limited to the topics `jcsb/#`.

## Not included

Wide or no ball with extra runs, run out of the non-striker, ball by ball history, scorecard export and target display.
