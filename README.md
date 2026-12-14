# Jaffna College Score Board System

A live cricket scoreboard. One person scores on a phone or laptop, and any number of screens follow over HiveMQ.

## Run

Needs Node 20.19 or newer.

```bash
npm install
npm run dev       # prints a Local and a Network address
npm test          # scoring rules and message signing
npm run build     # static site in dist/
```

## Pages

| Page | For | What it does |
|------|-----|--------------|
| `index.html` | Scorer | Scoring controls and the board |
| `live.html` | Public | Live board only, with share and full screen |

## Put it online

1. `npm run build`
2. Sign in at https://app.netlify.com/drop and drag the `dist` folder onto the page.
3. Open the address Netlify gives you, score from there, and use **Share** to send the live link.

To give the public the short address `.../live.html`, copy the code after `#watch=` in the shared link, add `VITE_MATCH_ID=that-code` to a `.env` file, build again and upload the new `dist` to the same site.

## Match day

1. Open the app on the scorer's device.
2. **Teams**: enter both team names and players, then **Send**.
3. **Score**: choose the two batsmen and the bowler, then tap each ball.
4. **Share**: scan the QR code or open the link on the display screen, then press **Full screen**.

To try it before going online, open the app with the **Network** address, not `localhost`. Only devices on the same Wi-Fi can reach it.

The match is saved on the scorer's device, so a refresh or a lost connection does not lose the score. Viewers catch up when the connection returns.

## HiveMQ

By default it uses the free public broker `wss://broker.hivemq.com:8884/mqtt`, which needs no account. It has no uptime promise.

Anyone can publish to a public broker, so each scorer device creates its own signing key. The viewer link holds the public half, and viewers ignore anything not signed by that device. Scores are still **readable** by anyone who looks at the broker, including the player names.

The key stays in the scorer's browser. Clearing the browser's data, or scoring from a different device, creates a new viewer link.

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
