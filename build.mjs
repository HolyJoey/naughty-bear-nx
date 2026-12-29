// The builder in the page: the same program as tools/builder/build_pack.py makes, in Web Workers, with the files in
// memory. The game's code is optimised with the patch (lib/patch.js) and not by running the tools.
//
//   const game = await findGame(files)              // files: [{ path, size, read(offset, length) }] from a folder
//   const tools = await loadTools(getAsset, onProgress)
//   const result = await buildAll(game, tools, { workers, makeWorker, makeShaderWorker, onStep })
//     -> { nro, sha256, shaders: deko3d_glsl.bin, cache: deko3d_shaders.bin }

import { openGoD } from './god.mjs';
import { iconFromNxeart } from './icon.mjs';
import { makeNacp, elfToNro } from './nro.mjs';
import { unpackLu } from './lib/lu.js';
import { menuShaders } from './lib/menu_shaders.js';
import { makeShaderCache } from './lib/shader_cache.js';
import { ShaderSet } from './lib/shaders.js';

// The copies the port is made for: sha256 of default.xex
export const KNOWN = {
  '3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9': 'Naughty Bear: Gold Edition (Games on Demand, 464F07D8)',
};

export class BuildError extends Error {}

const hex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, '0')).join('');
export const sha256 = async (bytes) => hex(await crypto.subtle.digest('SHA-256', bytes));

async function readAll(entry, read) {
  const out = new Uint8Array(entry.size);
  let at = 0;
  for await (const chunk of read(entry)) { out.set(chunk, at); at += chunk.length; }
  return out;
}

/**
 * The game in the files of a chosen folder: a Games on Demand package (a header file and its .data folder), or
 * files already unpacked (Default.xex at the top), or a disc image (.iso). Returns { kind, entries, readFile, xex, nxeart }.
 */
export async function findGame(files) {
  const lower = (p) => p.toLowerCase();
  // Unpacked: the folder holding default.xex, the shallowest one
  const xexes = files.filter((f) => lower(f.path).split('/').at(-1) === 'default.xex')
    .sort((a, b) => a.path.split('/').length - b.path.split('/').length);
  // A package: a file next to a folder of the same name plus .data
  for (const f of files) {
    const dataPrefix = `${f.path}.data/`;
    const data = files.filter((g) => g.path.startsWith(dataPrefix) && /^Data\d{4}$/.test(g.path.slice(dataPrefix.length)))
      .sort((a, b) => (a.path < b.path ? -1 : 1));
    if (!data.length || f.size > 1 << 20) continue;
    const header = await f.read(0, f.size);
    const god = await openGoD(header, data);
    const find = (name) => god.entries.find((e) => !e.directory && lower(e.path) === name);
    const xexEntry = find('default.xex');
    if (!xexEntry) throw new BuildError('The package has no default.xex.');
    const nxeartEntry = find('nxeart');
    return {
      kind: 'god', titleId: god.titleId,
      entries: god.entries, readFile: god.readFile,
      xex: await readAll(xexEntry, god.readFile),
      nxeart: nxeartEntry ? await readAll(nxeartEntry, god.readFile) : null,
    };
  }
  if (xexes.length) {
    const top = xexes[0].path.slice(0, -'default.xex'.length);
    const inside = files.filter((f) => f.path.startsWith(top));
    const entries = inside.map((f) => ({ path: f.path.slice(top.length), size: f.size, directory: false, file: f }));
    const readFile = async function* (entry) {
      for (let at = 0; at < entry.size; at += 8 << 20) yield await entry.file.read(at, Math.min(8 << 20, entry.size - at));
    };
    const nx = entries.find((e) => lower(e.path) === 'nxeart');
    return {
      kind: 'folder', entries, readFile,
      xex: await xexes[0].read(0, xexes[0].size),
      nxeart: nx ? await nx.file.read(0, nx.size) : null,
    };
  }
  // A disc image
  for (const f of files.filter((g) => /\.iso$/i.test(g.path))) {
    const { listXiso } = await import('./shaders/lib/xiso.js');
    const listed = await listXiso(f.read, f.size);
    if (!listed) continue; // another kind of image
    const entries = listed.map((e) => ({ path: e.path, size: e.size, directory: false, offset: e.offset }));
    const readFile = async function* (entry) {
      for (let at = 0; at < entry.size; at += 8 << 20) yield await f.read(entry.offset + at, Math.min(8 << 20, entry.size - at));
    };
    const find = (name) => entries.find((e) => lower(e.path) === name);
    const xex = find('default.xex'), nx = find('nxeart');
    if (!xex) throw new BuildError(`${f.path.split('/').at(-1)} has no default.xex.`);
    return { kind: 'iso', entries, readFile, xex: await readAll(xex, readFile), nxeart: nx ? await readAll(nx, readFile) : null };
  }
  throw new BuildError('No game found in this folder: no Games on Demand package, no disc image and no default.xex.');
}

