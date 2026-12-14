# Jaffna College Score Board System

A live cricket scoreboard. Scorers enter the match on a phone or laptop, and screens and LED panels follow over HiveMQ.

## Run

Needs Node 20.19 or newer.

```bash
npm install
npm run dev       # prints a Local and a Network address
npm test          # scoring rules and message signing
npm run build     # static site in dist/
```

## Pages

| Address | For | What it does |
|---------|-----|--------------|
| `/` | Public | Live board only, with share and full screen |
| `/editor.html` | Scorers | Username and password, scoring controls and the board |
| `/live.html` | Old links | Same as `/` |

Both addresses are permanent. The scorer records the match code in Firestore (`liveScores/current`, public to read), and the public page and the LED transmitter look it up there.

## Scorer account

In Firebase Console > Authentication > Users, add the user `jaffnacollege@jcsb.app`, then publish `firestore.rules`. On the sign-in page the username is `JaffnaCollege`. The password is kept by Firebase only, never in this code.

Several devices can score at once. If two enter the same ball, the second is refused with a warning.

## Put it online

1. `npm run build`
2. Netlify > your site > **Deploys**, drag the `dist` folder into the upload box.

With your own domain, add it in Netlify under **Domain management**, set `VITE_PUBLIC_URL=https://your-domain` in `.env`, and build and upload again so **Share** shows it.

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
