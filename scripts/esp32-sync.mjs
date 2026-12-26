// node scripts/esp32-sync.mjs           copy the shared files into every sketch
// node scripts/esp32-sync.mjs --check   fail if any copy differs (used by npm test)
import { copyFileSync, existsSync, mkdirSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';

const root = join(import.meta.dirname, '..', 'Esp32');
const SHARED = [
  ['shared/proto.h', ['RX_panel', 'Radio', 'Gateway']],
  ['shared/fonts.h', ['RX_panel', 'Radio', 'Gateway']],
  ['shared/fonts_win.h', ['RX_panel']],
];
const check = process.argv.includes('--check');
let bad = 0;

for (const [file, sketches] of SHARED) {
  const source = readFileSync(join(root, file));
  const name = file.split('/').pop();
  for (const sketch of sketches) {
    const target = join(root, sketch, name);
    const same = existsSync(target) && readFileSync(target).equals(source);
    if (check) {
      if (!same) { bad++; console.error(`DIFFERS ${sketch}/${name}`); }
    } else if (!same) {
      mkdirSync(dirname(target), { recursive: true });
      copyFileSync(join(root, file), target);
      console.log(`copied  ${sketch}/${name}`);
    }
  }
}
process.exit(bad ? 1 : 0);