/** Unpacks a ustar archive: [[path, bytes]] */
export function untar(tar) {
  const out = [];
  const dec = new TextDecoder();
  const field = (o, n) => { const s = dec.decode(tar.subarray(o, o + n)); const z = s.indexOf('\0'); return z < 0 ? s : s.slice(0, z); };
  for (let at = 0; at + 512 <= tar.length;) {
    if (tar[at] === 0) break;
    const name = field(at, 100), prefix = field(at + 345, 155);
    const size = parseInt(field(at + 124, 12).trim() || '0', 8);
    const type = String.fromCharCode(tar[at + 156]);
    const path = prefix ? `${prefix}/${name}` : name;
    if (type === '0' || type === '\0') out.push([path, tar.subarray(at + 512, at + 512 + size)]);
    at += 512 + Math.ceil(size / 512) * 512;
  }
  return out;
}

async function gunzip(stream, onBytes) {
  const reader = stream.pipeThrough(new DecompressionStream('gzip')).getReader();
  const parts = [];
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    parts.push(value); total += value.length;
    onBytes?.(total);
  }
  const out = new Uint8Array(total);
  let at = 0;
  for (const p of parts) { out.set(p, at); at += p.length; }
  return out;
}

/**
 * Downloads and unpacks the tools. getAsset(name) gives a ReadableStream of the file (fetch(...).body in a page).
 * onProgress(fraction) as the bytes come in.
 */
export async function loadTools(getAsset, onProgress = () => {}) {
  const manifest = JSON.parse(new TextDecoder().decode(await gunzipless(await getAsset('manifest.json'))));
  const total = Object.values(manifest.files).reduce((n, f) => n + f.unpacked, 0);
  const done = {};
  const tick = (name) => (n) => { done[name] = n; onProgress(Object.values(done).reduce((a, b) => a + b, 0) / total); };
  const [kitTar, llvm, patch] = await Promise.all(['kit.tar.gz', 'llvm.wasm.gz', 'code.patch.gz']
    .map(async (name) => gunzip(await getAsset(name), tick(name))));
  return { info: manifest.kit, files: untar(kitTar), modules: { llvm: await WebAssembly.compile(llvm) }, patch };
}

async function gunzipless(stream) {
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

class Pool {
  constructor(count, makeWorker) {
    this.workers = Array.from({ length: count }, () => makeWorker());
    this.idle = [...this.workers];
    this.waiting = [];
    this.nextId = 1;
    this.pending = new Map();
    for (const w of this.workers) {
      w.onmessage = (e) => {
        const m = e.data;
        if (m.type === 'ready') { w.readyResolve?.(); return; }
        const p = this.pending.get(m.id);
        this.pending.delete(m.id);
        this.release(w);
        p.resolve(m);
      };
      w.onerror = (e) => { for (const p of this.pending.values()) p.reject(new BuildError(`A worker failed: ${e.message}`)); };
    }
  }
  send(w, msg) { return new Promise((resolve) => { w.readyResolve = resolve; w.postMessage(msg); }); }
  broadcast(msg) { return Promise.all(this.workers.map((w) => this.send(w, msg))); }
  release(w) { const next = this.waiting.shift(); if (next) next(w); else this.idle.push(w); }
  acquire() { return this.idle.length ? Promise.resolve(this.idle.pop()) : new Promise((r) => this.waiting.push(r)); }
  async run(job) {
    const w = await this.acquire();
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      w.postMessage({ type: 'run', ...job, id });
    });
  }
  close() { for (const w of this.workers) w.terminate(); }
}

