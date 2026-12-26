// node "Esp32/ESP32 S3 3 channel/check.mjs"
// Self-check for the 3-channel sketch. It cannot compile for the ESP32 (that needs the
// Arduino toolchain); it checks what a PC can: the pin map, matching braces, the page's
// JavaScript, that every button on the page has a handler in the firmware, and the
// shift-register logic for chains of different length.
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const dir = path.join(path.dirname(fileURLToPath(import.meta.url)), 'P10_3ch');
const read = (f) => fs.readFileSync(path.join(dir, f), 'utf8');
let failed = 0;
const ok = (cond, msg) => { console.log(`${cond ? 'ok  ' : 'FAIL'} ${msg}`); if (!cond) failed++; };

/* ---- 1. the pin map ---- */
const cfg = read('config.h');
const table = cfg.match(/OUT_PINS\[NCH\] = \{([\s\S]*?)\n\};/)[1];
const outs = [...table.matchAll(/\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\s*\}/g)].map((m) => m.slice(1).map(Number));
const pins = outs.flat();
ok(outs.length === 3 && outs.every((o) => o.length === 6), 'three outputs of six pins');
ok(new Set(pins).size === pins.length, 'no pin is used twice');
ok(pins.every((p) => p < 32), 'every pin is below GPIO32 (the fast set/clear registers)');
const forbidden = [0, 3, 19, 20, 26, 27, 28, 29, 30, 31, 32, 35, 36, 37, 43, 44, 45, 46];
ok(pins.every((p) => !forbidden.includes(p)), 'no boot, USB, flash, PSRAM or UART0 pin is used');

/* ---- 2. braces and brackets ---- */
function balanced(text) {
  const t = text
    .replace(/R"HTML\([\s\S]*?\)HTML"/g, '""')
    .replace(/\/\*[\s\S]*?\*\//g, '')
    .replace(/\/\/.*$/gm, '')
    .replace(/'(\\.|[^'\\])'/g, "''")
    .replace(/"(\\.|[^"\\])*"/g, '""');
  const stack = [];
  for (const ch of t) {
    if ('({['.includes(ch)) stack.push(ch);
    else if (')}]'.includes(ch)) {
      const want = { ')': '(', '}': '{', ']': '[' }[ch];
      if (stack.pop() !== want) return false;
    }
  }
  return stack.length === 0;
}
for (const f of ['P10_3ch.ino', 'config.h', 'driver.h', 'paint.h', 'scene.h', 'settings.h', 'web.h', 'web_page.h']) {
  ok(balanced(read(f)), `${f}: brackets balance`);
}

