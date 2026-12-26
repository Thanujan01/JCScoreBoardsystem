// What the receiver's text painter actually draws, measured. The painter is
// reproduced in scripts/font-sim.mjs on the real glyph tables.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { fonts as slots, boldFonts, bold, meta, sizeFor, renderGlyph, glyphGeom, inkHeight, litRuns, centreX } from '../scripts/font-sim.mjs';

const CAPS_AND_DIGITS = 'ABCDEFGHIKLMNOPRSTUVWXYZ0123456789';
// messages as a scoreboard sends them: caps, digits, names, a bracketed score
const MESSAGES = [CAPS_AND_DIGITS, '0123456789', 'Total 123 R. Kumar (45)', 'gypqj Hello 0'];

const fonts = slots.filter(Boolean);
const numbers = slots.map((f, i) => (f ? i : -1)).filter((i) => i >= 0);
const allFaces = [...fonts, ...boldFonts.filter(Boolean).map((f) => ({ ...f, name: `${f.name} bold` }))];

test('capitals and digits are the same height as each other at every size', () => {
  for (const f of allFaces) {
    for (const msg of MESSAGES) {
      for (let px = 5; px <= 40; px++) {
        const z = sizeFor(f, msg, px);
        const heights = new Map();
        for (const c of CAPS_AND_DIGITS) {
          if (!msg.includes(c)) continue;
          const h = inkHeight(renderGlyph(f, c, z));
          heights.set(h, [...(heights.get(h) || []), c]);
        }
        assert.equal(heights.size, 1,
          `${f.name}, "${msg}", ${px} px: heights differ ${JSON.stringify([...heights])}`);
      }
    }
  }
});

test('a text of digits and capitals fills exactly the height asked for', () => {
  for (const f of allFaces) {
    for (let px = 8; px <= 32; px++) {
      const z = sizeFor(f, CAPS_AND_DIGITS, px);
      for (const c of '08HE1') assert.equal(inkHeight(renderGlyph(f, c, z)), px, `${f.name} ${px} px "${c}"`);
    }
  }
});

test('Tahoma: the same stem is never more than one LED wider in one letter than in another', () => {
  const f = fonts.find((x) => x.name === 'Tahoma 32');
  for (let px = 10; px <= 40; px++) {
    const z = sizeFor(f, CAPS_AND_DIGITS, px);
    const widths = [];
    const rowOf = (c) => {
      const g = renderGlyph(f, c, z);
      const first = g.findIndex((r) => r.some(Boolean));
      return g[first + Math.round((inkHeight(g) - 1) * 0.28)];
    };
    for (const c of 'BDEFHKLPRU') widths.push(litRuns(rowOf(c))[0]);
    for (const c of 'HU') { const r = litRuns(rowOf(c)); widths.push(r[r.length - 1]); }
    assert.ok(Math.max(...widths) - Math.min(...widths) <= 1, `${px} px: stems ${widths}`);
  }
});

test('ink stays inside its advance, so letters never overlap their neighbour', () => {
  for (const f of fonts) {
    for (let px = 5; px <= 40; px++) {
      const z = sizeFor(f, '0123456789', px);
      for (const c of '0123456789ABCDEWMQ') {
        const g = glyphGeom(f, c, z);
        if (g.inkSrc) assert.ok(g.Lo + g.inkOut <= g.adv, `${f.name} ${px} px "${c}"`);
      }
    }
  }
});

