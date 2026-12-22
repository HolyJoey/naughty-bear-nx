// The game's shaders for the port, as deko3d_glsl.bin next to the NRO:
//   node shaders.mjs <kit's shader tools> <our lib folder> <image of default.xex> <game folder> <result> [threads]
// 1. finds them in the game's program and in its .lu packages, 2. translates them as the port's own build does,
// 3. adds the menus' shaders, which the game only makes while it runs (menu_shaders.js). Everything stays on this computer.
import fs from 'node:fs';
import path from 'node:path';
import { Worker } from 'node:worker_threads';
import { pathToFileURL } from 'node:url';

const [tools, lib, image, game, result, threads = '4'] = process.argv.slice(2);
const load = (folder, file) => import(pathToFileURL(path.join(path.resolve(folder), file)).href);
const [{ unpackLu }, { ShaderSet }, { menuShaders }] = await Promise.all(['lu.js', 'shaders.js', 'menu_shaders.js'].map((f) => load(lib, f)));
const [{ makeGlsl, packageShaders }, { glslMaker, workerPool }] = await Promise.all(['lib/build.js', 'lib/pool.js'].map((f) => load(tools, f)));

const set = new ShaderSet();
await set.add(new Uint8Array(fs.readFileSync(image)));
const folder = path.join(game, fs.readdirSync(game).find((n) => n.toLowerCase() === 'lu') ?? 'lu');
for (const name of fs.readdirSync(folder).filter((n) => n.toLowerCase().endsWith('.lu')).sort()) {
  const data = unpackLu(new Uint8Array(fs.readFileSync(path.join(folder, name))));
  if (data) await set.add(data);
}
console.log(`${set.size} shaders in the game`);

const workers = await Promise.all(Array.from({ length: Number(threads) }, async () => {
  const w = new Worker(path.join(path.resolve(tools), 'test/glsl_worker_node.mjs'));
  await new Promise((resolve, reject) => { w.once('message', resolve); w.once('error', reject); });
  return { post: (m, t) => w.postMessage(m, t), onMessage: (f) => w.on('message', f), w };
}));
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
process.exit(0);