/* ---- 3. the page ---- */
const page = read('web_page.h');
const html = page.match(/R"HTML\(([\s\S]*)\)HTML"/)[1];
ok(!html.includes(')HTML"'), 'the page contains no closing raw-string delimiter');
const script = html.match(/<script>([\s\S]*)<\/script>/)[1];
let syntax = true;
try { new vm.Script(script); } catch (e) { syntax = false; console.log(e.message); }
ok(syntax, 'the page JavaScript parses');
ok(!/(src|href)\s*=\s*["']https?:/i.test(html) && !/url\(\s*["']?https?:/i.test(html), 'the page loads nothing from the internet');
const ids = new Set([...html.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1]));
const used = [...script.matchAll(/q\('([^']+)'\)/g)].map((m) => m[1]);
const dyn = ['sw_', 'map'];
const missing = used.filter((i) => !ids.has(i) && !dyn.some((d) => i.startsWith(d)));
ok(missing.length === 0, `every element the script looks up exists${missing.length ? ': ' + [...new Set(missing)] : ''}`);
ok(['sw_serp', 'sw_right', 'sw_below', 'sw_rev', 'map0', 'map1', 'map2'].every((i) => ids.has(i)), 'generated element ids exist');

/* ---- 4. the page and the firmware agree ---- */
const web = read('web.h');
const asked = new Set();
for (const m of script.matchAll(/(?:api|lazy)\(([^;]*?)\)/g)) {
  for (const k of m[1].matchAll(/[?&']([a-z]+)=/g)) asked.add(k[1]);
}
for (const m of script.matchAll(/(?:sp\(\)|cp\(\))\+'&([a-z]+)=/g)) asked.add(m[1]);
for (const k of ['layout', 'dir', 'test', 'clk', 'map', 'ball', 'bright', 'swap', 'ordreset', 'text', 'szpx', 'ydy', 'yoff', 'font', 'mode', 'speed', 'px', 'py', 'serp', 'right', 'below', 'rev']) asked.add(k);
const handled = [...asked].filter((k) => !new RegExp(`(intArg|hasArg)\\("${k}"`).test(web));
ok(handled.length === 0, `the firmware handles every setting the page sends${handled.length ? ': missing ' + handled : ''}`);
for (const route of ['/', '/state', '/fonts', '/set', '/save', '/defaults']) {
  ok(web.includes(`server.on("${route}"`), `route ${route} is registered`);
}
ok(/WiFi\.mode\(WIFI_AP\)/.test(web) && !/WiFi\.begin\(/.test(web), 'the board only makes its own network and never joins a router');

/* ---- 5. nothing in the scan touches flash or blocks ---- */
const driver = read('driver.h');
const scan = driver.slice(driver.indexOf('static void IRAM_ATTR scanWork'), driver.indexOf('static void IRAM_ATTR scanTask'));
ok(scan.length > 500, 'found the scan routine');
ok(!/Serial\.|malloc|calloc|delay\(|digitalWrite|String|OUT_PINS/.test(scan), 'the scan uses no Serial, heap, delay(), digitalWrite or flash table');
ok(/IRAM_ATTR scanTask/.test(driver) && /IRAM_ATTR tickIsr/.test(driver) && /IRAM_ATTR blankIsr/.test(driver), 'task and both interrupts are in IRAM');
ok(/xTaskCreatePinnedToCore\(scanTask, "scan", 4096, nullptr, 20, &scanTaskH, 1\)/.test(driver), 'the scan runs on core 1 at priority 20');
ok(/xTaskCreatePinnedToCore\(appTask[^;]*, 0\)/.test(read('P10_3ch.ino')), 'the page and drawing run on core 0');

/* ---- 6. chains of different length share one stream ---- */
// A copy of the shifting in scanWork(): the longest chain sets the length, a shorter chain
// is padded FIRST. A chain is a shift register of its own length; the bit clocked in first
// travels furthest. After the stream, each chain must hold exactly its own bytes.
function shift(chains) {
  const N = Math.max(...chains.map((c) => c.length));
  const reg = chains.map((c) => new Array(c.length * 8).fill(null));
  const off = chains.map((c) => N - c.length);
  for (let j = 0; j < N; j++) {
    const v = chains.map((c, i) => (j >= off[i] ? c[j - off[i]] : 0xff));
    for (let bit = 0; bit < 8; bit++) {
      chains.forEach((_, i) => {
        const b = (v[i] >> (7 - bit)) & 1;
        reg[i].pop();          // the bit at the far end falls off
        reg[i].unshift(b);     // the new bit enters at the near end
      });
    }
  }
  return reg;
}
const rnd = (n, s) => Array.from({ length: n }, (_, i) => (i * 73 + s * 31 + 7) & 0xff);
const chains = [rnd(64, 1), rnd(16, 2), rnd(40, 3)];      // 16, 4 and 10 panels
const reg = shift(chains);
chains.forEach((c, i) => {
  // After all clocks, the first bit sent sits furthest from the input: last index.
  const want = c.flatMap((b) => [...Array(8)].map((_, k) => (b >> (7 - k)) & 1)).reverse();
  ok(JSON.stringify(reg[i]) === JSON.stringify(want), `chain ${'ABC'[i]} (${c.length} bytes) holds exactly its own data`);
});

console.log(failed ? `\n${failed} check(s) failed` : '\nall checks passed');
process.exit(failed ? 1 : 0);