/** The game's code: recompiled from default.xex, then as the port has it (in one worker). { files, image } */
async function makeCode(pool, tools, xex) {
  const project = {};
  for (const [p, b] of tools.files) if (/^kit\/source\/app\/([^/]+\.toml|config\/[^/]+)$/.test(p)) project[p.slice('kit/source/'.length)] = b;
  const r = await pool.run({ type: 'code', project, xex, patch: tools.patch });
  if (r.error) throw new BuildError(`The game's code could not be made:\n${r.error}`);
  return { files: new Map(r.outputs), image: r.image };
}

/** The game's code compiled and linked with the port: the program (ELF) */
async function makeProgram(pool, tools, files, onStep) {
  const { info } = tools, encoder = new TextEncoder();
  const fail = (what, r) => { throw new BuildError(`${what} failed:\n${r.log.slice(-40).join('\n')}`); };
  // As build_pack.py: one function of 71,038 calls takes Clang over ten minutes, so the table is read instead
  files.set('renut_register.cpp', encoder.encode(`#include "renut_init.h"
#include <rex/system/function_dispatcher.h>
void renut_RegisterFunctions(rex::runtime::IModuleRegistrar* registrar) {
  for (const PPCFuncMapping* f = PPCFuncMappings; f->host; ++f) registrar->SetFunction(uint32_t(f->guest), f->host);
}
`));
  const generated = '/project/app/generated', cpu = 'kit/source/app/src/cpu/';
  await pool.broadcast({ type: 'files', files: [...files].filter(([n]) => !n.endsWith('.cpp')).map(([n, b]) => [`${generated}/${n}`, b]) });
  const number = (n) => Number(/(\d+)\D*$/.exec(n)[1]);
  const code = [...files.keys()].filter((n) => /^renut_recomp\.\d+\.cpp$/.test(n)).sort((a, b) => number(a) - number(b));
  const hot = tools.files.map(([p]) => p).filter((p) => p.startsWith(cpu) && /banjo_hot_shard_\d+\.cpp$/.test(p)).sort((a, b) => number(a) - number(b));
  const sources = [...['renut_init.cpp', 'renut_register.cpp', ...code].map((n) => ['code', `${generated}/${n}`, files.get(n)]),
    ...[`${cpu}banjo_hot_guest.cpp`, ...hot].map((p) => ['hot', `/project/${p.slice('kit/source/'.length)}`, null])];
  const names = ['-ffile-prefix-map=/project/=', '-ffile-prefix-map=/kit/include/sdk/=sdk/', '-ffile-prefix-map=/kit/include/=', '-ffile-reproducible'];
  const flags = Object.fromEntries(Object.entries(info.flags).map(([kind, list]) =>
    [kind, [...list.map((f) => f.replaceAll('{kit}', '/kit').replaceAll('{game}', '/project')), ...names]]));
  let done = 0;
  onStep('compile', 0, sources.length);
  // the big ones first, so that no worker is left alone with one at the end
  const order = sources.map((s, i) => i).sort((a, b) => (sources[b][2]?.length ?? 0) - (sources[a][2]?.length ?? 0));
  const objects = new Array(sources.length);
  await Promise.all(order.map(async (i) => {
    const [kind, path, bytes] = sources[i], out = `/build/objects/${path.split('/').at(-1).replace(/\.cpp$/, '')}.o`;
    const r = await pool.run({ module: 'llvm', args: ['clang++', ...flags[kind], '-c', path, '-o', out], inputs: bytes ? [[path, bytes]] : [], outputs: [out] });
    if (r.code !== 0 || !r.outputs.length) fail(`Compiling ${path.split('/').at(-1)}`, r);
    if (bytes) files.delete(path.slice(generated.length + 1));
    objects[i] = r.outputs[0];
    onStep('compile', ++done, sources.length);
  }));

  onStep('link', 0, 1);
  const libraries = tools.files.filter(([p]) => p.startsWith('kit/lib/') || p === 'kit/switch.ld').map(([p, b]) => [`/${p}`, b]);
  const args = ['ld.lld', '-T', '/kit/switch.ld', '-o', '/build/naughty-bear.elf',
    ...info.link.flatMap((a) => (a === '{game}' ? objects.map(([p]) => p) : [a.replace('{lib}', '/kit/lib')]))];
  const linked = await pool.run({ module: 'llvm', args, inputs: [...objects, ...libraries], outputs: ['/build/naughty-bear.elf'] });
  if (linked.code !== 0 || !linked.outputs.length) fail('Linking', linked);
  onStep('link', 1, 1);
  return linked.outputs[0][1];
}

