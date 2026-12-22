// Checks a patch: node tools/web/patch-test.mjs <patch> <raw folder> <image> <optimised folder>
import fs from 'node:fs';
import path from 'node:path';
import { applyPatch } from '../../site/lib/patch.js';

const [patch, raw, image, wanted] = process.argv.slice(2), read = (f) => new Uint8Array(fs.readFileSync(f));
const files = fs.readdirSync(raw, { recursive: true }).map(String).filter((n) => /\.(cpp|h|inc)$/.test(n));
const input = new Map(files.map((n) => [n.split(path.sep).join('/'), read(path.join(raw, n))]));
const start = performance.now(), out = applyPatch(read(patch), input, read(image)), seconds = ((performance.now() - start) / 1000).toFixed(1);
let wrong = 0;
for (const [name, bytes] of out) if (Buffer.compare(bytes, fs.readFileSync(path.join(wanted, name)))) { wrong++; console.log(`${name} differs`); }
console.log(`${out.size} files in ${seconds} s, ${wrong} wrong`);
process.exit(wrong ? 1 : 0);
