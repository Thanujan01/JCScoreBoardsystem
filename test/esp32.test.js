// Checks that the ESP32 sketches and the web app agree with each other.
// None of this runs on a board: it guards the contracts between the files.
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { fresh } from '../src/cricket/engine.js';
import { hardwareFields } from '../src/live/hardware.js';

const read = (path) => readFileSync(new URL(`../${path}`, import.meta.url), 'utf8');
const PROTO = 'Esp32/shared/proto.h';

// The 19 values, in the order the web app sends them.
const FIELDS = [
  'Total', 'Wickets', 'Extras',
  'Batsman 1 name', 'Batsman 1 runs', 'Batsman 2 name', 'Batsman 2 runs',
  'Innings overs', 'Day overs',
  'Bowler name', 'Bowler overs', 'Bowler runs', 'Bowler wickets',
  'Team 1 name', 'Team 2 name',
  'Team 1, 1st innings', 'Team 1, 2nd innings', 'Team 2, 1st innings', 'Team 2, 2nd innings',
];

const defines = (text) => Object.fromEntries(
  [...text.matchAll(/^#define\s+(\w+)\s+(\d+)/gm)].map((m) => [m[1], Number(m[2])]));

const SIZE = { uint8_t: 1, int8_t: 1, char: 1, uint16_t: 2, int16_t: 2, uint32_t: 4, int32_t: 4 };

// Adds up the members of `typedef struct ... { ... } Msg;` (packed, so no padding).
function structSize(text, name) {
  const body = new RegExp(`typedef struct[^{]*\\{([^}]*)\\}\\s*${name};`).exec(text)?.[1];
  assert.ok(body, `struct ${name} not found`);
  const consts = defines(text);
  const code = body.replace(/\/\/.*$/gm, '').replace(/\/\*[\s\S]*?\*\//g, '');
  let total = 0;
  for (const decl of code.split(';').map((s) => s.trim()).filter(Boolean)) {
    const [, type, rest] = /^(\w+)\s+([\s\S]+)$/.exec(decl);
    assert.ok(type in SIZE, `unknown type ${type}`);
    for (const item of rest.split(',')) {
      const arr = /\[(\w+)\]/.exec(item);
      const count = arr ? (Number.isNaN(Number(arr[1])) ? consts[arr[1]] : Number(arr[1])) : 1;
      assert.ok(count > 0, `bad array size in "${item.trim()}"`);
      total += SIZE[type] * count;
    }
  }
  return total;
}

test('the radio packet is 244 bytes', () => {
  assert.equal(structSize(read(PROTO), 'Msg'), 244);
});

test('the radio packet stays inside the 250 byte ESP-NOW limit', () => {
  assert.ok(structSize(read(PROTO), 'Msg') <= 250);
});

test('the shared protocol file is copied unchanged into every sketch', () => {
  const run = spawnSync(process.execPath, ['scripts/esp32-sync.mjs', '--check'], { encoding: 'utf8' });
  assert.equal(run.status, 0, run.stdout + run.stderr);
});

test('the web app sends 19 values, as many as the radio protocol has', () => {
  assert.equal(defines(read(PROTO)).FIELD_COUNT, 19);
  assert.equal(hardwareFields(fresh()).length, 19);
});

// ---- cabinet table (Esp32/RX_panel/cabinet.h) ----
function cabinets() {
  const text = read('Esp32/RX_panel/cabinet.h');
  const rows = [];
  for (const block of text.split(/^#(?:el)?if\s+CAB_PRESET\s*==\s*/m).slice(1)) {
    const get = (key) => new RegExp(`#define\\s+${key}\\s+("[^"]*"|\\d+)`).exec(block)?.[1];
    rows.push({
      preset: Number(/^\d+/.exec(block)[0]),
      id: get('CAB_ID')?.replace(/"/g, ''),
      name: get('CAB_NAME')?.replace(/"/g, ''),
      field: Number(get('CAB_FIELD')),
      px: Number(get('CAB_PX')),
      py: Number(get('CAB_PY')),
    });
  }
  return rows;
}

test('there are 19 cabinets with unique short ids and names', () => {
  const rows = cabinets();
  assert.equal(rows.length, 19);
  assert.deepEqual(rows.map((r) => r.preset), Array.from({ length: 19 }, (_, i) => i + 1));
  assert.equal(new Set(rows.map((r) => r.id)).size, 19);
  for (const r of rows) {
    assert.match(r.id, /^[A-Z0-9]{1,7}$/, `id ${r.id}`);
    assert.ok(r.name && r.name.length <= 15, `name ${r.name}`);
  }
});

test('each of the 19 score values is shown by exactly one cabinet', () => {
  const fields = cabinets().map((r) => r.field).sort((a, b) => a - b);
  assert.deepEqual(fields, Array.from({ length: 19 }, (_, i) => i + 1));
});

test('the cabinet grids add up to the 154 panels of the real board', () => {
  const rows = cabinets();
  for (const r of rows) assert.ok(r.px * r.py >= 1 && r.px * r.py <= 32, r.id);
  assert.equal(rows.reduce((sum, r) => sum + r.px * r.py, 0), 154);
});

test('the receiver reads its identity from cabinet.h and not from the radio', () => {
  const ino = read('Esp32/RX_panel/RX_panel.ino');
  assert.match(ino, /#include "cabinet\.h"/);
  assert.match(ino, /#include "proto\.h"/);
  assert.doesNotMatch(ino, /typedef struct __attribute__\(\(packed\)\) \{\s*uint8_t\s+magic/);
  assert.match(ino, /strncpy\(m\.id, CAB_ID/);
  assert.match(ino, /m\.flags = NCH;/, 'the radio board must learn how many outputs it has');
  assert.doesNotMatch(ino, /strncpy\(nodeName, m\.name/);
  assert.doesNotMatch(ino, /getString\("name", nodeName/);
});

// ---- radio board (Esp32/Radio) ----
const fromComment = (label) => {
  const m = new RegExp(`${label}:\\s*([a-z ]+)`).exec(read(PROTO));
  return m[1].trim().split(/\s+/);
};
const GATEWAY_TO_RADIO = () => fromComment('gateway to radio');
const RADIO_TO_GATEWAY = () => fromComment('radio to gateway');

test('the radio board handles every gateway command', () => {
  const radio = read('Esp32/Radio/Radio.ino') + read('Esp32/Radio/uartlink.h');
  assert.deepEqual(GATEWAY_TO_RADIO(), ['score', 'set', 'push', 'forget', 'discover', 'save', 'hello']);
  for (const cmd of GATEWAY_TO_RADIO()) {
    assert.match(radio, new RegExp(`strcmp\\(cmd, "${cmd}"\\)`), `radio ignores "${cmd}"`);
  }
});

test('the radio board sends every message the gateway expects', () => {
  const radio = read('Esp32/Radio/Radio.ino') + read('Esp32/Radio/uartlink.h') + read('Esp32/Radio/cabinets.h');
  assert.deepEqual(RADIO_TO_GATEWAY(), ['ready', 'cab', 'offline', 'hb']);
  for (const t of RADIO_TO_GATEWAY()) {
    assert.match(radio, new RegExp(`\\["t"\\]\\s*=\\s*"${t}"`), `radio never sends "${t}"`);
  }
});

test('the radio board never joins Wi-Fi and stays on the fixed channel', () => {
  const radio = read('Esp32/Radio/Radio.ino');
  assert.doesNotMatch(radio, /WiFi\.begin\(|WiFi\.softAP\(|WiFiClient|WebServer/);
  assert.match(radio, /esp_wifi_set_channel\(ESPNOW_CHANNEL/);
});

test('the radio board only trusts printable cabinet ids and keeps 19 slots', () => {
  const cabinetsH = read('Esp32/Radio/cabinets.h');
  assert.match(cabinetsH, /static bool idValid\(/);
  assert.match(read('Esp32/Radio/Radio.ino'), /if \(!idValid\(m\.id\)\) return;/);
  assert.equal(defines(read(PROTO)).MAX_CAB, 19);
});

test('the radio board drops over-long and unterminated UART lines', () => {
  const link = read('Esp32/Radio/uartlink.h');
  assert.match(link, /LINK_LINE_MAX/);
  assert.match(link, /skipping/);
  assert.match(link, /\[\s*"t"\s*\]\s*=\s*"cab"|linkCab/);
});

test('a score with the wrong number of values or an old sequence is ignored', () => {
  const link = read('Esp32/Radio/uartlink.h');
  assert.match(link, /size\(\) != FIELD_COUNT/);
  assert.match(link, /seq < lastSeq/);
});

// ---- gateway board (Esp32/Gateway) ----
import { hardwareBody } from '../src/live/hardware.js';

const gatewaySource = () => ['Gateway.ino', 'link.h', 'match.h', 'net.h']
  .map((f) => read(`Esp32/Gateway/${f}`)).join('\n');

test('the web app sends a sequence number then the 19 values the gateway reads', () => {
  const lines = hardwareBody(7, fresh()).split('\n');
  assert.equal(lines.length, 1 + 19);
  assert.match(lines[0], /^\d+$/);
  const match = read('Esp32/Gateway/match.h');
  assert.match(match, /for \(int f = 0; f < FIELD_COUNT; f\+\+\)/);
  assert.match(match, /Ed25519::verify/);
});

test('the gateway sends every command the radio board understands', () => {
  const link = read('Esp32/Gateway/link.h') + read('Esp32/Gateway/match.h') + read('Esp32/Gateway/Gateway.ino');
  for (const cmd of GATEWAY_TO_RADIO()) {
    assert.match(link, new RegExp(`\\["cmd"\\]\\s*=\\s*"${cmd}"`), `gateway never sends "${cmd}"`);
  }
});

test('the gateway understands every message the radio board sends', () => {
  const link = read('Esp32/Gateway/link.h');
  for (const t of RADIO_TO_GATEWAY()) {
    assert.match(link, new RegExp(`strcmp\\(t, "${t}"\\)`), `gateway ignores "${t}"`);
  }
});

test('secrets stay out of git and the example has no credentials', () => {
  const tracked = spawnSync('git', ['ls-files'], { encoding: 'utf8' }).stdout.split('\n');
  assert.ok(!tracked.some((f) => f.endsWith('/secrets.h')), 'a secrets.h is tracked');
  assert.match(read('.gitignore'), /secrets\.h/);
  const example = read('Esp32/Gateway/secrets.example.h');
  assert.match(example, /#define MQTT_USER_DEFAULT\s+""/);
  assert.match(example, /#define MQTT_PASS_DEFAULT\s+""/);
  assert.match(example, /#define MQTT_HOST_DEFAULT\s+"broker\.hivemq\.com"/);
});

test('the gateway subscribes to the topic the web app publishes on', () => {
  assert.match(read('Esp32/Gateway/match.h'), /MQTT_PREFIX\s+"jcsb\/v1\/"/);
  assert.match(read('src/live/useLive.js'), /'jcsb\/v1'/);
  assert.match(read('Esp32/Gateway/match.h'), /\/hw/);
});

test('the gateway routes the dashboard needs are all registered', () => {
  const ino = read('Esp32/Gateway/Gateway.ino');
  for (const route of ['/', '/devs', '/fonts', '/set', '/scan', '/wifi', '/forgetnet', '/mode',
                       '/discover', '/push', '/forget', '/save']) {
    assert.match(ino, new RegExp(`server\\.on\\("${route}"`), `route ${route}`);
  }
});

test('the gateway tells the radio board it restarted and asks for its state', () => {
  const src = gatewaySource();
  assert.match(src, /\["cmd"\]\s*=\s*"hello"/);
  assert.match(src, /strcmp\(t, "ready"\)/);
});

test('a new match code makes the next score reset the radio board sequence', () => {
  assert.match(read('Esp32/Gateway/match.h'), /\["new"\]/);
});

// ---- dashboard page (Esp32/Gateway/web_gw.h) ----
const gwPage = () => read('Esp32/Gateway/web_gw.h');

test('the page lists the 19 score fields in the web app\'s order, after "Typed message"', () => {
  const m = gwPage().match(/var FIELDS=\[([^\]]*)\]/);
  assert.ok(m, 'no FIELDS array');
  const names = [...m[1].matchAll(/'([^']*)'/g)].map((x) => x[1]);
  assert.equal(names[0], 'Typed message');
  assert.deepEqual(names.slice(1), FIELDS);
});

test('the page addresses cabinets by id, never by list position', () => {
  const page = gwPage();
  assert.ok(!/[?&]dev=/.test(page), 'page still uses dev=');
  assert.match(page, /\/set\?id=/);
  assert.match(page, /\/forget\?id=/);
  assert.match(page, /\/push\?id=/);
});

test('the page loads nothing from the internet', () => {
  assert.ok(!/(src|href)\s*=\s*["']https?:/i.test(gwPage()));
  assert.ok(!/url\(\s*["']?https?:/i.test(gwPage()));
});

test('the page shows a read-only "shows" label', () => {
  const page = gwPage();
  assert.match(page, /id="shows"/);
  assert.match(page, /\.f\|\|\[0,0\]|d\.f\[/);
});

test('the page warns about a duplicate id, an unreachable radio board, and a full table', () => {
  const page = gwPage();
  assert.match(page, /d\.dup/);
  assert.match(page, /radio\.ok/);
  assert.match(page, /radio\.full/);
});

test('the page switches mode with POST /mode and does not use the old /online route', () => {
  const page = gwPage();
  assert.match(page, /post\('\/mode'/);
  assert.ok(!page.includes("'/online'"));
});

// ---- 3-output receiver (ESP32-S3) ----
test('the Total cabinet splits into one row per output on the 3-output board', () => {
  const text = read('Esp32/RX_panel/cabinet.h');
  const total = cabinets().find((r) => r.id === 'TOTAL');
  const split = Number(/#define CAB_SPLIT (\d+)/.exec(text)[1]);
  assert.equal(split, 3);
  assert.equal(total.py % split, 0);
  assert.equal(text.match(/#define CAB_SPLIT/g).length, 1, 'only TOTAL is split');
  assert.match(text, /#define CAB_FIRST_LINK\s+2/);
});

const pinRows = (path, name) => [...new RegExp(`${name}\\[NCH\\] = \\{([\\s\\S]*?)\\n\\};`).exec(read(path))[1]
  .matchAll(/\{([\d,\s]+)\}/g)].map((m) => m[1].split(',').map(Number));

test('the 3-output receiver uses the same pins as the bench sketch, all safe', () => {
  const pins = pinRows('Esp32/RX_panel/driver_s3.h', 'PINS');
  assert.equal(pins.length, 3);
  assert.deepEqual(pins, pinRows('Esp32/ESP32 S3 3 channel/P10_3ch/config.h', 'OUT_PINS'));
  const all = pins.flat();
  assert.equal(new Set(all).size, 18);
  // boot, USB, flash, PSRAM and UART0 pins; and only GPIO0..31 can be used by the scan
  for (const p of all) assert.ok(p < 32 && ![0, 3, 19, 20, 26, 27, 28, 29, 30, 31].includes(p), `GPIO${p}`);
});

test('the page and proto.h agree on joined channels, output maps and tests', () => {
  const page = gwPage(), proto = read(PROTO);
  const maps = [...proto.match(/OUT_MAPS\[6\]\[MAX_CH\] = \{([\s\S]*?)\};/)[1].matchAll(/\{([^}]*)\}/g)]
    .map((m) => m[1].split(',').map(Number));
  assert.deepEqual(JSON.parse(page.match(/var MAPS=(\[.*?\]);/)[1]), maps);
  assert.deepEqual(maps[1], [1, 0, 2], 'flip = 1 must keep meaning "A and B swapped"');
  assert.equal(new Set(maps.map(String)).size, 6);

  // linkSurf() turned into JavaScript, against the page's groups
  const body = proto.match(/linkSurf\(int link, int c\) \{[^\n]*\n([\s\S]*?)\n\}/)[1];
  const linkSurf = new Function('link', 'c', body);
  const groups = JSON.parse(page.match(/var LG=(\[.*?\]);/)[1]);
  for (let link = 0; link < 16; link++) {
    for (let c = 0; c < 3; c++) {
      const g = groups[link >> 2];
      const want = (link & 3) && g.includes(c) ? g[0] : c;
      assert.equal(linkSurf(link, c), want, `link ${link} channel ${c}`);
    }
  }
  assert.equal([...page.match(/id="tp">([\s\S]*?)<\/div>/)[1].matchAll(/data-v=/g)].length, defines(proto).TEST_MAX + 1);
});

test('the page only offers channel C and the 3-output controls when a cabinet has them', () => {
  const page = gwPage();
  assert.match(page, /id="chC" style="display:none"/);
  assert.match(page, /if\(CH>=nch\(d\)\)CH=0/);
});

test('bold travels in bit 7 of the font byte through all three sketches', () => {
  const file = (name) => readFileSync(new URL(`../Esp32/${name}`, import.meta.url), 'utf8');
  assert.match(file('shared/proto.h'), /#define FONT_BOLD 0x80/);
  const rx = file('RX_panel/RX_panel.ino'), radio = file('Radio/cabinets.h'), page = file('Gateway/web_gw.h');
  assert.match(rx, /m\.font = fontByte\(s\)/);
  assert.match(rx, /setFontByte\(s, m\.font\)/);
  assert.equal((rx.match(/m\.font == fontByte\(s\)/g) || []).length, 2);
  assert.match(radio, /!strcmp\(k, "bold"\)/);
  assert.match(radio, /x\["bold"\]/);
  assert.match(page, /bld:'bold='/);
  assert.match(page, /ss\.bold/);
});

// ---- power, heat and sure delivery (docs/superpowers/plans/2026-12-26-power-and-delivery.md) ----
const sketch = (name) => read(`Esp32/${name}`).replace(/\r\n/g, "\n");

test("every state sent waits for the cabinet's own answer, and gives up on a cabinet that is off", () => {
  const radio = sketch('Radio/Radio.ino');
  assert.match(radio, /static void sendState\(int i, uint8_t channels\)/);
  assert.match(radio, /if \(sameState\(i, m\)\) waitAck\[i\] &= ~bit;/, 'an answer counts only when it reports what was sent');
  const same = radio.slice(radio.indexOf('static bool sameState'), radio.indexOf('static void onSent'));
  for (const part of ['m.serp', 'm.right', 'm.below', 'm.rev', 'm.custom', 'm.ord', 'm.flip', 'm.font', 'oldFont[i] & bit'])
    assert.ok(same.includes(part), `an answer must also prove ${part}`);
  assert.match(radio, /if \(!on \|\| tries\[i\] >= MAX_TRIES\) waitAck\[i\] = 0;/);
  assert.doesNotMatch(radio + sketch('Radio/cabinets.h'), /nextRetry|retries/);
});

test('a repeated score is not written to flash', () => {
  const link = sketch('Radio/uartlink.h'), cabs = sketch('Radio/cabinets.h');
  const cmdScore = link.slice(link.indexOf('static void cmdScore'), link.indexOf('static void cmdSet'));
  assert.match(cmdScore, /if \(differs\) markDirty\(\);/);
  assert.equal((cmdScore.match(/markDirty/g) || []).length, 1);
  assert.match(cabs, /offsetof\(Cab, rxUptime\)/, 'the uptime must not make every save a new one');
  assert.match(cabs, /showsScore\(k, c\)/, 'a copy of the score is not stored with the cabinet');
  assert.match(cabs, /SAVE_MAX_MS/);
});

test('a scrolling message is painted once, then copied', () => {
  const rx = sketch('RX_panel/RX_panel.ino');
  const frame = rx.slice(rx.indexOf('static void drawScrollFrame'), rx.indexOf('static void stepScroll'));
  assert.match(frame, /if \(s\.strip\)/);
  assert.match(frame, /sText\(/, 'without memory for the strip it must still draw');
  assert.match(rx, /#define STRIP_MAX\s+24576/);
  assert.match(frame, /if \(s\.stripOld\) stripBuild\(s\);/);
  assert.match(rx, /s\.sz = sizeFor\(s\.msg, s\.msgPx, f\);\s*s\.stripOld = true;/, 'every new message or size must repaint it');
});

test('the boards sleep between jobs and run at 160 MHz, except the S3 receiver', () => {
  const rx = sketch('RX_panel/RX_panel.ino'), radio = sketch('Radio/Radio.ino'), gw = sketch('Gateway/Gateway.ino');
  for (const ino of [radio, gw]) assert.match(ino, /void setup\(\) \{\n  setCpuFrequencyMhz\(160\);/);
  assert.match(rx, /void setup\(\) \{\n#if NCH == 2\n  setCpuFrequencyMhz\(160\);/, 'the S3 makes the panel clock with its CPU');
  assert.match(rx, /xQueueReceive\(rxQueue, &it, pdMS_TO_TICKS\(idleMs\(\)\)\)/);
  assert.match(radio, /xQueueReceive\(rxQueue, &it, pdMS_TO_TICKS\(2\)\)/);
  assert.match(gw, /server\.enableDelay\(false\)/);
  assert.match(gw, /\n  delay\(1\);/);
  for (const ino of [rx, radio]) assert.match(ino, /WiFi\.setSleep\(false\);/, 'ESP-NOW must be listening all the time');
});

test('the match lookup never holds up the score, and a score lost on the wire is sent again', () => {
  const match = sketch('Gateway/match.h'), link = sketch('Gateway/link.h'), page = sketch('Gateway/web_gw.h');
  assert.match(match, /xTaskCreatePinnedToCore\(lookTask/);
  const loop = match.slice(match.indexOf('static void matchLoop'));
  assert.doesNotMatch(loop, /findMatch\(/, 'the slow part belongs in lookTask');
  assert.match(link, /scoreCheck\(doc\["seq"\]/);
  assert.match(match, /static void scoreCheck\(uint64_t radioSeq\)/);
  assert.match(link, /j\.reserve\(/);
  assert.match(page, /if\(!document\.hidden\)poll\(\)/);
});
