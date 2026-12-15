// Runs the website's build outside a browser: the page's own modules, with Node's worker_threads for Web Workers.
//   node tools/web/test-build.mjs <folder with the game> <work/site-dist> [workers]
// Prints the NRO's sha256, to compare with the builder's.
import { createReadStream } from 'node:fs';
import { open, readdir, stat, writeFile } from 'node:fs/promises';
import { Readable } from 'node:stream';
import { Worker } from 'node:worker_threads';
import { join } from 'node:path';

const [folder, dist, count = '4'] = process.argv.slice(2);
const { findGame, loadTools, buildNro, sha256, KNOWN } = await import(join(dist, 'build.mjs'));

async function listFiles(root, prefix = '') {
  const out = [];
  for (const name of await readdir(join(root, prefix))) {
    const rel = prefix ? `${prefix}/${name}` : name;
    const s = await stat(join(root, rel));
    if (s.isDirectory()) out.push(...await listFiles(root, rel));
    else {
      const path = join(root, rel);
      out.push({ path: rel, size: s.size, read: async (o, l) => {
        const h = await open(path); const b = Buffer.alloc(l); await h.read(b, 0, l, o); await h.close();
        return new Uint8Array(b.buffer, b.byteOffset, l);
      } });
    }
  }
  return out;
}

const t0 = Date.now();
const secs = () => ((Date.now() - t0) / 1000).toFixed(0) + ' s';
const game = await findGame(await listFiles(folder));
const digest = await sha256(game.xex);
console.log(`game: ${game.kind}, ${game.entries.length} entries, default.xex ${KNOWN[digest] || 'UNKNOWN ' + digest}`);
const tools = await loadTools(async (name) => Readable.toWeb(createReadStream(join(dist, 'assets', name))));
console.log(`tools loaded, ${secs()}`);
const makeWorker = () => {
  const w = new Worker(new URL(join(dist, 'worker.mjs'), 'file://'));
  const o = { postMessage: (m, t) => w.postMessage(m, t), terminate: () => w.terminate() };
  w.on('message', (m) => o.onmessage?.({ data: m }));
  w.on('error', (e) => o.onerror?.(e));
  return o;
};
let last = '';
const result = await buildNro(game, tools, {
  workers: Number(count), makeWorker,
  onStep: (step, done, total) => {
    const line = `${step} ${done}/${total}`;
    if (step !== 'compile' || done % 25 === 0 || done === total) if (line !== last) console.log(`${line}, ${secs()}`);
    last = line;
  },
  log: () => {},
});
await writeFile('naughty-bear-web.nro', result.nro);
console.log(`naughty-bear.nro sha256 ${result.sha256}, ${result.nro.length} bytes, ${secs()}`);
process.exit(0);
