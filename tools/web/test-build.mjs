// Runs the website's build outside a browser: the page's own modules, with Node's worker_threads for Web Workers.
//   node tools/web/test-build.mjs <folder with the game> <work/site-dist> [workers]
// Prints the results' sha256, to compare with the builder's, and leaves them in <work/site-dist>-result.
import { createReadStream } from 'node:fs';
import { mkdir, open, readdir, readFile, stat, writeFile } from 'node:fs/promises';
import { Readable } from 'node:stream';
import { Worker } from 'node:worker_threads';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const [folder, distArg, count = '4'] = process.argv.slice(2), dist = resolve(distArg);
const load = (name) => import(pathToFileURL(join(dist, name)).href);
const { findGame, loadTools, buildAll, sha256, KNOWN } = await load('build.mjs');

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
const shaderToolWorker = (file) => async () => {
  const w = new Worker(join(dist, 'shaders/test', file));
  await new Promise((ok, no) => { w.once('message', ok); w.once('error', no); });
  return { post: (m, t) => w.postMessage(m, t), onMessage: (f) => w.on('message', f), terminate: () => w.terminate() };
};
const makeShaderWorker = shaderToolWorker('glsl_worker_node.mjs'), makeUamWorker = shaderToolWorker('uam_worker_node.mjs');
const shaderTools = { ...await load('shaders/lib/build.js'), ...await load('shaders/lib/pool.js'), ...await load('shaders/lib/variants.js'),
  variants: await readFile(join(dist, 'shaders/release/variants.txt'), 'utf8'),
  createTranslator: (await load('shaders/wasm/renut_hlsl.mjs')).default,
  common: new Uint8Array(await readFile(join(dist, 'shaders/release/shader_common.h'))) };
let last = '';
const result = await buildAll(game, tools, {
  workers: Number(count), makeWorker, makeShaderWorker, makeUamWorker, shaderTools,
  onStep: (step, done, total) => {
    const line = `${step} ${done}/${total}`;
    if (!['compile', 'shaders', 'find shaders', 'shader cache'].includes(step) || done % 50 === 0 || done === total) if (line !== last) console.log(`${line}, ${secs()}`);
    last = line;
  },
  log: () => {},
});
await mkdir(`${dist}-result`, { recursive: true });
await writeFile(`${dist}-result/naughty-bear.nro`, result.nro);
await writeFile(`${dist}-result/deko3d_glsl.bin`, result.shaders);
await writeFile(`${dist}-result/deko3d_shaders.bin`, result.cache);
console.log(`deko3d_shaders.bin sha256 ${await sha256(result.cache)}, ${result.cache.length} bytes`);
console.log(`deko3d_glsl.bin sha256 ${await sha256(result.shaders)}`);
console.log(`naughty-bear.nro sha256 ${result.sha256}, ${result.nro.length} bytes, ${secs()}`);
process.exit(0);