/** The game's shaders for the port: found in its files, translated, with the port's own for the menus */
async function makeShaders(game, image, { makeShaderWorker, makeUamWorker, shaderTools, workers, onStep }) {
  const set = new ShaderSet();
  await set.add(image);
  const packages = game.entries.filter((e) => !e.directory && /(^|\/)lu\/[^/]+\.lu$/i.test(e.path));
  for (const [i, entry] of packages.entries()) {
    const data = unpackLu(await readAll(entry, game.readFile));
    if (data) await set.add(data);
    onStep('find shaders', i + 1, packages.length);
    if (i % 8 === 0) await new Promise((r) => setTimeout(r));  // let the page draw
  }
  const { makeGlsl, packageShaders, glslMaker, workerPool, createTranslator, common } = shaderTools;
  let shaders;
  const made = await Promise.all(Array.from({ length: workers }, () => makeShaderWorker()));
  try {
    const glsl = glslMaker(workerPool(made)), seen = [], errors = [];
    const translator = await createTranslator({ print: () => {}, printErr: () => {} });
    let done = 0;
    ({ shaders } = await makeGlsl(set.all().map((s) => s.bytes), translator,
      (name, hlsl) => { if (!seen.some((s) => s.name[0] === name[0])) seen.push({ name, hlsl }); return glsl(name, hlsl); },
      common, null, () => onStep('shaders', ++done, set.size), (e) => errors.push(e)));
    for (const { name, hlsl, numbers } of menuShaders(seen)) {
      try { shaders.push({ name, glsl: await glsl(name, hlsl), numbers }); } catch (e) { errors.push(`${name}: ${e.message}`); }
    }
    if (errors.length) throw new BuildError(`${errors.length} shaders could not be translated:\n${errors.slice(0, 5).join('\n')}`);
    shaders.sort((a, b) => (a.name < b.name ? -1 : 1));
  } finally {
    made.forEach((w) => w.terminate?.());
  }
  const compilers = await Promise.all(Array.from({ length: workers }, () => makeUamWorker()));
  try {
    const { cache } = await makeShaderCache(shaders, shaderTools, compilers, (done, total) => onStep('shader cache', done, total));
    return { shaders: packageShaders(shaders), cache };
  } catch (e) {
    throw new BuildError(e.message);
  } finally {
    compilers.forEach((w) => w.terminate?.());
  }
}

/**
 * Everything the game needs next to its own files. makeWorker() gives a new worker running worker.mjs, makeShaderWorker()
 * (a promise of) one of the shader translator's, makeUamWorker() one of the Switch's shader compiler's; shaderTools: its modules (app.mjs loads them). onStep(name, done, total).
 */
export async function buildAll(game, tools, { workers = 2, makeWorker, makeShaderWorker, makeUamWorker, shaderTools, onStep = () => {}, log = () => {} }) {
  const { info } = tools;
  // Each worker: the kit's headers, the port's sources that take part, and Clang's own headers in /usr/include
  const base = [['/build/objects/.keep', new Uint8Array(0)]];
  for (const [p, b] of tools.files) {
    if (p.startsWith('kit/include/') || p === 'kit/game_code.profdata') base.push([`/${p}`, b]);
    else if (p.startsWith('kit/source/app/src/')) base.push([`/project/${p.slice('kit/source/'.length)}`, b]);
    else if (p.startsWith('clang-include/')) base.push([`/usr/include/${p.slice('clang-include/'.length)}`, b]);
  }
  const pool = new Pool(workers, makeWorker);
  let image, elf;
  try {
    await pool.broadcast({ type: 'init', modules: tools.modules, files: base });
    onStep('recompile', 0, 1);
    const code = await makeCode(pool, tools, game.xex);
    image = code.image;
    onStep('recompile', 1, 1);
    elf = await makeProgram(pool, tools, code.files, onStep);
  } finally {
    pool.close();
  }
  const { shaders, cache } = await makeShaders(game, image, { makeShaderWorker, makeUamWorker, shaderTools, workers: Math.min(workers, 8), onStep });
  let icon = new Uint8Array(0);
  try { if (game.nxeart) icon = iconFromNxeart(game.nxeart) || icon; } catch (e) { log(`No icon: ${e.message}`); }
  const nro = elfToNro(elf, makeNacp(info.name, info.author, info.port_version), icon);
  return { nro, sha256: await sha256(nro), shaders, cache, icon };
}
