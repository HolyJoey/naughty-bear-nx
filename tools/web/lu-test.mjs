// Checks site/lib/lu.js: node tools/web/lu-test.mjs <the game's lu folder> [folder with the same files unpacked, as <name>.bin]
import fs from 'node:fs';
import path from 'node:path';
import { unpackLu } from '../../site/lib/lu.js';

const [folder, reference] = process.argv.slice(2);
let packages = 0, others = 0, bytes = 0, wrong = 0;
const start = performance.now();
for (const name of fs.readdirSync(folder).filter((n) => n.endsWith('.lu'))) {
  try {
    const out = unpackLu(new Uint8Array(fs.readFileSync(path.join(folder, name))));
    if (!out) { others++; continue; }
    packages++;
    bytes += out.length;
    if (reference && Buffer.compare(out, fs.readFileSync(path.join(reference, `${name}.bin`)))) { wrong++; console.log(`${name}: differs`); }
  } catch (e) { wrong++; console.log(`${name}: ${e.message}`); }
}
console.log(`${packages} packages, ${(bytes / 2 ** 20).toFixed(0)} MB unpacked, ${others} other files, ${wrong} wrong, ${((performance.now() - start) / 1000).toFixed(1)} s`);
process.exit(wrong ? 1 : 0);
