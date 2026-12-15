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

test('the radio packet is 243 bytes', () => {
  assert.equal(structSize(read(PROTO), 'Msg'), 243);
});

test('the radio packet stays inside the 250 byte ESP-NOW limit', () => {
  assert.ok(structSize(read(PROTO), 'Msg') <= 250);
});

test('the shared protocol file is copied unchanged into every sketch', () => {
  const run = spawnSync(process.execPath, ['scripts/esp32-sync.mjs', '--check'], { encoding: 'utf8' });
  assert.equal(run.status, 0, run.stdout + run.stderr);
});

test('the 19 field names match the web app, in order', () => {
  const names = [...read(PROTO).matchAll(/FIELD_NAMES\[[^\]]*\]\s*=\s*\{([\s\S]*?)\};/g)]
    .flatMap((m) => [...m[1].matchAll(/"([^"]*)"/g)].map((s) => s[1]));
  assert.deepEqual(names, FIELDS);
  assert.equal(defines(read(PROTO)).FIELD_COUNT, 19);
  assert.equal(hardwareFields(fresh()).length, 19);
});