test('the fonts keep their numbers: removed ones leave a gap, new ones only ever go at the end', () => {
  assert.deepEqual(slots.map((f) => f && f.name), [null, null, 'Tahoma 32', 'Times Serif',
    'Times New Roman', 'Arial', null, 'Bell MT', 'Calisto MT']);
  const src = fs.readFileSync(new URL('../Esp32/shared/fonts.h', import.meta.url), 'utf8');
  const metaRows = src.match(/GFONT_META\[\] = \{([\s\S]*?)\n\};/)[1].match(/\{ "[^"]*"/g).map((r) => r.slice(3, -1));
  assert.deepEqual(metaRows, slots.map((f) => (f ? f.name : '')), 'the gaps must be at the same numbers in every list');
  assert.equal(slots[+src.match(/#define FONT_DEFAULT (\d+)/)[1]].name, 'Arial');
  assert.deepEqual(meta, fonts.map((f) => ({ name: f.name, height: f.height })), 'GFONT_META and GFONTS differ');
  assert.equal(boldFonts.length, slots.length);
  boldFonts.forEach((b, i) => assert.equal(b?.name, slots[i]?.name));
});

const picture = (f, c, z) => renderGlyph(f, c, z).map((r) => r.join('')).join('\n');
const ink = (f, text, z) => [...text].reduce((n, c) => n + picture(f, c, z).split('1').length - 1, 0);

test('bold is clearly bolder than normal in every font, at the same height', () => {
  for (const i of numbers) {
    for (let px = 7; px <= 46; px++) {
      const { face, sm } = bold(i, px);
      const zn = sizeFor(slots[i], '0123456789', px), zb = sizeFor(face, '0123456789', px, sm);
      const ratio = ink(face, '0123456789', zb) / ink(slots[i], '0123456789', zn);
      assert.ok(ratio > 1.08, `${slots[i].name} ${px} px: bold has ${ratio.toFixed(2)} x the LEDs`);
      assert.equal(inkHeight(renderGlyph(face, '8', zb)), inkHeight(renderGlyph(slots[i], '8', zn)), `${slots[i].name} ${px} px`);
    }
  }
});

test('no two digits look the same, and none loses its middle, in any font from 10 px up', () => {
  for (const i of numbers) {
    for (const b of [false, true]) {
      for (let px = 10; px <= 46; px++) {
        const { face, sm } = b ? bold(i, px) : { face: slots[i], sm: 0 };
        const z = sizeFor(face, '0123456789', px, sm);
        assert.equal(new Set([...'0123456789'].map((c) => picture(face, c, z))).size, 10, `${face.name} ${px} px`);
        if (!face.hair) continue;
        for (const c of '0123456789') {
          const empty = renderGlyph(face, c, z).filter((r) => !r.some(Boolean)).length;
          assert.equal(empty, 0, `${face.name} ${px} px "${c}" has ${empty} dark rows inside it`);
        }
      }
    }
  }
});

test('the bar of a 4 and of an e survives at one-panel height', () => {
  for (const f of allFaces.filter((x) => x.hair)) {
    const z = sizeFor(f, 'Perera 104 (45)', 14);
    for (const c of '4e') {
      const rows = renderGlyph(f, c, z).filter((r) => r.some(Boolean));
      const wide = Math.max(...rows.slice(1, -1).map((r) => Math.max(0, ...litRuns(r))));
      const width = Math.max(...rows.map((r) => r.lastIndexOf(1))) - Math.min(...rows.map((r) => r.indexOf(1))) + 1;
      assert.ok(wide >= width - 2, `${f.name} "${c}": longest bar ${wide} of ${width}`);
    }
  }
});

test('the lit pixels of a message are centred on the display, within one LED', () => {
  for (const f of fonts) {
    for (const msg of ['1', '10', '0(0)', '>R. Kumar', '12/3', 'Wickets 7', ' 5 ']) {
      for (const W of [32, 64, 96, 256]) {
        const z = sizeFor(f, msg, Math.min(30, 16));
        const at = centreX(f, msg, z, W);
        if (!at) continue;
        let x = at.x, minX = 1e9, maxX = -1;
        for (const c of msg) {
          const g = renderGlyph(f, c, z), adv = glyphGeom(f, c, z).adv;
          for (const row of g) row.forEach((v, i) => { if (v) { minX = Math.min(minX, x + i); maxX = Math.max(maxX, x + i); } });
          x += adv + at.gp;
        }
        if (maxX - minX + 1 > W) continue;                   // wider than the display: it scrolls
        const left = minX, right = W - 1 - maxX;
        assert.ok(Math.abs(left - right) <= 1, `${f.name} "${msg}" W${W}: gaps ${left} / ${right}`);
      }
    }
  }
});

test('the receiver sketch paints with the same pieces the simulator tests', () => {
  const ino = fs.readFileSync(new URL('../Esp32/RX_panel/RX_panel.ino', import.meta.url), 'utf8');
  for (const piece of ['glyphGeom', 'srcEff', 'snapTop', 'snapBot', 'cutsFor', 'topLine', 'botLine', 'rnd2(g.inkSrc * z.px, z.h)',
                       'cov * 2 >= need || (cov > 0 && tip) || edge * 2 >= q.inkSrc', 'cov * 200 / need', '#define HAIR_ROWS 64', '#define HAIR_COLS 80',
                       '#define HAIR_MIN  40', 'k <= z.sm && k < room[oy]', 's.msgPx < 24 ? 1 : (s.msgPx + 8) / 16', 'z.os = ((hb - ht + 1) + 8) >> 4'])
    assert.ok(ino.includes(piece), `RX_panel.ino no longer contains: ${piece}`);
});

test('the score is not written to flash, and a score alone never schedules a save', () => {
  const ino = fs.readFileSync(new URL('../Esp32/RX_panel/RX_panel.ino', import.meta.url), 'utf8');
  assert.doesNotMatch(ino, /putString\(/);
  assert.match(ino, /if \(settingsChanged\) saveDue/);
  assert.doesNotMatch(ino, /\n\s*saveDue = millis\(\) \+ 30000;/);
});

test('the row scan is woken by a hardware timer and runs on core 1, not in esp_timer', () => {
  const ino = fs.readFileSync(new URL('../Esp32/RX_panel/driver_esp32.h', import.meta.url), 'utf8');
  assert.match(ino, /timerBegin\(2 \+ i, 80, true\)/);
  assert.match(ino, /xTaskCreatePinnedToCore\(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1\)/);
  assert.match(ino, /static void IRAM_ATTR tickIsr\(/);
  assert.doesNotMatch(ino, /esp_timer_start_periodic/);
});

test('the 3-output scan is also timer driven on core 1, and dimming never uses esp_timer', () => {
  const read = (name) => fs.readFileSync(new URL(`../Esp32/RX_panel/${name}`, import.meta.url), 'utf8');
  const s3 = read('driver_s3.h');
  assert.match(s3, /xTaskCreatePinnedToCore\(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1\)/);
  const scan = s3.slice(s3.indexOf('static void IRAM_ATTR scanWork'), s3.indexOf('static void IRAM_ATTR scanTask'));
  assert.ok(scan.length > 500, 'scan routine not found');
  assert.doesNotMatch(scan, /Serial\.|alloc|delay\(|digitalWrite|PINS|OUT_MAPS/, 'the scan must stay in RAM and never block');
  for (const name of ['driver_s3.h', 'driver_esp32.h']) assert.doesNotMatch(read(name), /esp_timer_(create|start)/, name);
});

test('all letters of a word stand on one line, and small letters, tall letters and tails line up', () => {
  // letters that must share their first lit row, or their last
  const TOPS = ['acemnorsuvwxz', 'bdfhkl', 'gpqy', 'ABCDEFGHIKLMNOPRSTUVWXYZ0123456789'];
  const BOTTOMS = ['ABCDEFGHIKLMNOPRSTUVWXYZabcdefhiklmnorstuvwxz0123456789', 'gpqy'];
  numbers.forEach((i) => {
    const font = slots[i];
    for (const isBold of [false, true]) {
      for (const msg of ['Thanujan', 'Priya (45)', 'jqgpy XYZ', 'sun']) {
        for (let px = 7; px <= 46; px++) {
          const { face, sm } = isBold ? bold(i, px) : { face: font, sm: 0 };
          const z = sizeFor(face, msg, px, sm);
          const edge = (c, last) => {
            const rows = renderGlyph(face, c, z).map((r, y) => (r.includes(1) ? y : -1)).filter((y) => y >= 0);
            return last ? rows[rows.length - 1] : rows[0];
          };
          for (const [sets, last] of [[TOPS, false], [BOTTOMS, true]]) {
            for (const set of sets) {
              // a tail deeper than the message's own letters is cut off, so only what the message can hold
              const letters = [...set].filter((c) => !'gjpqy'.includes(c) || /[gjpqy]/.test(msg));
              const at = new Map(letters.map((c) => [c, edge(c, last)]));
              assert.equal(new Set(at.values()).size <= 1, true,
                `${font.name}${isBold ? ' bold' : ''} ${px} px "${msg}" ${last ? 'bottoms' : 'tops'}: ${JSON.stringify([...at])}`);
            }
          }
        }
      }
    }
  });
});
