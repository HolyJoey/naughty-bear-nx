// The game's shaders for the port, as deko3d_glsl.bin next to the NRO:
//   node shaders.mjs <kit's shader tools> <our lib folder> <image of default.xex> <game folder> <result> <cache> [threads]
// 1. finds them in the game's program and in its .lu packages, 2. translates them as the port's own build does,
// 3. adds the menus' shaders, which the game only makes while it runs (menu_shaders.js). 4. compiles them
// for the Switch into deko3d_shaders.bin, next to it. Everything stays on this computer.
import fs from 'node:fs';
import path from 'node:path';
import { Worker } from 'node:worker_threads';
import { pathToFileURL } from 'node:url';

const [tools, lib, image, game, result, cacheFile, threads = '4'] = process.argv.slice(2);
const load = (folder, file) => import(pathToFileURL(path.join(path.resolve(folder), file)).href);
const [{ unpackLu }, { ShaderSet }, { menuShaders }, { makeShaderCache }] = await Promise.all(['lu.js', 'shaders.js', 'menu_shaders.js', 'shader_cache.js'].map((f) => load(lib, f)));
const modules = await Promise.all(['lib/build.js', 'lib/pool.js', 'lib/variants.js'].map((f) => load(tools, f)));
const { makeGlsl, packageShaders, glslMaker, workerPool } = Object.assign({}, ...modules);

const set = new ShaderSet();
await set.add(new Uint8Array(fs.readFileSync(image)));
const folder = path.join(game, fs.readdirSync(game).find((n) => n.toLowerCase() === 'lu') ?? 'lu');
for (const name of fs.readdirSync(folder).filter((n) => n.toLowerCase().endsWith('.lu')).sort()) {
  const data = unpackLu(new Uint8Array(fs.readFileSync(path.join(folder, name))));
  if (data) await set.add(data);
}
console.log(`${set.size} shaders in the game`);

const startWorkers = (file) => Promise.all(Array.from({ length: Number(threads) }, async () => {
  const w = new Worker(path.join(path.resolve(tools), 'test', file));
  await new Promise((resolve, reject) => { w.once('message', resolve); w.once('error', reject); });
  return { post: (m, t) => w.postMessage(m, t), onMessage: (f) => w.on('message', f), w };
}));
const workers = await startWorkers('glsl_worker_node.mjs');
const translator = await (await load(tools, 'wasm/renut_hlsl.mjs')).default({ print: () => {}, printErr: () => {} });
const glsl = glslMaker(workerPool(workers)), seen = [], errors = [];
let done = 0;
const { shaders } = await makeGlsl(set.all().map((s) => s.bytes), translator,
  (name, hlsl) => { if (!seen.some((s) => s.name[0] === name[0])) seen.push({ name, hlsl }); return glsl(name, hlsl); },
  fs.readFileSync(path.join(tools, 'release/shader_common.h')), null,
  () => { if (++done % 10 === 0) process.stdout.write(`\r  ${done}/${set.size}`); }, (e) => errors.push(e));
process.stdout.write('\r');
for (const { name, hlsl, numbers } of menuShaders(seen)) {
  try { shaders.push({ name, glsl: await glsl(name, hlsl), numbers }); } catch (e) { errors.push(`${name}: ${e.message}`); }
}
if (errors.length) {
  console.error(`${errors.length} shaders failed:\n${errors.slice(0, 5).join('\n')}`);
  process.exit(1);
}
shaders.sort((a, b) => (a.name < b.name ? -1 : 1));
fs.writeFileSync(result, packageShaders(shaders));
console.log(`${shaders.length} shaders translated`);
await Promise.all(workers.map(({ w }) => w.terminate()));
const variants = fs.readFileSync(path.join(tools, 'release/variants.txt'), 'utf8');
const { cache, compiled } = await makeShaderCache(shaders, Object.assign({ variants }, ...modules), await startWorkers('uam_worker_node.mjs'),
  (n, total) => { if (n % 50 === 0) process.stdout.write(`\r  ${n}/${total}`); });
process.stdout.write('\r');
fs.writeFileSync(cacheFile, cache);
console.log(`${compiled} forms of them compiled for the Switch`);
process.exit(0);
