// Checks site/lib/shaders.js: node tools/web/shaders-test.mjs <executable's image> <lu folder> <folder of the same shaders as .bin>
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { unpackLu } from '../../site/lib/lu.js';
import { ShaderSet } from '../../site/lib/shaders.js';

const [image, folder, reference] = process.argv.slice(2);
const start = performance.now(), set = new ShaderSet();
await set.add(new Uint8Array(fs.readFileSync(image)));
for (const name of fs.readdirSync(folder).filter((n) => n.endsWith('.lu')))
  await set.add(unpackLu(new Uint8Array(fs.readFileSync(path.join(folder, name)))));
const wanted = new Set(fs.readdirSync(reference).map((n) => crypto.createHash('sha256').update(fs.readFileSync(path.join(reference, n))).digest('hex')));
const got = new Set(set.all().map((s) => s.sha256));
const missing = [...wanted].filter((h) => !got.has(h)).length, extra = [...got].filter((h) => !wanted.has(h)).length;
console.log(`${got.size} shaders in ${((performance.now() - start) / 1000).toFixed(1)} s, ${missing} missing, ${extra} not in the reference`);
process.exit(missing || extra ? 1 : 0);
